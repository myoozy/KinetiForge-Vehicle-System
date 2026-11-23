# Turbo sandbox

Open `index.html` in a browser. It runs locally without dependencies or a server.

- **重放松油再踩** starts each model from the same eight-second full-throttle preconditioning procedure. After one simulated second it applies the selected lift depth and duration, then reapplies full throttle.
- Drag the pedal or hold **按住松油** for live input. Pause to inspect a transient or advance it one millisecond at a time. Manual input cancels the replay.
- **有负载** is the default. Each engine has its own crank speed and uses the same load curve, which rises with the square of RPM. The load readout follows the curve prototype. **空挡拉到红线** starts the engines at idle, applies full throttle and removes the external load so you can inspect the rev limiter. The RPM chart marks the redline and indicates spark cut. **定转速试验台** holds all engines at the same RPM to isolate the turbo response.
- **短松 0.15 s** and **长松 0.60 s** replay the same setup with different lift durations and open the rotor-speed chart. Set the lift depth independently. Select the fixed-RPM bench to compare transients at the same engine speed.
- Start from a generic small, medium, or large turbo. **常用调教** exposes requested manifold boost, rated rotor energy in kJ, and the compressor flow scale in kg/s. Hardware edits switch the preset selector to **自定义**. **涡轮高级规格** exposes values such as compressor efficiency and the bearing power loss at rated speed.
- The relative shaft-speed chart marks the Dual Volume speed limit as 100%. The sandbox does not assign it a shaft RPM. The V2 overlay uses its own speed reference.

## Bench tuning

- **目标增压** sets the full-throttle manifold gauge pressure request. The dashed V2 trace interprets the shared setting as its original target.
- **按试验结果标定** contains two optional bench tests. Their RPM fields are separate from the live simulator's engine reference speed. The readouts describe the current hardware at the chosen conditions. Apply a target to write the resulting rotor energy or compressor flow back to the main tuning panel.
- The rise-time test uses a zero-to-full pedal step at the selected fixed engine RPM. It times the 10% and 90% crossings of the eventual positive manifold boost. The bench observes eight seconds after the step and requires pressure to vary by at most 0.01 bar during the final second. Fitting the time holds rated bearing loss fixed.
- The high-speed test reports the steady full-throttle manifold gauge pressure supported by the compressor at its shaft-speed limit and the selected engine RPM. The live engine also needs sufficient turbine power to sustain this point. Changing the flow scale or boost request can change the measured rise time.
- **用实物压气机图上的一点标定** provides another way to set the same flow scale. Read corrected flow and pressure ratio from the map speed line chosen as the analytic curve's rated speed. The current zero-flow pressure ratio sets the rest of the curve. One working point anchors the curve locally.

## Tuning the turbo in Unreal

`BP_TCR` uses **Dual Volume** on the engine component in `BP_TCREngine`. Set **Boost Target (bar)** and try a full-throttle pull under load. **Compressor Flow Capacity** is the first adjustment when the car runs out of boost near redline. The other hardware settings below are under **Advanced**.

| What you see | Setting to try |
| --- | --- |
| Boost drops near redline and the shaft is at 100% | Increase **Compressor Flow Capacity (kg/s)**. The reference value is the airflow at maximum shaft speed with equal inlet and outlet pressures. |
| The turbo struggles to build boost at lower RPM even after holding full throttle | Try a smaller **Turbine Flow Area (cm²)**. This raises exhaust backpressure and can improve turbine drive at lower flow. |
| The turbo reaches the desired boost eventually but takes too long to respond | Try lowering **Rotor Energy at Max Speed (kJ)**. Less stored energy also makes the shaft slow down faster during a shift. |

Read `GetIntakeManifoldPressure` for engine boost after the throttle, `GetTurboChargePressure` for boost in the pipe before it, and `GetTurboSpool` for shaft speed as a fraction of the maximum. Both pressure getters return gauge bar. A loaded pull shows steady boost capacity, and a short cut or lift followed by full pedal shows how quickly the turbo recovers.

The TCR example uses a compressor flow capacity of 0.55 kg/s and a zero-flow pressure ratio of 3.6 to support its 1.5 bar target at high RPM. These are example settings for the analytic compressor curve. The fixed-RPM solver bench reached the target at 4,000, 5,000, 6,000, 6,500, and 6,900 RPM with time to build boost at each point.

In the C++ model, the intake pipe stores air. Manifold pressure follows the balance between throttle flow and cylinder airflow. Existing Blueprint data can still carry the old manifold volume field. It has no effect on pressure. The exhaust still stores gas and energy, so existing gas and airflow from the moving pistons can drive the turbine briefly during spark or fuel cut. Dual Volume runs without anti-lag. Use the browser sandbox to explore tuning trends. It uses an earlier intake and exhaust approximation, so its fitted settings can give different results in Unreal.

At idle, the calibrated bypass supplies air with the pedal released. The manifold can show vacuum while the pipe stays near atmospheric pressure. During a lift, the blow-off valve vents toward its opening pressure difference, up to the flow its area can pass. Existing Blueprint data can still carry the old valve travel setting for compatibility.

