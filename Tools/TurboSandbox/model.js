/* Copyright (c) 2026 Zhengyi Miao (github.com/myoozy) */
"use strict";

const TurboSandbox = (() => {
    const PA_PER_BAR = 100000;
    const LITRES_TO_M3 = 0.001;
    const CM2_TO_M2 = 0.0001;
    const AIR_R = 287.05;
    const AIR_GAMMA = 1.4;
    const AIR_CP = AIR_R * AIR_GAMMA / (AIR_GAMMA - 1);
    const REFERENCE_INLET_PRESSURE = 101325;
    const REFERENCE_INLET_TEMPERATURE = 288.15;
    const RAD_PER_RPM = 2 * Math.PI / 60;
    const T95 = -Math.log(0.05);
    const DT = 0.001;
    const LEGACY_PRESSURE_RATE = 3 / 0.1;
    // Keep the C++ high-load enrichment band while testing the simpler exhaust settings.
    const ENRICHMENT_START_PEDAL = 0.8;
    const FULL_ENRICHMENT_PEDAL = 0.9;
    // Fuel is measured in units of the amount burned at the visible-flame threshold.
    const FLAME_INTENSITY = 1;
    const benchTest = Object.freeze({
        duration: 8, steadyWindow: 1, pressureTolerance: 0.01,
        riseTolerance: 2 * DT, capacityTolerancePa: 1,
        rotorEnergyRange: [250, 10000], freeFlowRange: [0.05, 1.2]
    });
    const clamp = (value, min, max) => Math.min(max, Math.max(min, value));
    const square = value => value * value;
    const capRpmFirstTarget = (rpmRatio, pedalSpeed) => Math.min(1, rpmRatio) * pedalSpeed;
    const pedalTurboModels = [
        { key: "prototype", targetAt: (rpmRatio, pedalSpeed) => Math.min(rpmRatio, pedalSpeed) },
        { key: "capRpmFirst", targetAt: capRpmFirstTarget },
        { key: "capShaftLast", targetAt: (rpmRatio, pedalSpeed) => Math.min(1, rpmRatio * pedalSpeed) },
        { key: "pedalBoostLimit", targetAt: (rpmRatio, pedalSpeed) => Math.sqrt(clamp(rpmRatio, 0, 1)) * pedalSpeed,
            limitBoostByPedal: true },
        { key: "linearRpmTarget", targetAt: capRpmFirstTarget, limitBoostByPedal: true }
    ];

    // Generic components for the bench. These values do not describe specific commercial turbos.
    const presets = Object.freeze({
        quick: Object.freeze({ freeFlow: 0.23, headRatio: 2.65, rotorEnergy: 650, exhaustEnergy: 165,
            compressorEfficiency: 0.69, bearingPower: 2 * T95 * 650 / 0.85 }),
        balanced: Object.freeze({ freeFlow: 0.32, headRatio: 3, rotorEnergy: 2600, exhaustEnergy: 190,
            compressorEfficiency: 0.72, bearingPower: 2 * T95 * 2600 / 1.2 }),
        highFlow: Object.freeze({ freeFlow: 0.46, headRatio: 3.2, rotorEnergy: 8500, exhaustEnergy: 230,
            compressorEfficiency: 0.74, bearingPower: 2 * T95 * 8500 / 1.6 })
    });

    // Illustrative setup. Geometry and calibration values are editable in the UI.
    const defaults = Object.freeze({
        rpm: 4200, idleRpm: 900, redline: 7000, naTorque: 250, crankInertia: 0.32,
        load: 260, startFriction: 50, frictionPerRpm: 0.005, pumpingPerRpm: 0.005, revLimiterTime: 0.05,
        useMechanicalIdleThrottle: true,
        // Convert the current C++ defaults to flame units, seconds, and events per second at unit intensity.
        exhaustFuelInputRate: 2 / 0.25, exhaustHighLoadUnburntFraction: 0.15, exhaustPopFuelThreshold: 0.2 / 0.25,
        exhaustScavengingRate: 2, exhaustHeatUpTime: 1 / 0.5, exhaustCoolDownTime: 1 / 0.2,
        exhaustIgnitionHeat: 0.5, exhaustIgnitionRate: -30 * Math.log1p(-0.1),
        target: 1, vacuum: -0.2, startRpm: 1200, fullRpm: 3500,
        rise: 0.5, fill: 0.1, vent: 0.2, coast: 1.2, efficiency: 0.7, reserve: 50,
        boostCurve: null, rotorCoast: 1.2, manifoldTime: 0.1, exhaustDriveTime: 0.05,
        ambient: 1.01325, temperature: 298, displacement: 2, ve: 0.9, pipeVolume: 4,
        manifoldVolume: 2, throttleArea: 24, valveArea: 3, valveCrack: 0.22,
        valveTravel: 0.55, gateKp: 2, gateKi: 7, ...presets.balanced
    });

    function legacyBoostFraction(p, rotor) {
        const threshold = square(p.startRpm / p.fullRpm);
        const range = 1 - threshold;
        return range > 0 ? clamp((square(rotor) - threshold) / range, 0, 1) : 0;
    }

    function advanceLegacy(p, s, rpm, pedal, throttle) {
        const blowOff = pedal === 0;
        s.valve = blowOff && (s.valve || s.rotor > p.startRpm / p.fullRpm);
        const rotorTarget = Math.min(1, rpm / p.fullRpm) * throttle;
        const rotorRate = 3 / (blowOff ? p.vent : p.rise);
        s.rotor += (rotorTarget - s.rotor) * Math.min(1, DT * rotorRate);

        const baseVacuum = p.vacuum * Math.min(1, rpm / p.idleRpm);
        const restriction = 1 - (p.startRpm > 0 ? Math.min(1, s.rotor * p.fullRpm / p.startRpm) : 1);
        const vacuum = blowOff ? 0 : baseVacuum * (1 - pedal + pedal * restriction);
        const target = p.target * legacyBoostFraction(p, s.rotor) + vacuum;
        s.manifold += (target - s.manifold) * Math.min(1, DT * LEGACY_PRESSURE_RATE);
    }

    function shaftBoostFraction(p, shaft) {
        const points = p.boostCurve;
        if (!points) return square(shaft);
        if (shaft === 0 || shaft === 1) return shaft;
        const index = points.findIndex(point => point.shaft >= shaft);
        const lower = (index === -1 ? points.at(-1) : points[index - 1]) ?? { shaft: 0, pressure: 0 };
        const upper = points[index] ?? { shaft: 1, pressure: 1 };
        return lower.pressure + (upper.pressure - lower.pressure) * (shaft - lower.shaft) / (upper.shaft - lower.shaft);
    }

    function responseFraction(seconds) {
        return seconds === 0 ? 1 : -Math.expm1(-DT * T95 / seconds);
    }

    function advanceCurveRotor(p, s, rotorTarget) {
        const rotorTime = rotorTarget > s.rotor ? p.rise : p.rotorCoast;
        s.rotor += (rotorTarget - s.rotor) * responseFraction(rotorTime);
    }

    function advancePedalTurbo(p, model, rpm, pedal, firing) {
        const { state: s, targetAt, limitBoostByPedal } = model;
        // Pedal scales available drive power, with steady shaft losses proportional to speed squared.
        const pedalSpeed = Math.sqrt(pedal);
        let drive = Number(firing);
        if (limitBoostByPedal) {
            s.exhaustDrive += (drive - s.exhaustDrive) * responseFraction(p.exhaustDriveTime);
            drive = s.exhaustDrive;
        }
        const rotorTarget = targetAt(rpm / p.fullRpm, pedalSpeed) * Math.sqrt(drive);
        s.rotorTarget = rotorTarget;
        advanceCurveRotor(p, s, rotorTarget);
        // Limit the shaft speed used for manifold boost during a lift while the actual shaft coasts.
        const boost = limitBoostByPedal
            ? p.target * shaftBoostFraction(p, Math.min(s.rotor, pedalSpeed))
            : p.target * shaftBoostFraction(p, s.rotor) * pedal;
        const closedThrottleVacuum = p.vacuum * Math.min(1, rpm / p.idleRpm);
        const manifoldTarget = closedThrottleVacuum * (1 - pedal) + boost;
        s.manifold += (manifoldTarget - s.manifold) * responseFraction(p.manifoldTime);
    }

    // At a fixed pressure ratio, both throttle flow and cylinder demand scale with inlet pressure.
    function manifoldPressureRatio(cylinderDemand, throttleArea, temperature) {
        if (cylinderDemand === 0) return 1;
        if (throttleArea === 0) return 0;
        return bisect(0, 1, ratio => cylinderDemand * ratio - nozzle(1, ratio, throttleArea, temperature),
            benchTest.capacityTolerancePa / PA_PER_BAR);
    }

    function advanceAirflowTurbo(p, airPath, s, rpm, pedal, firing) {
        const cylinderDemand = airPath.cylinderFlowPerRpmPa * rpm;
        const openArea = airPath.openThrottleArea;
        const manifoldRatio = manifoldPressureRatio(cylinderDemand, openArea * pedal, p.temperature);
        const airflowFraction = firing && pedal < 1 ?
            manifoldRatio / manifoldPressureRatio(cylinderDemand, openArea, p.temperature) : 1;
        const rotorTarget = firing ? Math.min(Math.min(1, rpm / p.fullRpm) * airflowFraction, Math.sqrt(pedal)) : 0;
        advanceCurveRotor(p, s, rotorTarget);
        const compressorBoost = p.target * shaftBoostFraction(p, s.rotor);
        const idlePressure = p.ambient + p.vacuum * Math.min(1, rpm / p.idleRpm);
        const manifoldTarget = Math.max(idlePressure, (p.ambient + compressorBoost) * manifoldRatio) - p.ambient;
        s.manifold += (manifoldTarget - s.manifold) * responseFraction(p.manifoldTime);
    }

    // Current C++ V2 air path, shaft, charge pipe, BOV and calibration. ALS is off.
    function v2Air(c, rpm, pedal) {
        if (rpm <= 0) return { transmission: 1, cylinder: 0 };
        const vacuum = c.vacuum * square(1 - pedal);
        const inlet = c.idleRpm * (1 - vacuum);
        const transmission = inlet / (inlet + rpm * vacuum);
        return { transmission, cylinder: rpm / c.fullRpm * transmission };
    }

    function v2BalancedRotor(c, cylinder, valve) {
        return Math.sqrt((c.target + (cylinder + valve) * c.target / c.conductance) / c.head);
    }

    function v2Rates(c, rpm, cylinder, rotor, boost, combustion, valve, gateRotor) {
        const head = c.head * square(rotor);
        const addedFlow = Math.max(-cylinder, c.conductance * (head - boost));
        const compressorFlow = cylinder + addedFlow;
        const rpmFactor = clamp((rpm - c.startRpm) / (c.fullRpm - c.startRpm), 0, 1);
        const driveAtSpeed = c.bearing + c.referenceDrag + c.gain * Math.max(0, 1 - rotor);
        const drive = combustion ? rpmFactor * cylinder * (1 + boost) / c.referenceFlow * driveAtSpeed : 0;
        const drag = c.bearing * rotor + (rotor > 0 ? c.drag * compressorFlow * Math.min(boost, head) / rotor : 0);
        const turbine = clamp(drag + (gateRotor - rotor) / c.maxStep, 0, drive);
        return [(turbine - drag), (addedFlow - (cylinder + valve) * boost) / c.capacity];
    }

    function advanceV2(c, s, rpm, pedal, combustion, duration) {
        if (pedal > s.previousPedal) s.beforeLift = pedal;
        const { transmission, cylinder } = v2Air(c, rpm, pedal);
        const excessFlow = c.conductance * (c.head * square(s.rotor) - s.boost) > cylinder * s.boost;
        const opens = !s.valve && pedal < s.beforeLift && s.boost > 0.0001 && c.valve > 0 && excessFlow &&
            (1 + s.boost) * (v2Air(c, rpm, s.beforeLift).transmission - transmission) > c.vacuum;
        s.valve = (s.valve && pedal <= s.previousPedal) || opens;
        s.previousPedal = pedal;
        const valve = s.valve ? c.valve : 0;
        const pressureRate = (c.conductance + cylinder + valve) / c.capacity;
        const stepLimit = Math.min(c.maxStep, 0.15 / Math.max(pressureRate, c.bearing + c.gain));
        const count = Math.ceil(duration / stepLimit);
        const dt = duration / count;
        const gateRotor = v2BalancedRotor(c, cylinder, valve);
        for (let index = 0; index < count; index++) {
            const first = v2Rates(c, rpm, cylinder, s.rotor, s.boost, combustion, valve, gateRotor);
            const middle = v2Rates(c, rpm, cylinder, Math.max(0, s.rotor + dt * first[0] / 2),
                Math.max(0, s.boost + dt * first[1] / 2), combustion, valve, gateRotor);
            s.rotor = Math.max(0, s.rotor + dt * middle[0]);
            s.boost = Math.max(0, s.boost + dt * middle[1]);
        }
        s.manifold = (1 + s.boost) * transmission - 1;
        return s.boost * transmission;
    }

    function fit(initial, target, measure) {
        if (measure(0) >= target) return 0;
        let low = 0;
        let high = initial;
        for (let i = 0; i < 10 && measure(high) < target; i++) {
            low = high;
            high *= 2;
        }
        for (let i = 0; i < 14; i++) {
            const middle = (low + high) / 2;
            if (measure(middle) < target) low = middle;
            else high = middle;
        }
        return high;
    }

    function v2State(p) {
        return { rpm: p.rpm, boost: 0, rotor: 0, manifold: 0, valve: false, torque: 0,
            beforeLift: 0, previousPedal: 0 };
    }

    function calibrateV2(p) {
        const c = { target: p.target, idleRpm: p.idleRpm, fullRpm: p.fullRpm,
            startRpm: Math.min(p.startRpm, p.fullRpm - 1), vacuum: -p.vacuum,
            bearing: T95 / p.coast, gain: T95 / p.rise, referenceFlow: 1 + p.target,
            maxStep: Math.min(1 / 480, Math.min(p.rise, p.fill, p.vent, p.coast) / 16) };
        c.head = Math.max(c.target, 1e-8) * (1 + p.reserve / 100);
        c.conductance = 100 / p.reserve;
        c.capacity = (c.conductance + 1) * p.fill / T95;
        c.valve = c.capacity * T95 / p.vent;
        c.drag = 1 / (c.referenceFlow * Math.max(0.35, c.target));
        c.referenceDrag = c.drag * c.referenceFlow * c.target;
        if (c.target <= 0) return c;
        c.gain = fit(c.gain, 0.95, gain => {
            const state = v2State(p);
            c.gain = gain;
            advanceV2(c, state, c.fullRpm, 1, true, p.rise);
            return state.rotor;
        });
        c.valve = fit(c.valve, 0.95 * c.target, valve => {
            const state = v2State(p);
            Object.assign(state, { boost: c.target, rotor: 1, valve: true });
            c.valve = valve;
            advanceV2(c, state, c.fullRpm, 0, false, p.vent);
            return c.target - state.boost;
        });
        return c;
    }

    // Isentropic orifice, including the critical pressure ratio and reverse flow.
    function nozzle(first, second, area, temperature) {
        const high = Math.max(first, second);
        if (area === 0 || high <= 0) return 0;
        const critical = (2 / (AIR_GAMMA + 1)) ** (AIR_GAMMA / (AIR_GAMMA - 1));
        const ratio = Math.max(critical, Math.min(first, second) / high);
        const flowFactor = Math.max(0, ratio ** (2 / AIR_GAMMA) - ratio ** ((AIR_GAMMA + 1) / AIR_GAMMA));
        return Math.sign(first - second) * area * high * Math.sqrt(2 * AIR_GAMMA * flowFactor /
            (AIR_R * temperature * (AIR_GAMMA - 1)));
    }

    function calibratePhysical(p) {
        const ambient = p.ambient * PA_PER_BAR;
        const gas = AIR_R * p.temperature;
        const cylinderFlowPerRpmPa = p.ve * p.displacement * LITRES_TO_M3 / (120 * gas);
        const idleManifold = ambient + p.vacuum * PA_PER_BAR;
        const openThrottleArea = p.throttleArea * CM2_TO_M2;
        const idleFlow = Math.max(0, idleManifold) * p.idleRpm * cylinderFlowPerRpmPa;
        const idleArea = p.vacuum < 0 ? clamp(idleFlow / nozzle(ambient, idleManifold, 1, p.temperature), 0, openThrottleArea)
            : openThrottleArea;
        // At rated corrected speed, the parabola runs from shutoff head to unity pressure ratio.
        // Correct the zero-head flow and shaft speed for actual inlet conditions.
        const temperatureRatio = REFERENCE_INLET_TEMPERATURE / p.temperature;
        const flowCorrection = (ambient / REFERENCE_INLET_PRESSURE) * Math.sqrt(temperatureRatio);
        const freeFlow = p.freeFlow * flowCorrection;
        const shutoffHead = ambient * (p.headRatio - 1);
        return { ambient, cylinderFlowPerRpmPa, idleArea, openThrottleArea, flowCorrection,
            ratedHead: shutoffHead * temperatureRatio,
            pipePaPerKg: gas / (p.pipeVolume * LITRES_TO_M3),
            manifoldPaPerKg: gas / (p.manifoldVolume * LITRES_TO_M3),
            headPerJoule: shutoffHead * temperatureRatio / p.rotorEnergy,
            compressorResistance: shutoffHead / square(freeFlow), rotorLoss: p.bearingPower / p.rotorEnergy };
    }

    function physicalState(p, ambient) {
        return { rpm: p.rpm, pipe: ambient, manifold: ambient, energy: 0, gateIntegral: 0,
            valve: 0, boost: 0, rotor: 0, torque: 0 };
    }

    // Backward step for a signed square-root flow with pressure changing as air moves.
    function pressureDrivenFlow(difference, resistance, pressurePerFlow) {
        const divisor = pressurePerFlow + Math.sqrt(square(pressurePerFlow) + 4 * resistance * Math.abs(difference));
        return divisor > 0 ? 2 * difference / divisor : 0;
    }

    function bypassOpening(p, pipe, manifold) {
        return clamp(((pipe - manifold) / PA_PER_BAR - p.valveCrack) / p.valveTravel, 0, 1);
    }

    function advancePhysical(c, p, s, rpm, pedal, combustionFraction, dt) {
        if (pedal === 0 || p.target === 0) s.gateIntegral = 0;
        const cylinderFlow = c.cylinderFlowPerRpmPa * rpm * s.manifold;
        // Effective pressure across a spring-actuated valve, using the manifold reference port.
        const valve = p.target > 0 && p.valveArea > 0 ?
            bypassOpening(p, s.pipe, s.manifold) : 0;
        const valveFlow = Math.max(0, nozzle(s.pipe, c.ambient, valve * p.valveArea * CM2_TO_M2, p.temperature));
        const head = c.headPerJoule * s.energy;
        const compressorDifference = c.ambient + head - s.pipe;
        const compressorFlow = p.target > 0 ? pressureDrivenFlow(compressorDifference, c.compressorResistance,
            dt * c.pipePaPerKg) : 0;
        const pressureRatio = Math.max(1, s.pipe / c.ambient);
        const workPerKg = AIR_CP * p.temperature * (pressureRatio ** ((AIR_GAMMA - 1) / AIR_GAMMA) - 1) /
            p.compressorEfficiency;
        const compressorPower = Math.max(0, compressorFlow) * workPerKg;
        const error = p.target * pedal - (s.manifold - c.ambient) / PA_PER_BAR;
        const command = s.gateIntegral + p.gateKp * error;
        const gateClosed = pedal > 0 && p.target > 0 ? clamp(command, 0, 1) : 0;
        const atRatedSpeed = s.energy >= p.rotorEnergy;
        const gateIntegral = combustionFraction > 0 && pedal > 0 && p.target > 0 &&
            ((error > 0 && command < 1 && !atRatedSpeed) || (error < 0 && command > 0)) ?
            p.gateKi * error : 0;
        const turbinePower = cylinderFlow * p.exhaustEnergy * 1000 * gateClosed * combustionFraction;
        s.pipe = p.target > 0 ? Math.max(0, s.pipe + dt * c.pipePaPerKg * (compressorFlow - valveFlow)) : c.ambient;
        s.manifold = Math.max(0, s.manifold - dt * c.manifoldPaPerKg * cylinderFlow);
        const throttleArea = c.idleArea + (c.openThrottleArea - c.idleArea) * pedal;
        const difference = s.pipe - s.manifold;
        const flow = nozzle(s.pipe, s.manifold, throttleArea, p.temperature);
        if (flow !== 0) {
            // Freeze the orifice coefficient for this step, and transfer the same mass on both sides.
            const resistance = Math.abs(difference) / square(flow);
            const upstream = p.target > 0 ? c.pipePaPerKg : 0;
            const transferred = dt * pressureDrivenFlow(difference, resistance, dt * (upstream + c.manifoldPaPerKg));
            s.pipe -= upstream * transferred;
            s.manifold += c.manifoldPaPerKg * transferred;
        }
        // Ideal speed protection diverts excess turbine power at the rated energy boundary.
        s.energy = clamp(s.energy + dt * (turbinePower - compressorPower - c.rotorLoss * s.energy), 0, p.rotorEnergy);
        s.gateIntegral = clamp(s.gateIntegral + dt * gateIntegral, 0, 1);
        s.valve = valve;
        s.boost = (s.pipe - c.ambient) / PA_PER_BAR;
        s.rotor = Math.sqrt(s.energy / p.rotorEnergy);
        return s.manifold / c.ambient;
    }

    function physicalGrossTorque(p, pedal, charge, friction, idleAllowance) {
        const boostTorque = p.naTorque * p.efficiency * Math.max(0, charge - 1);
        const naturallyAspiratedGross = p.naTorque + friction;
        const available = naturallyAspiratedGross * Math.min(charge, 1) + boostTorque;
        const fullPedal = naturallyAspiratedGross + boostTorque;
        const requested = idleAllowance + (fullPedal - idleAllowance) * pedal;
        return { available, delivered: Math.min(available, requested) };
    }

    function bisect(low, high, increasingError, tolerance) {
        while (high - low > tolerance) {
            const middle = (low + high) / 2;
            if (increasingError(middle) < 0) low = middle;
            else high = middle;
        }
        return (low + high) / 2;
    }

    // Steady, wide-open throttle with the rotor held at its rated speed by the test bench.
    function capacityFlow(p, c, rpm, manifold) {
        const cylinder = c.cylinderFlowPerRpmPa * rpm * manifold;
        const limit = c.ambient + c.ratedHead;
        const atThrottle = pipe => nozzle(pipe, manifold, c.openThrottleArea, p.temperature);
        if (atThrottle(limit) <= cylinder) return Infinity;
        const pipe = bisect(manifold, limit, pressure => atThrottle(pressure) - cylinder,
            benchTest.capacityTolerancePa);
        const area = bypassOpening(p, pipe, manifold) * p.valveArea * CM2_TO_M2;
        const bypass = Math.max(0, nozzle(pipe, c.ambient, area, p.temperature));
        return (cylinder + bypass) * Math.sqrt((p.headRatio - 1) * c.ambient / (limit - pipe)) / c.flowCorrection;
    }

    function capacityPressure(p, rpm) {
        const c = calibratePhysical(p);
        const pressure = bisect(0, c.ambient + c.ratedHead,
            manifold => capacityFlow(p, c, rpm, manifold) - p.freeFlow, benchTest.capacityTolerancePa);
        return (pressure - c.ambient) / PA_PER_BAR;
    }

    function fitCapacity(p, rpm, boost) {
        const c = calibratePhysical(p);
        const manifold = c.ambient + boost * PA_PER_BAR;
        if (manifold <= 0) return null;
        return supportedFlow(capacityFlow(p, c, rpm, manifold));
    }

    function supportedFlow(flow) {
        const [min, max] = benchTest.freeFlowRange;
        return flow >= min && flow <= max ? flow : null;
    }

    function fitCompressorPoint(p, pressureRatio, correctedFlow) {
        if (pressureRatio < 1 || pressureRatio >= p.headRatio) return null;
        const fraction = (pressureRatio - 1) / (p.headRatio - 1);
        return supportedFlow(correctedFlow / Math.sqrt(1 - fraction));
    }

    function measureRise(p, rpm) {
        const c = calibratePhysical(p);
        const s = physicalState(p, c.ambient);
        const firing = rpm <= p.redline;
        const ticks = Math.round(benchTest.duration / DT);
        const manifold = new Float64Array(ticks);
        const settledFrom = ticks - Math.round(benchTest.steadyWindow / DT);
        let low = Infinity, high = -Infinity;
        for (let i = 0; i < ticks; i++) advancePhysical(c, p, s, rpm, 0, 0, DT);
        const baseline = Math.max(0, (s.manifold - c.ambient) / PA_PER_BAR);
        for (let i = 0; i < ticks; i++) {
            advancePhysical(c, p, s, rpm, 1, Number(firing), DT);
            const boost = (s.manifold - c.ambient) / PA_PER_BAR;
            manifold[i] = boost;
            if (i >= settledFrom) {
                low = Math.min(low, boost);
                high = Math.max(high, boost);
            }
        }
        const boost = manifold[ticks - 1];
        const span = boost - baseline;
        if (span <= benchTest.pressureTolerance || high - low > benchTest.pressureTolerance) return { boost, rise: null };
        const crossing = fraction => {
            const level = baseline + fraction * span;
            const index = manifold.findIndex(value => value >= level);
            if (index <= 0) return DT;
            return (index + (level - manifold[index - 1]) / (manifold[index] - manifold[index - 1])) * DT;
        };
        return { boost, rise: crossing(0.9) - crossing(0.1) };
    }

    function fitRise(p, rpm, seconds) {
        const [min, max] = benchTest.rotorEnergyRange;
        const atEnergy = rotorEnergy => measureRise({ ...p, rotorEnergy }, rpm).rise;
        const current = atEnergy(p.rotorEnergy);
        if (current !== null && Math.abs(current - seconds) <= benchTest.riseTolerance) return p.rotorEnergy;
        const low = current !== null && current < seconds ? p.rotorEnergy : min;
        const high = current !== null && current > seconds ? p.rotorEnergy : max;
        if ((atEnergy(low) ?? Infinity) > seconds || (atEnergy(high) ?? Infinity) < seconds) return null;
        // One joule bounds calibration work and is finer than the hardware input resolution.
        const energy = bisect(low, high, candidate => (atEnergy(candidate) ?? Infinity) - seconds, 1);
        const measured = atEnergy(energy);
        return measured !== null && Math.abs(measured - seconds) <= benchTest.riseTolerance ? energy : null;
    }

    function advanceExhaust(s, p, engine, pedal, throttle, random) {
        const normalizedRPM = Math.abs(engine.rpm) / p.redline;
        const cylinderLoad = normalizedRPM * clamp(throttle, 0, 1);
        s.injection = pedal > 0;
        s.spark = !engine.sparkCut;
        const firing = s.injection && s.spark;
        const enrichment = clamp((pedal - ENRICHMENT_START_PEDAL) /
            (FULL_ENRICHMENT_PEDAL - ENRICHMENT_START_PEDAL), 0, 1);
        const unburntFraction = firing ? enrichment * p.exhaustHighLoadUnburntFraction : 1;
        const fuelRate = s.injection ? p.exhaustFuelInputRate * cylinderLoad * unburntFraction : 0;
        const scavengingRate = p.exhaustScavengingRate * normalizedRPM;
        const purgedFraction = -Math.expm1(-scavengingRate * DT);
        const fuelFillTime = scavengingRate > 0 ? purgedFraction / scavengingRate : DT;
        s.fuel = s.fuel * (1 - purgedFraction) + fuelRate * fuelFillTime;

        const targetHeat = firing ? clamp(cylinderLoad, 0, 1) : 0;
        const heatTime = targetHeat > s.heat ? p.exhaustHeatUpTime : p.exhaustCoolDownTime;
        const heatAlpha = heatTime > 0 ? -Math.expm1(-DT / heatTime) : 1;
        s.heat += (targetHeat - s.heat) * heatAlpha;
        s.intensity = 0;
        if (p.exhaustIgnitionRate > 0 && s.heat > p.exhaustIgnitionHeat && s.fuel > p.exhaustPopFuelThreshold) {
            const fuelBand = FLAME_INTENSITY - p.exhaustPopFuelThreshold;
            const burnFraction = fuelBand > 0 ? Math.min(1, (s.fuel - p.exhaustPopFuelThreshold) / fuelBand) : 1;
            const burnedFuel = s.fuel * burnFraction;
            const chance = -Math.expm1(-p.exhaustIgnitionRate * burnedFuel * DT);
            if (random() < chance) {
                s.intensity = burnedFuel;
                s.fuel -= burnedFuel;
            }
        }
    }

    function create(params = defaults, random = Math.random) {
        let p;
        let legacy, airflowPrototype, v2, physical, v2Config, physicalConfig;
        let pedalModels, curveTorqueEngines, exhaustEngine, engines, exhaust;
        let forcedCut = false;
        let ticks = 0;

        function configure(params) {
            const next = { ...defaults, ...params };
            const v2Keys = ["target", "idleRpm", "startRpm", "fullRpm", "vacuum", "rise", "fill", "vent", "coast", "reserve"];
            if (!p || v2Keys.some(key => next[key] !== p[key])) v2Config = calibrateV2(next);
            p = next;
            physicalConfig = calibratePhysical(p);
        }

        function reset(initialRpm = p.rpm) {
            ticks = 0;
            forcedCut = false;
            legacy = { rotor: 0, manifold: 0, valve: false, torque: 0 };
            pedalModels = pedalTurboModels.map(model => ({
                ...model, state: { rotor: 0, rotorTarget: 0, manifold: 0, torque: 0, exhaustDrive: 0 }
            }));
            exhaustEngine = pedalModels.find(model => model.key === "pedalBoostLimit").state;
            exhaust = { heat: 0, fuel: 0, intensity: 0, injection: false, spark: false };
            airflowPrototype = { rotor: 0, manifold: 0, torque: 0 };
            v2 = v2State(p);
            physical = physicalState(p, physicalConfig.ambient);
            curveTorqueEngines = [legacy, ...pedalModels.map(model => model.state), airflowPrototype];
            engines = [...curveTorqueEngines, v2, physical];
            for (const engine of engines) {
                engine.rpm = initialRpm;
                engine.revLimiterTimer = 0;
                engine.revLimiterActive = false;
                engine.sparkCut = false;
                engine.sparkCutTicks = 0;
                engine.lastSparkCutTicks = 0;
                engine.loadTorque = 0;
            }
        }

        function step(pedal, mode, sparkCut = false) {
            forcedCut = sparkCut;
            const fixedRpm = mode === "dyno";
            const rpmOf = engine => fixedRpm ? p.rpm : engine.rpm;
            const v2Rpm = rpmOf(v2);
            const physicalRpm = rpmOf(physical);
            const idleFriction = p.startFriction + p.frictionPerRpm * p.idleRpm;
            const idleThrottle = idleFriction / (idleFriction + p.naTorque);
            const mechanicalThrottle = idleThrottle + (1 - idleThrottle) * pedal;
            const realThrottle = p.useMechanicalIdleThrottle ? mechanicalThrottle : pedal;
            const friction = (rpm, throttle = realThrottle) =>
                p.startFriction + rpm * (p.frictionPerRpm + p.pumpingPerRpm * (1 - throttle));
            for (const engine of engines) {
                const overRedline = rpmOf(engine) > p.redline;
                if (overRedline && !engine.revLimiterActive) engine.revLimiterTimer = 0;
                engine.revLimiterActive = overRedline ||
                    (engine.revLimiterActive && engine.revLimiterTimer + 1e-8 < p.revLimiterTime);
                if (engine.revLimiterActive) {
                    engine.revLimiterTimer = Math.min(p.revLimiterTime, engine.revLimiterTimer + DT);
                }
                engine.sparkCut = forcedCut || engine.revLimiterActive;
                if (engine.sparkCut) {
                    engine.sparkCutTicks++;
                } else if (engine.sparkCutTicks > 0) {
                    engine.lastSparkCutTicks = engine.sparkCutTicks;
                    engine.sparkCutTicks = 0;
                }
            }
            const firing = engine => pedal > 0 && !engine.sparkCut;
            const v2Firing = firing(v2);
            const physicalFiring = !physical.sparkCut;
            let gain = 0;
            if (p.target > 0) {
                gain = advanceV2(v2Config, v2, v2Rpm, pedal, v2Firing, DT);
            } else {
                Object.assign(v2, { boost: 0, rotor: 0, manifold: 0, valve: false, previousPedal: pedal, beforeLift: pedal });
            }
            const v2Friction = friction(v2Rpm);
            const physicalFriction = friction(physicalRpm, mechanicalThrottle);
            // Idle gets enough power to overcome its own friction. Above idle the same
            // power allowance supplies less torque, so it does not drive the engine up the rev range.
            const idleLoss = idleFriction + p.idleRpm * p.pumpingPerRpm * (1 - idleThrottle);
            const idleAllowance = idleLoss * p.idleRpm / Math.max(p.idleRpm, physicalRpm);
            const beforeFlow = physicalGrossTorque(p, pedal, physical.manifold / physicalConfig.ambient,
                physicalFriction, idleAllowance);
            const combustionFraction = physicalFiring && beforeFlow.available > 0 ?
                beforeFlow.delivered / beforeFlow.available : 0;
            const cylinderCharge = advancePhysical(physicalConfig, p, physical, physicalRpm, pedal, combustionFraction, DT);
            const physicalGross = physicalGrossTorque(p, pedal, cylinderCharge, physicalFriction, idleAllowance);
            v2.torque = (v2Firing ? (p.naTorque + v2Friction) * realThrottle + p.naTorque * p.efficiency * gain : 0) - v2Friction;
            physical.torque = (physicalFiring ? physicalGross.delivered : 0) - physicalFriction;

            if (p.target > 0) {
                advanceLegacy(p, legacy, rpmOf(legacy), pedal, realThrottle);
            } else {
                Object.assign(legacy, { rotor: 0, manifold: 0, valve: false });
            }
            for (const model of pedalModels) {
                const { state } = model;
                if (p.target > 0) {
                    advancePedalTurbo(p, model, rpmOf(state), pedal, firing(state));
                } else {
                    Object.assign(state, { rotor: 0, rotorTarget: 0, manifold: 0, exhaustDrive: 0 });
                }
            }
            if (p.target > 0) {
                advanceAirflowTurbo(p, physicalConfig, airflowPrototype, rpmOf(airflowPrototype), pedal,
                    firing(airflowPrototype));
            } else {
                Object.assign(airflowPrototype, { rotor: 0, manifold: 0 });
            }
            for (const engine of curveTorqueEngines) {
                const losses = friction(rpmOf(engine));
                const multiplier = Math.max(0, 1 + p.efficiency * engine.manifold);
                engine.torque = (firing(engine) ? (p.naTorque + losses) * realThrottle * multiplier : 0) - losses;
            }

            for (const engine of engines) {
                const rpm = rpmOf(engine);
                engine.loadTorque = mode === "load" ? p.load * square(rpm / p.rpm) : 0;
                const rpmChange = (engine.torque - engine.loadTorque) * DT / (p.crankInertia * RAD_PER_RPM);
                // Idle speed floor is a bench simplification shared by the models.
                engine.rpm = fixedRpm ? p.rpm : Math.max(p.idleRpm, rpm + rpmChange);
            }
            advanceExhaust(exhaust, p, exhaustEngine, pedal, realThrottle, random);
            ticks++;
        }

        function sample(pedal) {
            return { time: ticks * DT, pedal, forcedCut, legacy: { ...legacy }, exhaust: { ...exhaust },
                ...Object.fromEntries(pedalModels.map(({ key, state }) => [key, { ...state }])),
                airflowPrototype: { ...airflowPrototype }, v2: { ...v2 },
                physical: { ...physical, manifold: (physical.manifold - physicalConfig.ambient) / PA_PER_BAR } };
        }

        function warmup(duration, pedal, mode) {
            for (let i = 0; i < Math.round(duration / DT); i++) step(pedal, mode);
            ticks = 0;
        }

        configure(params);
        reset();
        return { configure, reset, step, sample, warmup };
    }

    return { defaults, presets, DT, FLAME_INTENSITY, benchTest, create, capacityPressure, fitCapacity, fitCompressorPoint, measureRise, fitRise };
})();

if (typeof module !== "undefined") module.exports = TurboSandbox;
