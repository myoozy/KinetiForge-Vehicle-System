#!/usr/bin/env python3
"""Turbo prototype with shaft torque and pipe mass balance. Run with --help."""

import argparse
import csv
from dataclasses import astuple, dataclass
import math
from pathlib import Path


LOG_20 = math.log(20)
AMBIENT_BAR = 1.0
SHIFT_SECONDS = 0.2
REFERENCE_NA_TORQUE_NM = 400.0
COAST_T95 = 1.2
MIN_RESPONSE_SECONDS = 0.01


def fit_response(coefficient, measure, target):
    """Fit one coefficient against one reference measurement."""
    if measure(0.0) >= target:
        return 0.0
    low, high = 0.0, coefficient
    for _ in range(10):
        if measure(high) >= target:
            break
        low, high = high, 2.0 * high
    else:
        return low
    for _ in range(16):
        midpoint = (low + high) / 2.0
        if measure(midpoint) < target:
            low = midpoint
        else:
            high = midpoint
    return high


@dataclass(frozen=True)
class TurboState:
    rotor: float = 0.0
    pipe_boost_bar: float = 0.0
    bov_open: bool = False


@dataclass(frozen=True)
class TurboRates:
    compressor_flow: float
    cylinder_flow: float
    bov_flow: float
    ambient_makeup_flow: float
    turbine_drive: float
    bearing_drag: float
    compressor_drag: float

    @property
    def shaft_acceleration(self):
        return self.turbine_drive - self.bearing_drag - self.compressor_drag

    @property
    def net_pipe_flow(self):
        # The integrator supplies ambient makeup by projecting pressure to its floor.
        return self.compressor_flow - self.cylinder_flow - self.bov_flow


