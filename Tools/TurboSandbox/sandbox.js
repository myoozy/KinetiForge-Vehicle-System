/* Copyright (c) 2026 Zhengyi Miao (github.com/myoozy) */
"use strict";

(() => {
    const { defaults, presets, DT, FLAME_INTENSITY, benchTest, create, capacityPressure, fitCapacity, fitCompressorPoint,
        measureRise, fitRise } = TurboSandbox;
    const byId = id => document.getElementById(id);
    const controls = Object.fromEntries([...document.querySelectorAll("[id]")].map(node => [node.id, node]));
    const params = { ...defaults };
    const sim = create(params);
    const JOULES_PER_KILOJOULE = 1000;
    const SAMPLE_TICKS = 4;
    const HISTORY_SECONDS = 16;
    const EXHAUST_FLASH_SECONDS = 0.32;
    const colors = { pipe: "#6ee5ce", manifold: "#87aaff", v2Pipe: "#ffc681", v2Manifold: "#eca8d3",
        legacy: "#c0cad3", pedalBoostLimit: "#f5db80", capRpmFirst: "#be9ef7", capShaftLast: "#83c8f1",
        pedalPrototype: "#8fd4ed", airflowPrototype: "#e9ab98", linearRpmTarget: "#ff92a5" };
    const prototypeTraces = [
        ["show-pedal-boost-limit", "pedalBoostLimit", "按踏板限增压", colors.pedalBoostLimit, false],
        ["show-linear-rpm-target", "linearRpmTarget", "V1.5 旧线性轴速目标", colors.linearRpmTarget, true],
        ["show-cap-rpm-first", "capRpmFirst", "线性插值", colors.capRpmFirst, true],
        ["show-cap-shaft-last", "capShaftLast", "先乘后限", colors.capShaftLast, true],
        ["show-pedal-prototype", "prototype", "原轴速目标", colors.pedalPrototype, true],
        ["show-airflow-prototype", "airflowPrototype", "气流估算", colors.airflowPrototype, true]
    ];
    const chartChannels = {
        torque: { unit: "Nm", min: -50, max: 100, interval: 100, read: engine => engine.torque },
        rpm: { unit: "RPM", min: 0, max: 2000, interval: 2000, read: engine => engine.rpm },
        rotor: { unit: "% · 各模型的参考轴速", min: 0, max: 100, interval: 25,
            read: engine => 100 * engine.rotor },
        valve: { unit: "%", min: 0, max: 100, interval: 25, read: engine => 100 * engine.valve }
    };
    const tuningFields = [
        ["target", "目标增压 · bar", 0, 3, 0.05, "全油门增压基准。V1.5 用它乘以轴速曲线给出的增压比例。"],
        ["rotorEnergy", "转子储能 · kJ", ...benchTest.rotorEnergyRange, "any",
            "转子在 100% 轴速存了多少能量。调大后通常起转更慢、松油掉速也更慢。", JOULES_PER_KILOJOULE],
        ["freeFlow", "压气机流量能力 · kg/s", ...benchTest.freeFlowRange, "any",
            "以 100% 轴速、进出口压比为 1 时的修正流量来定标。调大后，在相同轴速和压比下能送更多空气。"]
    ];
    const prototypeFields = [
        ["exhaustDriveTime", "排气驱动响应 T95 · s", 0, 1, 0.001,
            "V1.5 点火恢复或中断后，排气驱动功率完成 95% 变化所需的时间。设为 0 时立即切换。"],
        ["rotorCoast", "转子滑行 T95 · s", 0.02, 5, 0.01, "无驱动时，转子从当前速度下降 95% 的时间。"],
        ["manifoldTime", "歧管压力响应 T95 · s", 0.02, 5, 0.01, "在压力目标固定时，歧管压力完成 95% 变化所用的时间。"]
    ];
    const exhaustFields = [
        ["exhaustFuelInputRate", "断火供入残油速率 · 1/s", 0, 50, "any",
            "红线转速、全油门、喷油但断火时，每秒进入排气的残油量。残油量以明火所需的燃烧量为 1。"],
        ["exhaustHighLoadUnburntFraction", "全油门未燃油比例 · %", 0, 100, "any",
            "正常点火时，全油门有多少比例的燃油未烧完。沿用 80% 到 90% 踏板之间渐增的富油区间。", 0.01],
        ["exhaustPopFuelThreshold", "起爆残油门槛", 0, FLAME_INTENSITY, "any",
            "残油超过门槛才可能放炮。一次烧掉的残油达到 1 就显示明火。"],
        ["exhaustIgnitionRate", "点燃率 · 1/s", 0, 50, "any",
            "排气够热且具备单位强度时的点燃率。设为零可关闭放炮。"],
        ["exhaustScavengingRate", "红线残油清扫率 · 1/s", 0, 20, "any"],
        ["exhaustIgnitionHeat", "点燃所需热度 · %", 0, 100, "any", undefined, 0.01],
        ["exhaustHeatUpTime", "升温时间常数 · s", 0, 60, "any"],
        ["exhaustCoolDownTime", "冷却时间常数 · s", 0, 60, "any"]
    ];
    const groups = [
        ["涡轮高级规格", false, [
            ["headRatio", "额定轴速零流量压比", 1.2, 6, 0.05],
            ["exhaustEnergy", "可用废气能量 · kJ/kg", 30, 280, 1],
            ["compressorEfficiency", "压气机效率", 0.35, 0.9, 0.01],
            ["bearingPower", "额定轴速轴承损耗 · W", 0, 60000, "any"]
        ]],
        ["发动机", false, [
            ["naTorque", "全油门基础扭矩 · Nm", 20, 800, 5],
            ["idleRpm", "怠速 · RPM", 500, 2000, 25], ["redline", "红线切火转速 · RPM", 2500, 9000, 50],
            ["revLimiterTime", "红线最短断火 · s", 0, 1, 0.001,
                "从首次检测到超红线起算。时间到且转速回到红线或以下，才恢复点火。"],
            ["crankInertia", "曲轴等效惯量 · kg·m²", 0.1, 4, 0.01],
            ["startFriction", "基础摩擦扭矩 · Nm", 0, 150, 1],
            ["frictionPerRpm", "机械摩擦系数 · Nm/RPM", 0, 0.05, 0.001],
            ["pumpingPerRpm", "关节气门泵气系数 · Nm/RPM", 0, 0.05, 0.001],
            ["vacuum", "怠速真空 · bar", -0.75, -0.01, 0.01], ["efficiency", "增压扭矩系数", 0, 1, 0.05]
        ]],
        ["气流估算与双容积的进气规格", false, [
            ["throttleArea", "节气门全开有效面积 · cm²", 2, 60, 0.5,
                "面积越小，相同开度和转速下节气门压降越大。"],
            ["displacement", "发动机排量 · L", 0.5, 6, 0.1], ["ve", "容积效率", 0.5, 1.2, 0.01],
            ["ambient", "环境绝压 · bar", 0.8, 1.2, "any"], ["temperature", "气体温度 · K", 250, 380, 1]
        ]],
        ["双容积气路与控制", false, [
            ["pipeVolume", "增压管路容积 · L", 0.5, 24, 0.1], ["manifoldVolume", "歧管容积 · L", 0.5, 16, 0.1],
            ["valveCrack", "BOV 开始开启压差 · bar", 0, 1, 0.01,
                "调小后，松油时泄压阀更早开始打开。"],
            ["valveTravel", "BOV 全开额外压差 · bar", 0.05, 1.5, 0.01,
                "从刚开到全开还要增加多少压差。调小后，阀在同样压差下开得更大。"],
            ["valveArea", "BOV 全开面积 · cm²", 0, 12, 0.1,
                "调大后，全开时排气更快，松油尖峰通常更低，补油时可能剩得更少。"],
            ["gateKp", "Wastegate 比例增益 · 1/bar", 0, 12, 0.1], ["gateKi", "Wastegate 积分增益 · 1/(bar·s)", 0, 20, 0.1]
        ]],
        ["Legacy、V2 与 V1.5 参数", false, [
            ["startRpm", "开始有正压 · RPM", 0, 6500, 50],
            ["rise", "转子上升时间 · s", 0.02, 5, 0.01, "Legacy、V2 和 V1.5 共用。在 V1.5 中，这是目标轴速固定时完成 95% 上升所用的时间。"],
            ["fill", "管压建立时间 · s", 0.02, 3, 0.01], ["vent", "泄压时间 · s", 0.02, 5, 0.01],
            ["fullRpm", "全增压参考引擎转速 · RPM", 1500, 8500, 50],
            ["coast", "转子空载衰减 T95 · s", 0.1, 5, 0.05], ["reserve", "压气机压力余量 · %", 5, 200, 1]
        ]]
    ];

    let history = [];
    let latest;
    let lastExhaustEvent;
    let pedal = 1;
    let paused = false;
    let replay;
    let shaftReplay;
    let restorePedal;
    let hover;
    let previousFrame;
    let timeDebt = 0;
    let sampleTicks = 0;
    let needsDraw = true;
    const benchMode = () => controls.bench.value;
    const parameterInputs = new Map();
    const displayValue = (value, scale) => String(Number((value / scale).toPrecision(7)));
    const replayKeys = new Set([...tuningFields, ...prototypeFields].map(([key]) => key));

    function addFields(body, fields) {
        for (const [key, label, min, max, increment, description, scale = 1] of fields) {
            const row = document.createElement("div");
            const fieldLabel = document.createElement("label");
            const input = document.createElement("input");
            row.className = "field";
            Object.assign(input, { type: "number", min: min / scale, max: max / scale,
                step: increment, id: `param-${key}` });
            fieldLabel.htmlFor = input.id;
            fieldLabel.textContent = label;
            row.append(fieldLabel, input);
            if (description) {
                const help = document.createElement("p");
                help.id = `${input.id}-help`;
                help.className = "field-help";
                help.textContent = description;
                input.setAttribute("aria-describedby", help.id);
                row.append(help);
            }
            const display = value => { input.value = displayValue(value, scale); };
            parameterInputs.set(key, display);
            display(params[key]);
            input.addEventListener("change", () => {
                if (!Number.isFinite(input.valueAsNumber)) {
                    display(params[key]);
                    return;
                }
                applyParameter(key, Math.min(max, Math.max(min, input.valueAsNumber * scale)));
            });
            body.append(row);
        }
    }

    function applyParameter(key, value) {
        params[key] = value;
        parameterInputs.get(key)(value);
        if (Object.hasOwn(presets.balanced, key)) controls["turbo-preset"].value = "custom";
        sim.configure(params);
        updateBench();
        controls["map-feedback"].textContent = "";
        if (shaftReplay !== undefined && (replayKeys.has(key) || key === "rpm" || key === "redline")) {
            startShaftReplay(shaftReplay);
        } else if (replayKeys.has(key)) startReplay();
        else needsDraw = true;
    }

    function updateBench() {
        if (!controls.calibration.open) return;
        const riseRPM = controls["spool-test-rpm"];
        const flowRPM = controls["capacity-test-rpm"];
        if (riseRPM.validity.valid) {
            const { boost, rise } = measureRise(params, riseRPM.valueAsNumber);
            controls["rise-result"].value = rise === null ? "当前配置未测得稳定正增压。" :
                `当前 10%–90% 起压 ${rise.toFixed(3)} s，稳态歧管压力 ${boost.toFixed(2)} bar。`;
        } else controls["rise-result"].value = "";
        controls["capacity-result"].value = flowRPM.validity.valid ?
            `涡轮在 100% 轴速时可支持 ${capacityPressure(params, flowRPM.valueAsNumber).toFixed(2)} bar 歧管压力。` : "";
        controls["rise-feedback"].textContent = "";
        controls["capacity-feedback"].textContent = "";
    }

    addFields(controls["engine-rpm-setting"], [
        ["rpm", "发动机参考转速 · RPM", 1000, 8500, 50, "定转速模式锁在这里。有负载模式用它作为起始转速和负载曲线的参考。"],
        ["load", "参考转速外部负载 · Nm", 0, 800, 5, "只在有负载模式生效。转速翻倍时，外部负载变成四倍。"]
    ]);
    const mechanicalIdleThrottle = controls["mechanical-idle-throttle"];
    mechanicalIdleThrottle.checked = params.useMechanicalIdleThrottle;
    parameterInputs.set("useMechanicalIdleThrottle", value => { mechanicalIdleThrottle.checked = value; });
    mechanicalIdleThrottle.addEventListener("change", () =>
        applyParameter("useMechanicalIdleThrottle", mechanicalIdleThrottle.checked));
    addFields(controls["tuning-settings"], tuningFields);
    addFields(controls["prototype-settings"], prototypeFields);
    addFields(controls["exhaust-settings"], exhaustFields);
    for (const [title, open, fields] of groups) {
        const section = document.createElement("details");
        const heading = document.createElement("summary");
        const body = document.createElement("div");
        section.open = open;
        heading.textContent = title;
        body.className = "fields";
        addFields(body, fields);
        section.append(heading, body);
        controls.settings.append(section);
    }

    function setPedal(value) {
        pedal = value;
        controls.pedal.value = 100 * value;
        controls["pedal-value"].value = `${Math.round(100 * value)}%`;
        needsDraw = true;
    }

    function renderStatus() {
        const status = paused ? "已暂停" : replay ? (replay.cut ? "重放断火再点火" : "重放松油再踩") : "运行中";
        controls["run-state"].textContent = `${status} · 固定步长 1 ms`;
        controls.pause.textContent = paused ? "继续" : "暂停";
        controls.step.disabled = !paused;
    }

    function changePaused(value) {
        paused = value;
        timeDebt = 0;
        renderStatus();
    }

    function endReplay() {
        if (!replay) return;
        replay = undefined;
        renderStatus();
    }

    function resetHistory() {
        latest = sim.sample(pedal);
        lastExhaustEvent = undefined;
        history = [latest];
        sampleTicks = 0;
        timeDebt = 0;
        hover = undefined;
        needsDraw = true;
    }

    function boundedInput(input, fallback) {
        const value = Number.isFinite(input.valueAsNumber) ? input.valueAsNumber : fallback;
        const bounded = Math.min(+input.max, Math.max(+input.min, value));
        input.value = bounded;
        return bounded;
    }

    function startReplay(cut = false, compareShaft = false) {
        shaftReplay = compareShaft ? cut : undefined;
        restorePedal = undefined;
        controls.lift.classList.remove("held");
        setPedal(1);
        sim.reset();
        sim.warmup(benchTest.duration, 1, benchMode());
        const duration = cut || compareShaft ? boundedInput(controls["cut-duration"], 0.05)
            : boundedInput(controls["lift-duration"], 0.45);
        const replayPedal = cut ? 1 : compareShaft ? 0 : boundedInput(controls["lift-pedal"], 0) / 100;
        const start = Math.round(1 / DT);
        replay = { start, end: start + Math.round(duration / DT), pedal: replayPedal, cut, active: false };
        resetHistory();
        changePaused(false);
    }

    function startShaftReplay(cut) {
        controls.bench.value = "dyno";
        controls.channel.value = "rotor";
        controls.window.value = "2";
        controls["show-pedal-boost-limit"].checked = true;
        controls["show-rotor-target"].checked = true;
        if (params.rpm > params.redline) {
            params.rpm = params.redline;
            parameterInputs.get("rpm")(params.rpm);
            sim.configure(params);
        }
        startReplay(cut, true);
    }

    function step() {
        const tick = Math.round(latest.time / DT);
        if (replay && !replay.active && tick >= replay.start) {
            setPedal(replay.pedal);
            replay.active = true;
        }
        if (replay && tick >= replay.end) {
            setPedal(1);
            endReplay();
        }
        sim.step(pedal, benchMode(), Boolean(replay?.cut && replay.active));
        latest = sim.sample(pedal);
        const { intensity } = latest.exhaust;
        if (intensity > 0) {
            const effect = intensity >= FLAME_INTENSITY ? "flame" : "pop";
            lastExhaustEvent = { time: latest.time, intensity, effect };
        }
        if (++sampleTicks === SAMPLE_TICKS) {
            sampleTicks = 0;
            history.push(latest);
            const limit = Math.ceil(HISTORY_SECONDS / (SAMPLE_TICKS * DT)) + 2;
            if (history.length > limit) history.shift();
        }
        needsDraw = true;
    }

    function startLift() {
        if (restorePedal !== undefined) return;
        endReplay();
        restorePedal = pedal;
        controls.lift.classList.add("held");
        setPedal(0);
    }

    function endLift() {
        if (restorePedal === undefined) return;
        setPedal(restorePedal);
        restorePedal = undefined;
        controls.lift.classList.remove("held");
    }

    controls.pedal.addEventListener("input", () => {
        endReplay();
        setPedal(controls.pedal.valueAsNumber / 100);
    });
    controls.lift.addEventListener("pointerdown", event => {
        if (event.button !== 0) return;
        controls.lift.setPointerCapture(event.pointerId);
        startLift();
    });
    controls.lift.addEventListener("lostpointercapture", endLift);
    controls.lift.addEventListener("keydown", event => {
        if (event.key !== " " && event.key !== "Enter") return;
        event.preventDefault();
        startLift();
    });
    controls.lift.addEventListener("keyup", endLift);
    controls.lift.addEventListener("blur", endLift);
    window.addEventListener("blur", endLift);
    controls.replay.addEventListener("click", () => startReplay());
    controls["shaft-coast-replay"].addEventListener("click", () => startShaftReplay(false));
    controls["shaft-cut-replay"].addEventListener("click", () => startShaftReplay(true));
    controls["cut-replay"].addEventListener("click", () => {
        controls.channel.value = "torque";
        startReplay(true);
    });
    controls["boost-curve-form"].addEventListener("submit", event => {
        event.preventDefault();
        const input = controls["boost-curve"];
        const status = controls["boost-curve-status"];
        const rows = input.value.split(/\r?\n/).map(row => row.trim()).filter(Boolean);
        const points = [];
        for (const row of rows) {
            const terms = row.split(/[,，]/).map(term => term.trim());
            const [shaft, pressure] = terms.map(Number);
            if (terms.length !== 2 || terms.includes("") || !Number.isFinite(shaft) || shaft < 0 || shaft > 1 ||
                !Number.isFinite(pressure) || pressure < 0 || pressure > 1 ||
                (points.length && shaft <= points.at(-1).shaft) || (shaft === 0 && pressure !== 0) ||
                (shaft === 1 && pressure !== 1)) {
                input.setAttribute("aria-invalid", "true");
                status.textContent = `检查这一行：${row}`;
                return;
            }
            points.push({ shaft, pressure });
        }
        input.removeAttribute("aria-invalid");
        params.boostCurve = points.length ? points : null;
        sim.configure(params);
        status.textContent = points.length ? `已应用 ${points.length} 个曲线点。` : "已恢复默认轴速平方曲线。";
        startReplay();
    });
    controls["rev-run"].addEventListener("click", () => {
        shaftReplay = undefined;
        endReplay();
        endLift();
        controls.bench.value = "free";
        controls.channel.value = "rpm";
        sim.reset(params.idleRpm);
        setPedal(1);
        resetHistory();
        changePaused(false);
    });
    controls.calibration.addEventListener("toggle", updateBench);
    const calibrations = [
        ["rise-calibration", "spool-test-rpm", "spool-time-goal", "rise-feedback", "rotorEnergy", fitRise,
            "当前工况和转子范围内未找到这个起压时间。", value => `已设转子储能 ${displayValue(value, JOULES_PER_KILOJOULE)} kJ。`],
        ["flow-calibration", "capacity-test-rpm", "capacity-goal", "capacity-feedback", "freeFlow", fitCapacity,
            "当前压比和流量范围无法达到这个高转压力。", value => `已设压气机流量能力 ${displayValue(value, 1)} kg/s。`]
    ];
    Object.assign(controls["spool-time-goal"], { min: DT, max: benchTest.duration });
    for (const [formID, rpmID, goalID, feedbackID, key, fit, failure, success] of calibrations) {
        controls[rpmID].addEventListener("change", updateBench);
        controls[formID].addEventListener("submit", event => {
            event.preventDefault();
            const value = fit(params, controls[rpmID].valueAsNumber, controls[goalID].valueAsNumber);
            if (value !== null) applyParameter(key, value);
            controls[feedbackID].textContent = value === null ? failure : success(value);
        });
    }
    controls["compressor-point"].addEventListener("submit", event => {
        event.preventDefault();
        const flow = fitCompressorPoint(params, controls["map-ratio"].valueAsNumber, controls["map-flow"].valueAsNumber);
        if (flow === null) {
            controls["map-feedback"].textContent = "该点超出当前压比或流量范围，请核对单位和额定轴速零流量压比。";
            return;
        }
        applyParameter("freeFlow", flow);
        controls["map-feedback"].textContent = `已设压气机流量能力 ${displayValue(flow, 1)} kg/s。`;
    });
    for (const button of document.querySelectorAll("[data-replay-duration]")) {
        button.addEventListener("click", () => {
            controls["lift-duration"].value = button.dataset.replayDuration;
            controls.channel.value = "rotor";
            startReplay();
        });
    }
    controls["turbo-preset"].addEventListener("change", event => {
        const preset = presets[event.target.value];
        if (!preset) return;
        for (const [key, value] of Object.entries(preset)) {
            params[key] = value;
            parameterInputs.get(key)(value);
        }
        sim.configure(params);
        updateBench();
        controls["map-feedback"].textContent = "";
        startReplay();
    });
    controls.pause.addEventListener("click", () => changePaused(!paused));
    controls.step.addEventListener("click", step);
    controls.reset.addEventListener("click", () => {
        shaftReplay = undefined;
        endReplay();
        endLift();
        setPedal(0);
        sim.reset();
        resetHistory();
    });
    controls.bench.addEventListener("change", () => {
        shaftReplay = undefined;
        endReplay();
        sim.reset(benchMode() === "free" ? params.idleRpm : params.rpm);
        resetHistory();
    });
    for (const id of [...prototypeTraces.map(([id]) => id), "show-legacy", "compare", "show-physical", "window", "channel", "show-rotor-target"]) {
        controls[id].addEventListener("change", () => { needsDraw = true; });
    }

    const pressureChart = byId("pressure-chart");
    const engineChart = byId("engine-chart");
    const pressureContext = pressureChart.getContext("2d");
    const engineContext = engineChart.getContext("2d");
    const margins = { left: 47, top: 7, right: 12, bottom: 25 };

    function series(name, color, read, dashed = false) {
        return { name, color, read, dashed };
    }

    function legend(element, traces, sample, decimals) {
        const parts = traces.map(trace => {
            const item = document.createElement("span");
            const swatch = document.createElement("i");
            swatch.style.setProperty("--series", trace.color);
            if (trace.dashed) swatch.className = "dashed";
            item.append(swatch, document.createTextNode(`${trace.name} ${trace.read(sample).toFixed(decimals)}`));
            return item;
        });
        element.replaceChildren(...parts);
    }

    function sizeContext(canvas, context) {
        const { width, height } = canvas.getBoundingClientRect();
        const density = window.devicePixelRatio || 1;
        const w = Math.round(width * density);
        const h = Math.round(height * density);
        if (canvas.width !== w || canvas.height !== h) {
            canvas.width = w;
            canvas.height = h;
        }
        context.setTransform(density, 0, 0, density, 0, 0);
        context.clearRect(0, 0, width, height);
        return { width, height };
    }

    function drawChart(canvas, context, view, traces, low, high, interval, cursor) {
        const { width, height } = sizeContext(canvas, context);
        const { left, top } = margins;
        const right = width - margins.right;
        const bottom = height - margins.bottom;
        const x = time => left + (right - left) * (time - view.start) / (view.end - view.start);
        const y = value => bottom - (bottom - top) * (value - low) / (high - low);
        const segment = (x1, y1, x2, y2) => {
            context.beginPath();
            context.moveTo(x1, y1);
            context.lineTo(x2, y2);
            context.stroke();
        };

        context.font = "11px Consolas, monospace";
        context.lineWidth = 1;
        context.fillStyle = "#9eb0bd";
        context.textAlign = "right";
        const yInterval = (high - low) / interval > 8 ? interval * Math.ceil((high - low) / interval / 8) : interval;
        for (let value = Math.ceil(low / yInterval) * yInterval; value <= high; value += yInterval) {
            const position = y(value);
            context.strokeStyle = value === 0 ? "#657984" : "#34434e";
            segment(left, position, right, position);
            const label = Number.isInteger(value) && interval >= 1 ? value.toString() : value.toFixed(1);
            context.fillText(label, left - 7, position + 4);
        }
        context.textAlign = "center";
        context.strokeStyle = "#34434e";
        const seconds = view.end - view.start;
        const tick = seconds / (width < 465 ? 4 : 8);
        for (let time = Math.ceil(view.start / tick) * tick; time <= view.end; time += tick) {
            const position = x(time);
            segment(position, top, position, bottom);
            if (position <= right - 4) context.fillText(`${time.toFixed(tick < 1 ? 2 : 0)}s`, position, height - 7);
        }

        context.save();
        context.beginPath();
        context.rect(left, top, right - left, bottom - top);
        context.clip();
        context.fillStyle = "#ffc68114";
        let liftStart;
        for (const point of view.points) {
            const interrupted = point.pedal < 1 || point.forcedCut;
            if (interrupted && liftStart === undefined) liftStart = point.time;
            if (!interrupted && liftStart !== undefined) {
                context.fillRect(x(liftStart), top, x(point.time) - x(liftStart), bottom - top);
                liftStart = undefined;
            }
        }
        if (liftStart !== undefined) context.fillRect(x(liftStart), top, x(latest.time) - x(liftStart), bottom - top);

        for (const trace of traces) {
            context.strokeStyle = trace.color;
            context.lineWidth = trace.dashed ? 1.4 : 2;
            context.setLineDash(trace.dashed ? [5, 4] : []);
            context.beginPath();
            for (let i = 0; i < view.points.length; i++) {
                const point = view.points[i];
                if (i === 0) context.moveTo(x(point.time), y(trace.read(point)));
                else context.lineTo(x(point.time), y(trace.read(point)));
            }
            context.stroke();
            if (cursor) {
                context.fillStyle = trace.color;
                context.beginPath();
                context.arc(x(cursor.time), y(trace.read(cursor)), 3, 0, 2 * Math.PI);
                context.fill();
            }
        }
        if (cursor) {
            context.strokeStyle = "#b8c8d4";
            context.lineWidth = 1;
            context.setLineDash([3, 3]);
            segment(x(cursor.time), top, x(cursor.time), bottom);
        }
        context.restore();
    }

    function renderExhaust() {
        const { heat, fuel, injection, spark } = latest.exhaust;
        const recent = lastExhaustEvent && latest.time - lastExhaustEvent.time < EXHAUST_FLASH_SECONDS;
        const labels = { flame: "有明火", pop: "无明火" };
        controls["exhaust-display"].dataset.effect = recent ? lastExhaustEvent.effect : "idle";
        controls["exhaust-effect"].textContent = recent ? `放炮 · ${labels[lastExhaustEvent.effect]}` : "无放炮";
        controls["exhaust-last"].textContent = lastExhaustEvent
            ? `最近 ${lastExhaustEvent.time.toFixed(3)} s · ${labels[lastExhaustEvent.effect]} · 强度 ${lastExhaustEvent.intensity.toFixed(2)}`
            : "试试「断火再点火」";
        controls["exhaust-combustion"].textContent = injection ? (spark ? "正常燃烧" : "断火仍喷油") : "断油";
        controls["exhaust-heat"].value = `${(100 * heat).toFixed(1)}%`;
        controls["exhaust-fuel"].value = fuel.toFixed(3);
    }

    function render() {
        renderExhaust();
        const seconds = +controls.window.value;
        const end = Math.max(seconds, latest.time);
        const start = end - seconds;
        const points = history.filter(point => point.time >= start - SAMPLE_TICKS * DT);
        if (points[points.length - 1] !== latest) points.push(latest);
        const view = { points, start, end };
        let cursor;
        if (hover !== undefined) {
            const time = start + seconds * hover;
            if (time <= latest.time) cursor = points.reduce((best, point) =>
                Math.abs(point.time - time) < Math.abs(best.time - time) ? point : best);
        }
        const sample = cursor || latest;
        const pressureTraces = [];
        const channel = chartChannels[controls.channel.value];
        const engineTraces = [];
        const visiblePrototypes = prototypeTraces.filter(([id]) => controls[id].checked);
        for (const [, key, name, color, dashed] of visiblePrototypes) {
            pressureTraces.push(series(name, color, point => point[key].manifold, dashed));
            if (controls.channel.value !== "valve") {
                engineTraces.push(series(name, color, point => channel.read(point[key]), dashed));
            }
        }
        if (controls["show-legacy"].checked) {
            pressureTraces.push(series("Legacy 歧管", colors.legacy, point => point.legacy.manifold, true));
            engineTraces.push(series("Legacy", colors.legacy, point => channel.read(point.legacy), true));
        }
        if (controls["show-physical"].checked) {
            pressureTraces.push(series("双容积管压", colors.pipe, point => point.physical.boost),
                series("双容积歧管", colors.manifold, point => point.physical.manifold));
            engineTraces.push(series("双容积", colors.pipe, point => channel.read(point.physical)));
        }
        if (controls.compare.checked) {
            pressureTraces.push(series("V2 管压", colors.v2Pipe, point => point.v2.boost, true),
                series("V2 歧管", colors.v2Manifold, point => point.v2.manifold, true));
            engineTraces.push(series("V2 对照", colors.v2Pipe, point => channel.read(point.v2), true));
        }
        if (controls.channel.value === "rpm") {
            engineTraces.push(series("红线", "#ff8e7e", () => params.redline, true));
        }
        const showShaft = controls.channel.value === "rotor";
        controls["rotor-target-toggle"].hidden = !showShaft;
        if (showShaft && controls["show-rotor-target"].checked) {
            engineTraces.push(series("V1.5 目标轴速", "#ff986d", point => 100 * point.pedalBoostLimit.rotorTarget, true));
        }

        let pressureHigh = Math.max(0.5, params.target);
        let engineHigh = channel.max;
        let engineLow = channel.min;
        for (const point of points) {
            for (const trace of pressureTraces) pressureHigh = Math.max(pressureHigh, trace.read(point));
            for (const trace of engineTraces) {
                const value = trace.read(point);
                engineHigh = Math.max(engineHigh, value);
                engineLow = Math.min(engineLow, value);
            }
        }
        const [, liveKey, liveName] = visiblePrototypes[0] ?? prototypeTraces[0];
        const liveEngine = latest[liveKey];
        const liveRpm = Math.round(liveEngine.rpm);
        controls["live-rpm"].textContent = benchMode() === "dyno" ? `${liveRpm} RPM` : `${liveName} ${liveRpm} RPM`;
        controls.clock.textContent = `${latest.time.toFixed(3)} s`;
        const cutTime = liveEngine.sparkCut ? liveEngine.sparkCutTicks : liveEngine.lastSparkCutTicks;
        const cutStatus = liveEngine.sparkCut ? (liveEngine.revLimiterActive ? "红线断火" : "试验断火") : "上次断火";
        controls["engine-unit"].textContent = channel.unit +
            (cutTime > 0 ? ` · ${liveName} ${cutStatus} ${(cutTime * DT).toFixed(3)} s` : "");
        controls["engine-load-status"].textContent = benchMode() === "load" ?
            `${liveName}的外部负载 ${Math.round(latest[liveKey].loadTorque)} Nm` :
            benchMode() === "free" ? "空挡只模拟发动机自身阻力。" : "试验台保持发动机转速固定。";
        controls["pressure-cursor"].textContent = cursor ?
            `${cursor.time.toFixed(3)} s  ·  油门 ${(100 * cursor.pedal).toFixed(0)}%${cursor.forcedCut ? " · 试验断火" : ""}` :
            "阴影为部分油门、松油或试验断火 · 移动指针读取历史时刻";
        legend(controls["pressure-legend"], pressureTraces, sample, 3);
        legend(controls["engine-legend"], engineTraces, sample, 0);
        drawChart(pressureChart, pressureContext, view, pressureTraces, -1, Math.ceil((pressureHigh + 0.05) * 2) / 2, 0.5, cursor);
        drawChart(engineChart, engineContext, view, engineTraces, engineLow,
            Math.ceil(engineHigh / channel.interval) * channel.interval, channel.interval, cursor);
        needsDraw = false;
    }

    for (const canvas of [pressureChart, engineChart]) {
        canvas.addEventListener("pointermove", event => {
            const rect = canvas.getBoundingClientRect();
            hover = Math.max(0, Math.min(1, (event.clientX - rect.left - margins.left) /
                (rect.width - margins.left - margins.right)));
            needsDraw = true;
        });
        canvas.addEventListener("pointerleave", () => { hover = undefined; needsDraw = true; });
    }
    new ResizeObserver(() => { needsDraw = true; }).observe(pressureChart);

    function frame(now) {
        if (!paused && previousFrame !== undefined) {
            timeDebt += Math.min((now - previousFrame) / 1000, 0.1);
            while (timeDebt >= DT) {
                step();
                timeDebt -= DT;
            }
        }
        if (needsDraw) render();
        previousFrame = now;
        requestAnimationFrame(frame);
    }

    updateBench();
    startReplay();
    requestAnimationFrame(frame);
})();
