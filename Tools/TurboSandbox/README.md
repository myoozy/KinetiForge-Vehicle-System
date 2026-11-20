# Turbo sandbox

Open `index.html` in a browser. It runs locally without dependencies or a server.

- **重放松油再踩** starts both models from the same eight-second full-throttle preconditioning procedure. After one simulated second it applies the selected lift depth and duration, then reapplies full throttle.
- Drag the pedal or hold **按住松油** for live input. Pause to inspect a transient or advance it one millisecond at a time. Manual input cancels the replay.
- **按扭矩和负载变速** is the default. It integrates two separate crank speeds against the same RPM-dependent load curve. The header shows live dual-volume RPM, and the lower chart starts with both engine speeds. **定转速试验台** holds the same RPM for both models to isolate the turbo response.

The clock advances in fixed 1 ms increments, with real-time pacing while the tab is active. The plot records a point every 4 ms, retains 16 seconds, and includes the latest state. Use the lower chart to inspect torque, engine RPM, relative rotor speed, or BOV opening. Each rotor trace uses its own model's reference speed.

## Models

- **V2 reference (dashed)** is a JavaScript port of the current C++ air path, calibration, BOV, and shaft/charge-pipe solver with ALS off. It uses the sandbox's simplified engine and 1 ms outer step. It is a pressure and shaft reference, rather than a full Unreal vehicle replay.
- **Dual volume (solid)** evolves intake pipe and manifold pressure separately. A compressible effective orifice transfers mass between them. A pressure-difference-operated BOV vents the pipe. The shaft state is its stored energy, driven by estimated turbine power and reduced by compressor work and bearing loss. The wastegate uses pressure feedback with the pedal scaling the boost request. Cylinder charge determines combustion torque.

The dual-volume setup is illustrative. Its editable defaults are an example of a 2.0 L engine at fixed air temperature, with lumped compressor and turbine characteristics. It omits measured maps, exhaust storage, charge heating, valve inertia, ALS, and ECU torque coordination. In the dual-volume model, the boost request is separate from the compressor's reference boost. The comparator's boost setting and timing parameters retain their V2 meanings. The dual-volume BOV is tuned by valve area and opening pressure, so editing the V2-only vent duration only changes the reference trace.

Background: [Eriksson et al., Modeling of a Turbocharged SI Engine](https://www.vehicular.isy.liu.se/en/Publications/Articles/AAC_01_LE_LN_JB.pdf).