class TurboPrototype:
    def __init__(self, config):
        self.config = config
        # The calibration inputs are nominal T95s. Very small inputs retain a
        # finite response because the two balances are integrated together.
        spool_time = max(MIN_RESPONSE_SECONDS, config.spool_up_duration)
        fill_time = max(MIN_RESPONSE_SECONDS, config.pressure_build_duration)
        coast_time = max(MIN_RESPONSE_SECONDS, config.rotor_coast_duration)
        vent_time = max(MIN_RESPONSE_SECONDS, config.pressure_decay_duration)
        self.substep_seconds = min(1.0 / 480.0, min(spool_time, fill_time, coast_time, vent_time) / 16.0)

        # Flow is normalized to full throttle at FullBoostRPM. At reference
        # speed, use the desired boost and the engine's demand to set the pump.
        boost = config.max_boost_pressure
        _, self.reference_flow = self.air_path(config.full_boost_rpm, 1.0, boost)
        headroom = max(0.35, 0.4 * boost)
        self.compressor_head_bar = boost + headroom
        self.compressor_conductance = self.reference_flow / headroom
        engine_conductance = self.reference_flow / (AMBIENT_BAR + boost)
        self.pipe_capacity = (self.compressor_conductance + engine_conductance) * fill_time / LOG_20
        self.bov_conductance = self.pipe_capacity * LOG_20 / vent_time

        # Torques are expressed as acceleration of normalized shaft speed.
        # At the reference operating point, drive balances the two shaft loads.
        self.bearing_coefficient = LOG_20 / coast_time
        self.spool_coefficient = LOG_20 / spool_time
        self.compressor_drag_coefficient = 1.0 / (self.reference_flow * max(0.35, boost))
        self.reference_compressor_drag = self.compressor_drag_coefficient * self.reference_flow * boost

        if boost > 0.0:
            # Tune only turbine gain for the cold pull. Then tune only valve
            # conductance for the lift. The valve is closed in the first fit.
            rpm = config.full_boost_rpm

            def rotor_after_pull(gain):
                self.spool_coefficient = gain
                return self.step(TurboState(), spool_time, rpm, 1.0, True).rotor

            def pressure_vented(conductance):
                self.bov_conductance = conductance
                return boost - self.step(TurboState(1.0, boost, True), vent_time, rpm, 0.0, False).pipe_boost_bar

            self.spool_coefficient = fit_response(self.spool_coefficient, rotor_after_pull, 0.95)
            self.bov_conductance = fit_response(self.bov_conductance, pressure_vented, 0.95 * boost)

    def air_path(self, rpm, throttle, boost):
        # Quasi-steady manifold: throttle inflow equals cylinder demand. Both
        # use the same flow units as the charge pipe balance.
        throttle_conductance = 1.0 / 3.0 + (30.0 - 1.0 / 3.0) * throttle ** 2
        engine_conductance = rpm / self.config.full_boost_rpm
        manifold_bar = (AMBIENT_BAR + boost) * throttle_conductance / (throttle_conductance + engine_conductance)
        return manifold_bar, engine_conductance * manifold_bar

    def rates(self, rotor, boost, bov_open, rpm, throttle, combustion):
        _, cylinder_flow = self.air_path(rpm, throttle, boost)
        compressor_head = self.compressor_head_bar * rotor ** 2
        compressor_flow = self.compressor_conductance * max(0.0, compressor_head - boost)
        bov_flow = self.bov_conductance * boost if bov_open else 0.0
        # Approximate the unboosted inlet as an ambient-pressure boundary.
        ambient_makeup_flow = max(0.0, cylinder_flow - compressor_flow) if boost == 0.0 else 0.0

        rpm_range = self.config.full_boost_rpm - self.config.spool_start_rpm
        turbine_availability = min(1.0, max(0.0, (rpm - self.config.spool_start_rpm) / rpm_range))
        exhaust_drive = turbine_availability * (cylinder_flow / self.reference_flow)
        # The engine still pumps gas when combustion stops, with much less
        # turbine drive. This is an energy proxy, without an exhaust heat state.
        exhaust_drive *= 1.0 if combustion else 0.05
        if self.config.max_boost_pressure == 0.0:
            exhaust_drive = 0.0
        # A proportional bypass represents wastegate authority above target.
        excess_boost = max(0.0, boost - self.config.max_boost_pressure)
        wastegate_band = max(0.025, 0.08 * self.config.max_boost_pressure)
        exhaust_drive /= 1.0 + excess_boost / wastegate_band
        bearing_drag = self.bearing_coefficient * rotor
        compressor_drag = self.compressor_drag_coefficient * compressor_flow * boost / max(0.1, rotor)
        drive_at_speed = self.bearing_coefficient + self.reference_compressor_drag
        # Relative speed shapes low-speed turbine torque while leaving the
        # calibrated reference equilibrium unchanged.
        drive_at_speed += self.spool_coefficient * max(0.0, 1.0 - rotor)
        return TurboRates(compressor_flow, cylinder_flow, bov_flow, ambient_makeup_flow,
                          exhaust_drive * drive_at_speed, bearing_drag, compressor_drag)

    def step(self, state, dt, rpm, throttle, combustion):
        if dt == 0.0:
            return state
        if self.config.max_boost_pressure == 0.0:
            return TurboState()

        rotor, boost, bov_open = state.rotor, state.pipe_boost_bar, state.bov_open
        # During calibration, the trial coefficients can be much stiffer than
        # their initial estimates. Limit the step using the current gains.
        valve = self.bov_conductance if throttle < 0.10 else 0.0
        pressure_rate = (self.compressor_conductance + rpm / self.config.full_boost_rpm + valve) / self.pipe_capacity
        shaft_rate = self.bearing_coefficient + self.spool_coefficient
        steps = math.ceil(dt / min(self.substep_seconds, 0.15 / max(pressure_rate, shaft_rate)))
        substep = dt / steps
        minimum_boost = min(0.02, 0.05 * self.config.max_boost_pressure)
        for _ in range(steps):
            manifold_bar, _ = self.air_path(rpm, throttle, boost)
            pressure_drop = AMBIENT_BAR + boost - manifold_bar
            keep_bov_open = bov_open and throttle < 0.10
            trigger_bov = throttle <= 0.05 and boost > minimum_boost and pressure_drop > 0.10
            bov_open = keep_bov_open or trigger_bov

            # Midpoint integration. At zero gauge boost, allow ambient makeup
            # air so the prototype retains its naturally aspirated baseline.
            start = self.rates(rotor, boost, bov_open, rpm, throttle, combustion)
            half_rotor = max(0.0, rotor + 0.5 * substep * start.shaft_acceleration)
            half_boost = max(0.0, boost + 0.5 * substep * start.net_pipe_flow / self.pipe_capacity)
            middle = self.rates(half_rotor, half_boost, bov_open, rpm, throttle, combustion)
            rotor = max(0.0, rotor + substep * middle.shaft_acceleration)
            boost = max(0.0, boost + substep * middle.net_pipe_flow / self.pipe_capacity)
        return TurboState(rotor, boost, bov_open)

    def observe(self, name, time, state, rpm, throttle, combustion):
        map_bar_abs, _ = self.air_path(rpm, throttle, state.pipe_boost_bar)
        na_map, _ = self.air_path(rpm, throttle, 0.0)
        charge_gain = (map_bar_abs - na_map) / AMBIENT_BAR
        added_torque = REFERENCE_NA_TORQUE_NM * self.config.boost_efficiency * charge_gain * combustion
        rates = self.rates(state.rotor, state.pipe_boost_bar, state.bov_open, rpm, throttle, combustion)
        return Sample(name, time, throttle, combustion, state.rotor, state.pipe_boost_bar,
                      map_bar_abs, state.bov_open, added_torque, rpm, *astuple(rates))


