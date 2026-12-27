# Turbo sandbox

Open `index.html` in a browser. It runs locally without dependencies or a server.

- **重放松油再踩** starts each model from the same eight-second full-throttle preconditioning procedure. After one simulated second it applies the selected lift depth and duration, then reapplies full throttle.
- Drag the pedal or hold **按住松油** for live input. Pause to inspect a transient or advance it one millisecond at a time. Manual input cancels the replay.
- **有负载** is the default. Each engine has its own crank speed and uses the same load curve, which rises with the square of RPM. The load readout follows the curve prototype. **空挡拉到红线** starts the engines at idle, applies full throttle and removes the external load so you can inspect the rev limiter. The RPM chart marks the redline and indicates spark cut. **定转速试验台** holds all engines at the same RPM to isolate the turbo response.
- **短松 0.15 s** and **长松 0.60 s** replay the same setup with different lift durations and open the rotor-speed chart. Set the lift depth independently. Select the fixed-RPM bench to compare transients at the same engine speed.
- Enable **V1.5 旧线性轴速目标** alongside **按踏板限增压** to compare the previous linear RPM-to-shaft target with the current square-root target. Both use the same response times and boost curve.
- **排气观察** follows the **按踏板限增压** V1.5 engine. Select **断火再点火** to warm up the engine and cut spark while the injectors stay on. **试验断火时长** controls that cut independently of the lift duration and the redline limiter. The engine chart shows the actual time without spark, including any overlap with the limiter. A blue burst marks a pop without visible flame. An orange flame marks a pop with intensity at or above 1. The panel keeps the last event time and shows live heat and residual fuel. The icons are held briefly for visibility, and the effects do not feed back into engine torque or boost.
- **排气调教** previews simplified exhaust settings in the bench. One unit of residual fuel is the amount burned at the visible-flame threshold. The default pop threshold and maximum fuel input rate come from dividing the C++ values by the old flame threshold. Ignition uses a rate per second, matched to the C++ probability of 10% in 1/30 s at unit intensity. Warm-up and cooling times are time constants. This trial removes the separate deceleration mixture and the heat spike from a pop.
- Start from a generic small, medium, or large turbo. **常用调教** exposes requested manifold boost, rated rotor energy in kJ, and the compressor flow scale in kg/s. Hardware edits switch the preset selector to **自定义**. **涡轮高级规格** exposes values such as compressor efficiency and the bearing power loss at rated speed.
- The relative shaft-speed chart marks the Dual Volume speed limit as 100%. The sandbox does not assign it a shaft RPM. The V2 overlay uses its own speed reference.

## Bench tuning

- **目标增压** sets the full-throttle manifold gauge pressure request. The dashed V2 trace interprets the shared setting as its original target.
- **按试验结果标定** contains two optional bench tests. Their RPM fields are separate from the live simulator's engine reference speed. The readouts describe the current hardware at the chosen conditions. Apply a target to write the resulting rotor energy or compressor flow back to the main tuning panel.
- The rise-time test uses a zero-to-full pedal step at the selected fixed engine RPM. It times the 10% and 90% crossings of the eventual positive manifold boost. The bench observes eight seconds after the step and requires pressure to vary by at most 0.01 bar during the final second. Fitting the time holds rated bearing loss fixed.
- The high-speed test reports the steady full-throttle manifold gauge pressure supported by the compressor at its shaft-speed limit and the selected engine RPM. The live engine also needs sufficient turbine power to sustain this point. Changing the flow scale or boost request can change the measured rise time.
- **用实物压气机图上的一点标定** provides another way to set the same flow scale. Read corrected flow and pressure ratio from the map speed line chosen as the analytic curve's rated speed. The current zero-flow pressure ratio sets the rest of the curve. One working point anchors the curve locally.

The clock advances in fixed 1 ms increments, with real-time pacing while the tab is active. The plot records a point every 4 ms, retains 16 seconds, and includes the latest state. Use the lower chart to inspect torque, engine RPM, relative rotor speed, or BOV opening. Each rotor trace uses its own model's reference speed.

## Models

