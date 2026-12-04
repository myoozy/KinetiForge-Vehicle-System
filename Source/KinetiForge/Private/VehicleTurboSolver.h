// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#pragma once

struct FVehicleEngineSimState;
struct FVehicleEngineTurboConfig;

namespace VehicleTurbo
{
	bool IsEnabled(const FVehicleEngineTurboConfig& Config);
	void Advance(const FVehicleEngineTurboConfig& Config, FVehicleEngineSimState& Engine, float IdleRPM,
		float RPM, bool bCombustion, float DeltaTime, bool& bBlowOffEvent);
	float FullPedalRotorTarget(const FVehicleEngineTurboConfig& Config, float RPM);
	float RPMForFullPedalRotor(const FVehicleEngineTurboConfig& Config, float Rotor);
	float SteadyManifoldBoost(const FVehicleEngineTurboConfig& Config, float RPM);
	float ApplyBoostToTorque(const FVehicleEngineTurboConfig& Config, float IndicatedTorque, float ManifoldBoost);
}
