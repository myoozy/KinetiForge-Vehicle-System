// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#pragma once

#include "VehicleDrivetrainStructs.h"

namespace VehicleDualVolumeTurbo
{
	const FVehicleDualVolumeTurboCalibration& Calibrate(const FVehicleEngineTurboConfig& Config,
		float IdleRPM, float RedlineRPM, FVehicleDualVolumeTurboCalibration& Cached);
	void Advance(FVehicleDualVolumeTurboState& State, float RPM, float PhysicalThrottle, float DriverThrottle,
		bool bCombustion, float DeltaTime, bool& bValveEvent);
	float ChargeRatio(const FVehicleDualVolumeTurboState& State);
	float SteadyChargeRatio(const FVehicleDualVolumeTurboCalibration& Calibration, float RPM);
	float RatedSpeedFraction(const FVehicleDualVolumeTurboState& State);
	float ManifoldBoost(const FVehicleDualVolumeTurboState& State);
}