The clock advances in fixed 1 ms increments, with real-time pacing while the tab is active. The plot records a point every 4 ms, retains 16 seconds, and includes the latest state. Use the lower chart to inspect torque, engine RPM, relative rotor speed, or BOV opening. Each rotor trace uses its own model's reference speed.

## Models

- **V2 reference (dashed)** is a JavaScript port of the current C++ air path, calibration, BOV, and shaft/charge-pipe solver with ALS off. It uses the sandbox's simplified engine and 1 ms outer step. It is a pressure and shaft reference, rather than a full Unreal vehicle replay.
- **Dual volume (solid)** evolves intake pipe and manifold pressure separately. A compressible effective orifice transfers mass between them. A pressure-difference-operated BOV vents the pipe. The shaft state is its stored energy, driven by estimated turbine power and reduced by compressor work and bearing loss. The wastegate uses manifold pressure feedback with the pedal scaling the boost request. Cylinder charge determines combustion torque.

The bench uses the running C++ engine's RPM-dependent friction, throttle-dependent pumping loss and timed spark cut. It still uses a flat naturally aspirated torque curve, a simple idle floor, and an external bench load instead of the vehicle's drivetrain and road load.

The dual-volume setup uses a generic 2.0 L engine and illustrative turbo presets. The compressor's pressure rise is proportional to corrected shaft speed squared, minus a term proportional to signed mass flow squared. Two points at rated corrected shaft speed set the characteristic: pressure ratio at zero flow and airflow at unity pressure ratio. The preset's reference inlet is 101325 Pa and 288.15 K. Tank capacity, engine flow and requested boost are separate from the compressor characteristic. An ideal speed governor limits shaft energy to the preset's rated value, so a turbo can fall short of the boost request at high airflow.

The presets do not represent measured hardware. The model omits measured compressor and turbine maps, surge cycles, flow choking in the compressor, exhaust storage, charge heating, valve inertia, ALS, and ECU torque coordination. The comparator's boost setting and timing parameters retain their V2 meanings. The dual-volume BOV is tuned by valve area and opening pressure, so editing the V2-only vent duration only changes the reference trace.

Background: [Eriksson et al., Modeling of a Turbocharged SI Engine](https://www.vehicular.isy.liu.se/en/Publications/Articles/AAC_01_LE_LN_JB.pdf).

## Browser V1.5 comparison

The default traces compare V1.5 with Legacy. Toggle **V2** or **双容积** to add those models. The bench uses the same engine and pedal inputs for all four. Choose **定转速试验台** for a common RPM, then try **短松 0.15 s**, **长松 0.60 s**, or **断火再点火**. The cut keeps full pedal for the selected duration. Legacy retains its original RPM and throttle driven shaft target during a cut. V1.5 removes shaft drive while the spark is off and retains the shaft and pipe states.

Under **V1.5 涡轮**, enter one point per line as `relative shaft speed, fraction of maximum boost`. Both coordinates run from 0 to 1. Points interpolate linearly with fixed endpoints at (0, 0) and (1, 1). V1.5 multiplies the interpolated fraction by **目标增压** to obtain the pipe pressure target in bar. The curve affects pressure while engine RPM and pedal still set the shaft drive target. Leaving it blank uses Legacy's squared shaft speed mapping, including its positive boost threshold.

V1.5 has separate rotor coast, pressure response, and blow-off times. T95 specifies the time to complete 95% of a change at a fixed reference condition. The blow-off time applies to the pressure above the valve threshold with the throttle shut and no compressor refill. V1.5 solves for the manifold pressure that balances throttle flow and cylinder demand, with an ideal idle bypass that limits vacuum to the Legacy reference. Relative throttle airflow scales shaft drive at the same engine RPM. The throttle area, displacement, volumetric efficiency, ambient pressure, and temperature settings are shared with the dual-volume model. V1.5 runs only in this browser bench and omits manifold and exhaust storage.

In the browser's dual-volume model, pedal position requests torque between the idle power allowance and full-pedal torque. Cylinder charge limits how much of that request can be delivered. The same used fraction of the available charge scales estimated exhaust drive, and spark cut removes both combustion torque and exhaust drive. Idle power is set by the existing friction at the idle RPM. The bench retains its shared idle RPM floor.

V1.5 also limits the shaft speed target by driver demand. The model approximates the available drive power fraction as pedal position and steady shaft losses as proportional to speed squared. At 50% pedal the drive limit corresponds to a speed target of about 71%. The airflow estimate can set a lower target. Rotor speed approaches that target using the existing rise or coast time.

In Unreal, select **V1.5 (Experimental)** under the engine component's **Turbo Model** and set **Boost Target (bar)** above zero. **Pressure Build Duration** and **Rotor Coast Duration** are shared with V2. The **V15** settings contain the optional normalized pressure curve, blow-off settings and air-path geometry. Existing assets default to Legacy. The browser bench uses its own flat base torque and idle approximation.