@dataclass(frozen=True)
class Sample:
    scenario: str
    time_s: float
    throttle: float
    combustion: bool
    rotor: float
    pipe_boost_bar: float
    map_bar_abs: float
    bov_open: bool
    added_torque_nm: float
    rpm: float
    compressor_flow: float
    cylinder_flow: float
    bov_flow: float
    ambient_makeup_flow: float
    turbine_drive: float
    bearing_drag: float
    compressor_drag: float


def run_phase(model, name, state, duration, throttle, combustion, rpm, start_time=0.0):
    elapsed = 0.0
    samples = [model.observe(name, start_time, state, rpm, throttle, combustion)]
    hz = model.config.hz
    for index in range(1, math.ceil(duration * hz) + 1):
        end = min(index / hz, duration)
        state = model.step(state, end - elapsed, rpm, throttle, combustion)
        elapsed = end
        samples.append(model.observe(name, start_time + elapsed, state, rpm, throttle, combustion))
    return state, samples


def run_sweep(model, duration):
    """Prescribe a wide-open RPM sweep from low RPM to FullBoostRPM."""
    final_rpm = model.config.full_boost_rpm
    initial_rpm = min(1500.0, final_rpm * 0.7)
    name = f"rpm_sweep_{duration:g}s"
    state = TurboState()
    samples = [model.observe(name, 0.0, state, initial_rpm, 1.0, True)]
    steps = max(1, round(duration * model.config.hz))
    dt = duration / steps
    for index in range(steps):
        middle_rpm = initial_rpm + (final_rpm - initial_rpm) * (index + 0.5) / steps
        state = model.step(state, dt, middle_rpm, 1.0, True)
        end_rpm = initial_rpm + (final_rpm - initial_rpm) * (index + 1) / steps
        samples.append(model.observe(name, (index + 1) * dt, state, end_rpm, 1.0, True))
    return samples


def measure_t95(samples, target, channel="pipe_boost_bar"):
    initial = getattr(samples[0], channel)
    if initial == target:
        return None
    previous = samples[0]
    previous_progress = 0.0
    for sample in samples[1:]:
        progress = (getattr(sample, channel) - initial) / (target - initial)
        if progress >= 0.95:
            fraction = (0.95 - previous_progress) / (progress - previous_progress)
            return previous.time_s + (sample.time_s - previous.time_s) * fraction - samples[0].time_s
        previous, previous_progress = sample, progress
    return None


