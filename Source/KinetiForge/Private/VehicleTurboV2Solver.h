// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#pragma once

#include "VehicleDrivetrainStructs.h"

namespace VehicleTurboV2
{
	struct FAntiLagCommand
	{
		float TargetRotor = 0.f;
		float SpeedDeficitForFullDrive = 1.f;
		float MaxTurbineDrive = 0.f;
	};

	const FVehicleTurboV2Calibration& Calibrate(const FVehicleEngineTurboConfig& Config, float EngineIdleRPM,
		FVehicleTurboV2Calibration& Cached);
	void Advance(const FVehicleTurboV2Calibration& Calibration, FVehicleTurboV2State& State,
		float RPM, float Throttle, bool bCombustion, float DeltaTime, bool& bBOVOpen, bool& bBOVEvent,
		const FAntiLagCommand& AntiLag = {});
	FAntiLagCommand UpdateAntiLag(const FVehicleEngineTurboConfig& Config, FVehicleEngineSimState& State,
		float RPM, float DeltaTime);
	float ManifoldPressure(const FVehicleTurboV2Calibration& Calibration, float RPM, float Throttle, float ChargeBoost);
	float SteadyChargeBoost(const FVehicleTurboV2Calibration& Calibration, float RPM);
	float EffectiveThrottle(const FVehicleEngineSimState& State);
	float TorqueGain(const FVehicleTurboV2Calibration& Calibration, const FVehicleEngineTurboConfig& Config,
		float RPM, float Throttle, float ChargeBoost);
}
