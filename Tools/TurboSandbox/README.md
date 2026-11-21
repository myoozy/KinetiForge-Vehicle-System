# Turbo sandbox

Open `index.html` in a browser. It runs locally without dependencies or a server.

- **重放松油再踩** starts both models from the same eight-second full-throttle preconditioning procedure. After one simulated second it applies the selected lift depth and duration, then reapplies full throttle.
- Drag the pedal or hold **按住松油** for live input. Pause to inspect a transient or advance it one millisecond at a time. Manual input cancels the replay.
- **有负载** is the default. It integrates two separate crank speeds against the same load, which rises with the square of RPM. The load readout shows the external torque on the dual-volume engine. **空挡拉到红线** starts both engines at idle, applies full throttle and removes the external load so you can inspect the rev limiter. The RPM chart marks the redline and indicates spark cut. **定转速试验台** holds both engines at the same RPM to isolate the turbo response.
- **短松 0.15 s** and **长松 0.60 s** replay the same setup with different lift durations and open the rotor-speed chart. Set the lift depth independently. Select the fixed-RPM bench to compare transients at the same engine speed.
- Start from a generic small, medium, or large turbo. **常用调教** exposes requested manifold boost, rated rotor energy in kJ, and the compressor flow scale in kg/s. Hardware edits switch the preset selector to **自定义**. **涡轮高级规格** exposes values such as compressor efficiency and the bearing power loss at rated speed.
- The relative shaft-speed chart marks the Dual Volume speed limit as 100%. The sandbox does not assign it a shaft RPM. The V2 overlay uses its own speed reference.

## Bench tuning

- **目标增压** sets the full-throttle manifold gauge pressure request. The dashed V2 trace interprets the shared setting as its original target.
- **按试验结果标定** contains two optional bench tests. Their RPM fields are separate from the live simulator's engine reference speed. The readouts describe the current hardware at the chosen conditions. Apply a target to write the resulting rotor energy or compressor flow back to the main tuning panel.
- The rise-time test uses a zero-to-full pedal step at the selected fixed engine RPM. It times the 10% and 90% crossings of the eventual positive manifold boost. The bench observes eight seconds after the step and requires pressure to vary by at most 0.01 bar during the final second. Fitting the time holds rated bearing loss fixed.
- The high-speed test reports the steady full-throttle manifold gauge pressure supported by the compressor at its shaft-speed limit and the selected engine RPM. The live engine also needs sufficient turbine power to sustain this point. Changing the flow scale or boost request can change the measured rise time.
- **用实物压气机图上的一点标定** provides another way to set the same flow scale. Read corrected flow and pressure ratio from the map speed line chosen as the analytic curve's rated speed. The current zero-flow pressure ratio sets the rest of the curve. One working point anchors the curve locally.

## Unreal vehicle setup

`BP_TCR` uses Dual Volume through `BP_TCREngine`. In the engine component, set **Turbo Model** to **Dual Volume**, then set **Max Boost Pressure**, **Boost Rise Time**, and **High Flow Boost**. The last two are measured on the fixed-RPM calibration conditions specified in the setup. The vehicle supplies actual engine RPM, throttle and combustion state, including ignition cuts on shifts. The normal engine torque curve and boost efficiency still determine torque. `GetIntakeManifoldPressure` gives the pressure after the throttle and `GetTurboChargePressure` gives the pressure before it, in gauge bar.

The advanced fields hold the gas path geometry, compressor assumptions, available exhaust work, rated bearing loss, and wastegate settings. With rise-time fitting enabled, the solver chooses the closest rise it measured in its energy search. Zero rise time uses the specified reference energy. The reference compressor flow can be selected explicitly for a map-based calibration and also covers an invalid high-flow reference point. Dual Volume runs without anti-lag.

The clock advances in fixed 1 ms increments, with real-time pacing while the tab is active. The plot records a point every 4 ms, retains 16 seconds, and includes the latest state. Use the lower chart to inspect torque, engine RPM, relative rotor speed, or BOV opening. Each rotor trace uses its own model's reference speed.

## Models

- **V2 reference (dashed)** is a JavaScript port of the current C++ air path, calibration, BOV, and shaft/charge-pipe solver with ALS off. It uses the sandbox's simplified engine and 1 ms outer step. It is a pressure and shaft reference, rather than a full Unreal vehicle replay.
- **Dual volume (solid)** evolves intake pipe and manifold pressure separately. A compressible effective orifice transfers mass between them. A pressure-difference-operated BOV vents the pipe. The shaft state is its stored energy, driven by estimated turbine power and reduced by compressor work and bearing loss. The wastegate uses manifold pressure feedback with the pedal scaling the boost request. Cylinder charge determines combustion torque.

The bench uses the running C++ engine's RPM-dependent friction, throttle-dependent pumping loss and timed spark cut. It still uses a flat naturally aspirated torque curve, a simple idle floor, and an external bench load instead of the vehicle's drivetrain and road load.

The dual-volume setup uses a generic 2.0 L engine and illustrative turbo presets. The compressor's pressure rise is proportional to corrected shaft speed squared, minus a term proportional to signed mass flow squared. Two points at rated corrected shaft speed set the characteristic: pressure ratio at zero flow and airflow at unity pressure ratio. The preset's reference inlet is 101325 Pa and 288.15 K. Tank capacity, engine flow and requested boost are separate from the compressor characteristic. An ideal speed governor limits shaft energy to the preset's rated value, so a turbo can fall short of the boost request at high airflow.

The presets do not represent measured hardware. The model omits measured compressor and turbine maps, surge cycles, flow choking in the compressor, exhaust storage, charge heating, valve inertia, ALS, and ECU torque coordination. The comparator's boost setting and timing parameters retain their V2 meanings. The dual-volume BOV is tuned by valve area and opening pressure, so editing the V2-only vent duration only changes the reference trace.

Background: [Eriksson et al., Modeling of a Turbocharged SI Engine](https://www.vehicular.isy.liu.se/en/Publications/Articles/AAC_01_LE_LN_JB.pdf).
