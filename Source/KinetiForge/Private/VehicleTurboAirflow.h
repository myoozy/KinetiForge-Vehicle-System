// Copyright (c) 2026 Zhengyi Miao (github.com/myoozy)

#pragma once

#include "CoreMinimal.h"

namespace VehicleTurboAirflow
{
	inline constexpr float DryAirGasConstant = 287.05f;
	inline constexpr float AirGamma = 1.4f;
	inline constexpr float PascalsPerBar = 100000.f;
	inline constexpr float CubicMetresPerLitre = 0.001f;
	inline constexpr float MetresPerMillimetre = 0.001f;
	inline constexpr float SecondsPerMinute = 60.f;
	inline constexpr float RevolutionsPerIntakeCycle = 2.f;

	inline float CircularOpeningArea(float DiameterMm)
	{
		return PI * FMath::Square(0.5f * DiameterMm * MetresPerMillimetre);
	}

	inline float CriticalPressureRatio()
	{
		static const float Ratio = FMath::Pow(2.f / (AirGamma + 1.f), AirGamma / (AirGamma - 1.f));
		return Ratio;
	}

	inline float NozzleFlow(float FirstPa, float SecondPa, float Area, float Temperature)
	{
		const float High = FMath::Max(FirstPa, SecondPa);
		if (Area <= 0.f || High <= 0.f || FirstPa == SecondPa) return 0.f;
		const float Ratio = FMath::Max(CriticalPressureRatio(), FMath::Min(FirstPa, SecondPa) / High);
		const float FlowFactor = FMath::Max(0.f, FMath::Pow(Ratio, 2.f / AirGamma)
			- FMath::Pow(Ratio, (AirGamma + 1.f) / AirGamma));
		return FMath::Sign(FirstPa - SecondPa) * Area * High
			* FMath::Sqrt(2.f * AirGamma * FlowFactor / (DryAirGasConstant * Temperature * (AirGamma - 1.f)));
	}

	inline float ManifoldPressureRatio(float CylinderDemand, float Area, float Temperature)
	{
		if (CylinderDemand <= 0.f) return 1.f;
		if (Area <= 0.f) return 0.f;

		// Throttle flow and cylinder demand scale with pipe pressure at a fixed pressure ratio.
		const float CriticalRatio = CriticalPressureRatio();
		const float ChokedRatio = NozzleFlow(1.f, CriticalRatio, Area, Temperature) / CylinderDemand;
		if (ChokedRatio <= CriticalRatio) return ChokedRatio;

		constexpr float PressureRatioTolerance = 1.f / 101325.f; // One Pa at standard pressure.
		float Low = CriticalRatio;
		float High = 1.f;
		while (High - Low > PressureRatioTolerance)
		{
			const float Middle = (Low + High) * 0.5f;
			if (NozzleFlow(1.f, Middle, Area, Temperature) > CylinderDemand * Middle) Low = Middle;
			else High = Middle;
		}
		return (Low + High) * 0.5f;
	}
}