- **V2 reference (dashed)** is a JavaScript port of the retired C++ air path, calibration, BOV, and shaft/charge-pipe solver with ALS off. It uses the sandbox's simplified engine and 1 ms outer step. It is a pressure and shaft reference, rather than a full Unreal vehicle replay.
- **Dual volume (solid)** evolves intake pipe and manifold pressure separately. A compressible effective orifice transfers mass between them. A pressure-difference-operated BOV vents the pipe. The shaft state is its stored energy, driven by estimated turbine power and reduced by compressor work and bearing loss. The wastegate uses manifold pressure feedback with the pedal scaling the boost request. Cylinder charge determines combustion torque.

The bench uses the running C++ engine's RPM-dependent friction, throttle-dependent pumping loss and timed spark cut. The minimum cut time starts at the first step above redline. Spark resumes once that time has elapsed and RPM is at or below redline. The bench uses a flat naturally aspirated torque curve, a simple idle floor, and an external bench load instead of the vehicle's drivetrain and road load.

Under **试验设置**, clear **机械怠速油门补偿** to use pedal position directly for the effective engine throttle of Legacy, V2, and both V1.5 versions. This also changes the Legacy shaft target. Both V1.5 turbos already read the pedal directly. Dual Volume keeps its own idle power allowance, and the bench keeps its minimum RPM in free and loaded modes.

The dual-volume setup uses a generic 2.0 L engine and illustrative turbo presets. The compressor's pressure rise is proportional to corrected shaft speed squared, minus a term proportional to signed mass flow squared. Two points at rated corrected shaft speed set the characteristic: pressure ratio at zero flow and airflow at unity pressure ratio. The preset's reference inlet is 101325 Pa and 288.15 K. Tank capacity, engine flow and requested boost are separate from the compressor characteristic. An ideal speed governor limits shaft energy to the preset's rated value, so a turbo can fall short of the boost request at high airflow.

The presets do not represent measured hardware. The model omits measured compressor and turbine maps, surge cycles, flow choking in the compressor, exhaust storage, charge heating, valve inertia, ALS, and ECU torque coordination. The comparator's boost setting and timing parameters retain their V2 meanings. The dual-volume BOV is tuned by valve area and opening pressure, so editing the V2-only vent duration only changes the reference trace.

