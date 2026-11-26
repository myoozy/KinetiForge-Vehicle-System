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

## Tuning the turbo in Unreal

`BP_TCR` uses **Dual Volume** on the engine component in `BP_TCREngine`. Set **Boost Target (bar)** and try a full-throttle pull under load. **Compressor Flow Capacity** is the first adjustment when the car runs out of boost near redline. The other hardware settings below are under **Advanced**.

| What you see | Setting to try |
| --- | --- |
| Boost drops near redline and the shaft is at 100% | Increase **Compressor Flow Capacity (kg/s)**. The reference value is the airflow at maximum shaft speed with equal inlet and outlet pressures. |
| The turbo struggles to build boost at lower RPM even after holding full throttle | Try a smaller **Turbine Equivalent Diameter (mm)**. This raises exhaust backpressure and can improve turbine drive at lower flow. |
| The turbo reaches the desired boost eventually but takes too long to respond | Try lowering **Rotor Energy at Max Speed (kJ)**. Less stored energy also makes the shaft slow down faster during a shift. |

- **Rotor Coast Time (95%)** sets the time for shaft speed to fall from 100% to 5% under bearing drag alone. The solver uses this time and the rated rotor energy to calculate bearing loss.
- **Blow-Off Vent Time (95%)** sizes the valve from the charge pipe volume and **Boost Target**. The reference starts at target gauge pressure and ends at 5% of that pressure with the valve fully open and the pipe isolated. During a lift the valve follows its opening pressure difference and the pipe still exchanges air with the engine and compressor. Set the time to zero to disable the valve.
- **Wastegate Full Closure Error** sets the boost shortfall that fully closes the wastegate through proportional control alone. **Wastegate Integral Time** sets how long the integral term takes to match the proportional term at constant error. A zero integral time uses proportional control alone.
- **Equivalent Diameter** fields under **Advanced** specify the effective throttle, turbine and wastegate openings in millimetres. These are diameters of circular openings with the same area.

Read `GetIntakeManifoldPressure` for engine boost after the throttle, `GetTurboChargePressure` for boost in the pipe before it, and `GetTurboSpool` for shaft speed as a fraction of the maximum. Both pressure getters return gauge bar. A loaded pull shows steady boost capacity, and a short cut or lift followed by full pedal shows how quickly the turbo recovers.

The TCR example uses a compressor flow capacity of 0.55 kg/s and a zero-flow pressure ratio of 3.6 to support its 1.5 bar target at high RPM. These are example settings for the analytic compressor curve. The fixed-RPM solver bench reached the target at 4,000, 5,000, 6,000, 6,500, and 6,900 RPM with time to build boost at each point.

In the C++ model, the intake pipe stores air. Manifold pressure follows the balance between throttle flow and cylinder airflow. The exhaust stores gas and energy, so existing gas and airflow from the moving pistons can drive the turbine briefly during spark or fuel cut. Dual Volume runs without anti-lag. Use the browser sandbox to explore tuning trends. It uses an earlier intake and exhaust approximation, so its fitted settings can give different results in Unreal.

At idle, the calibrated bypass supplies air with the pedal released. The manifold can show vacuum while the pipe stays near atmospheric pressure. During a lift, the blow-off valve vents toward its opening pressure difference, up to the flow its area can pass.

The clock advances in fixed 1 ms increments, with real-time pacing while the tab is active. The plot records a point every 4 ms, retains 16 seconds, and includes the latest state. Use the lower chart to inspect torque, engine RPM, relative rotor speed, or BOV opening. Each rotor trace uses its own model's reference speed.

## Models

- **V2 reference (dashed)** is a JavaScript port of the current C++ air path, calibration, BOV, and shaft/charge-pipe solver with ALS off. It uses the sandbox's simplified engine and 1 ms outer step. It is a pressure and shaft reference, rather than a full Unreal vehicle replay.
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

In Unreal, select **V1.5 (Experimental)** under the engine component's **Turbo Model** and set **Boost Target (bar)** above zero. It uses the browser's **按踏板限增压** shaft target, `sqrt(clamp(RPM / FullBoostRPM, 0, 1) * pedal * exhaustDrive)`. With the default square pressure curve, steady full-pedal boost rises linearly up to FullBoostRPM. **Exhaust Drive Response Time** controls exhaust-drive T95. **Pressure Build Duration** controls the manifold T95 and **Rotor Coast Duration** controls shaft coast. Edit **Pressure Curve** inline or assign a Curve Float asset. The component samples the curve at 32 evenly spaced shaft speeds from 0 to 1 for the physics solver. **GetTurboChargePressure** reports the outlet estimate from actual shaft speed. Legacy is the default turbo selection.