def format_seconds(value):
    return "n/a" if value is None else f"{value:.4f} s"


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog=f"Calibration times shorter than {MIN_RESPONSE_SECONDS:g} s use that minimum.",
    )
    parser.add_argument("--max-boost-pressure", type=float, default=1.0, metavar="BAR")
    parser.add_argument("--spool-start-rpm", type=float, default=1200.0)
    parser.add_argument("--full-boost-rpm", type=float, default=3500.0)
    parser.add_argument("--spool-up-duration", type=float, default=0.5, metavar="SECONDS",
                        help="reference rotor rise T95 at full boost RPM (default 0.5 s)")
    parser.add_argument("--pressure-build-duration", type=float, default=0.1, metavar="SECONDS",
                        help="reference pipe fill T95 at fixed shaft speed (default 0.1 s)")
    parser.add_argument("--pressure-decay-duration", type=float, default=0.2, metavar="SECONDS",
                        help="reference lift vent T95 from full boost (default 0.2 s)")
    parser.add_argument("--boost-efficiency", type=float, default=0.7)
    parser.add_argument("--rotor-coast-duration", type=float, default=COAST_T95, metavar="SECONDS",
                        help="reference T95 under bearing drag alone (default 1.2 s)")
    parser.add_argument("--hz", type=int, default=120, help="simulation and sampling rate (default 120)")
    parser.add_argument("--csv", type=Path, help="optional output path for all scenario traces")
    config = parser.parse_args()
    for name, value in vars(config).items():
        if isinstance(value, (float, int)) and (not math.isfinite(value) or value < 0):
            parser.error(f"{name} must be finite and nonnegative")
    if config.hz == 0 or config.full_boost_rpm <= config.spool_start_rpm:
        parser.error("hz must be positive and full boost RPM must exceed spool start RPM")
    if config.boost_efficiency > 1.0:
        parser.error("boost efficiency must be between 0 and 1")

    model = TurboPrototype(config)
    rpm = config.full_boost_rpm
    rise_window = max(2.0, 3.0 * (config.spool_up_duration + config.pressure_build_duration))
    decay_window = max(2.0, 3.0 * config.pressure_decay_duration)
    steady = TurboState(float(config.max_boost_pressure > 0), config.max_boost_pressure)
    _, rise = run_phase(model, "cold_pull", TurboState(), rise_window, 1.0, True, rpm)
    _, decay = run_phase(model, "lift", steady, decay_window, 0.0, False, rpm)
    lifted, gap = run_phase(model, "lift_reapply", steady, SHIFT_SECONDS, 0.0, False, rpm)
    _, reapply = run_phase(model, "lift_reapply", lifted, rise_window, 1.0, True, rpm, SHIFT_SECONDS)
    cut, cut_samples = run_phase(model, "ignition_cut", steady, SHIFT_SECONDS, 1.0, False, rpm)
    _, cut_reapply = run_phase(model, "ignition_cut", cut, rise_window, 1.0, True, rpm, SHIFT_SECONDS)
    sweeps = [run_sweep(model, duration) for duration in (0.15, 0.6, 1.2)]

    rotor_t95 = measure_t95(rise, steady.rotor, "rotor")
    rise_t95 = measure_t95(rise, config.max_boost_pressure)
    decay_t95 = measure_t95(decay, 0.0) if decay[1].bov_open else None
    reapply_t95 = measure_t95(reapply, config.max_boost_pressure)
    print(f"{config.hz} Hz, reference pull at {rpm:g} RPM")
    print(f"Rotor rise T95    {format_seconds(rotor_t95)}")
    print(f"Cold boost T95    {format_seconds(rise_t95)}")
    print(f"Lift vent T95     {format_seconds(decay_t95)}")
    print(f"After 0.2 s lift  {lifted.rotor:.1%} rotor, {lifted.pipe_boost_bar:.3f} bar, BOV={lifted.bov_open}")
    print(f"After 0.2 s cut   {cut.rotor:.1%} rotor, {cut.pipe_boost_bar:.3f} bar, BOV={cut.bov_open}")
    print(f"Reapply T95      {format_seconds(reapply_t95)} (95% of remaining pressure rise)")
    for sweep in sweeps:
        first, last = sweep[0], sweep[-1]
        print(f"{first.rpm:g}-{last.rpm:g} RPM in {last.time_s:g} s: {last.pipe_boost_bar:.3f} bar")

    if config.csv:
        with config.csv.open("w", encoding="utf-8", newline="") as trace:
            writer = csv.writer(trace)
            writer.writerow(Sample.__dataclass_fields__)
            traces = rise + decay + gap + reapply + cut_samples + cut_reapply
            for sweep in sweeps:
                traces.extend(sweep)
            writer.writerows(map(astuple, traces))


if __name__ == "__main__":
    main()