Background: [Eriksson et al., Modeling of a Turbocharged SI Engine](https://www.vehicular.isy.liu.se/en/Publications/Articles/AAC_01_LE_LN_JB.pdf).

## Browser V1.5 comparison

Use **全松油看滑行** and **全油门断火看轴速** to compare the two transients at the same fixed engine speed. Both use **试验断火时长**, and the chart plots the current V1.5 target alongside actual shaft speed. With the throttle fully closed, the shaft target drops to zero. With full pedal and spark cut, the target follows the declining exhaust drive. Adjust **转子滑行 T95** on the lift, then **排气驱动响应 T95** on the cut. Changing either parameter replays the current comparison.

The default traces show the current **按踏板限增压** model and the earlier **线性插值** manifold pressure prototype. Choose **定转速试验台**, hold 50% pedal, or set **松到** to 50% to replay a partial lift. Toggle **先乘后限** or **原轴速目标** to inspect other shaft targets, or **气流估算** to show the airflow version. Each model integrates its own engine RPM in the loaded and neutral modes. **排气驱动响应 T95** applies to both pedal-limited V1.5 traces. It controls how long exhaust drive takes to complete 95% of its change after combustion starts or stops. Set it to zero to switch drive immediately.

Under **V1.5 共用设置**, enter one point per line as `relative shaft speed, fraction of maximum boost`. Both coordinates run from 0 to 1. Points interpolate linearly with fixed endpoints at (0, 0) and (1, 1). V1.5 multiplies the interpolated fraction by **目标增压** to estimate compressor outlet gauge pressure in bar. Leaving the curve blank uses the square of relative shaft speed, so pressure builds from zero shaft speed without a dead zone.

**线性插值** blends closed-throttle vacuum and compressor outlet boost by pedal position. **按踏板限增压** keeps the same vacuum term and reads the boost curve at `min(actual shaft speed, sqrt(pedal))`. The cap affects the manifold target while the actual shaft can still coast and retain speed. **气流估算** balances throttle flow against cylinder airflow to find the manifold target, with a vacuum floor at the Legacy reference. It shares the intake geometry and gas settings with Dual Volume. In all cases manifold pressure approaches its target at the configured **歧管压力响应 T95**.

In the browser's dual-volume model, pedal position requests torque between the idle power allowance and full-pedal torque. Cylinder charge limits how much of that request can be delivered. The same used fraction of the available charge scales estimated exhaust drive, and spark cut removes both combustion torque and exhaust drive. Idle power is set by the existing friction at the idle RPM. The bench retains its shared idle RPM floor.

Let `r` be engine RPM divided by **全增压参考引擎转速** and `u` be pedal position. Both default traces use `min(1, r) * sqrt(u)`. **先乘后限** uses `min(1, r * sqrt(u))`. **原轴速目标** uses `min(r, sqrt(u))`. **气流估算** scales the capped RPM ratio by relative throttle airflow before applying the `sqrt(u)` limit. Rotor speed approaches each target using the existing rise or coast time.

## Tuning the turbo in Unreal

The Unreal V1.5 solver loads serialized `SpoolStartRPM` into `BoostStartRPM` and experimental `PressureBuildDuration` into `PressureResponseTime`. These tagged values migrate on load without Engine.ini redirects. Check Blueprint pins and C++ references separately. Values lost by resaving while fields were absent cannot be recovered from those assets. Sandbox traces are independent experiments.

With the default curve, steady full-pedal boost rises linearly from zero at **Boost Start RPM** to the target at **Full Boost RPM**. Zero or an onset at or above full boost uses the V1.5 ramp from rest. Legacy used a quadratic ramp, so check midrange torque after migrating. The shaft can spin below onset and retain boost briefly after an upshift. Partial pedal may delay or prevent boost.

**Pressure Response Time** measures seconds to close 95% of the gap to a fixed manifold target in either direction. **Rotor Coast Duration** controls shaft slowdown. Legacy used `PressureDecayDuration` for shaft slowdown on lift only. Its value is discarded because neither new setting has the same scope.

During combustion the Unreal solver filters the uncapped ratio `RPM / FullBoostRPM`. Without anti-lag, any interruption of combustion drives that ratio toward zero. Above FullBoostRPM the surplus can cover brief cuts. Repeated cuts can still reduce boost if the engine fires too infrequently. A longer **Exhaust Drive Response Time** smooths the pulses and slows initial spool-up.

On `BP_TCREngine` or another engine component, set **Boost Target (bar)** above zero. The shaft target is `sqrt(clamp(filteredDrive, 0, 1) * pedal)`. Even partial pedal can build surplus drive while firing, but the pedal still limits shaft speed. With anti-lag off, lifting fully starts shaft coast immediately. **Exhaust Drive Response Time** controls exhaust-drive T95. Edit **Pressure Curve** inline or assign a Curve Float asset. The component samples the curve at 32 evenly spaced effective speeds from 0 to 1 for the physics solver. With onset ratio `a = BoostStartRPM / FullBoostRPM`, effective speed is `sqrt(clamp((shaftSpeed² - a) / (1 - a), 0, 1))`. **GetTurboChargePressure** reports the outlet estimate from actual shaft speed.

In Unreal, **Anti-Lag Arming Throttle** (50% by default) prepares anti-lag while the engine is firing under load. **Anti-Lag Activation Throttle** (10% by default) starts the hold when the driver lifts to that position or below. An armed system can also start the hold when a shift or the rev limiter cuts spark with fuel still on. **Anti-Lag Max Duration** starts counting at activation.

**Anti-Lag Target Pressure Ratio** selects a shaft speed through the pressure curve. On lift, the hold is capped at the current shaft speed and the manifold can go into vacuum. During a fueled spark cut above the lift threshold, the turbo can build toward the requested boost within the pedal and RPM limits. At 100% and full pedal above full boost RPM, the usual exhaust, spool and manifold response times govern recovery to full boost. Restoring spark above the lift threshold or falling to the minimum RPM ends the hold.

The turbo can send the existing Blueprint blow-off event for audio. **Blow-Off Release Pedal** sets the position the driver crosses on release, and **Blow-Off Minimum Charge Pressure** sets the minimum estimated outlet pressure at that instant. The defaults use a fully released pedal and any positive outlet pressure. Bind the audio clip to **Bind Event to On Turbo Blow Off**. Each release can trigger one clip, and the clip can contain a sequence of flutter sounds. **Enable Blow-Off Event** controls the audio event independently of the pressure and shaft simulation.
