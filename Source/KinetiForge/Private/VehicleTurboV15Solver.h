// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#pragma once

#include "VehicleDrivetrainStructs.h"

namespace VehicleTurboV15
{
	bool IsEnabled(const FVehicleEngineTurboConfig& Config);
	void Advance(const FVehicleEngineTurboConfig& Config, FVehicleTurboV15State& State, float IdleRPM,
		float RPM, float Throttle, bool bCombustion, float DeltaTime, bool& bValveEvent);
	float SteadyManifoldBoost(const FVehicleEngineTurboConfig& Config, float IdleRPM, float RPM);
	float TorqueMultiplier(const FVehicleEngineTurboConfig& Config, float ManifoldBoost);
}
