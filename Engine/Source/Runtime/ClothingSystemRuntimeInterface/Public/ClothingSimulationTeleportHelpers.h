// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Math/UnrealMathUtility.h"

enum class EClothingTeleportMode : uint8;

namespace UE::ClothingSimulation::TeleportHelpers
{
	inline float ComputeTeleportCosineRotationThreshold(float ThresholdInDegrees)
	{
		// Threshold <= 0 disables check.
		// Cos(0) = 1, so set to 1 for all negative values.
		// CalculateClothingTeleport will use ClothTeleportCosineThreshold >= 1 to disable.
		return ThresholdInDegrees > 0.f ? FMath::Cos(FMath::DegreesToRadians(ThresholdInDegrees)) : 1.f;
	}

	inline float ComputeTeleportDistanceThresholdSquared(float ThresholdDistance)
	{
		// Threshold <= 0 disables check.
		return ThresholdDistance > 0.f ? FMath::Square(ThresholdDistance) : 0.f;
	}

	/**
	 * @param TeleportDistanceThreshold Distance threshold. Zero or negative values skip the check.
	 * @param TeleportRotationThreshold Rotation threshold in degrees. Zero or negative values skip the check.
	 * @param DeltaTime Dilated time elapsed since PrevRootBoneMat, matching the solver step, used to read the thresholds as velocities. Zero, or 1/60 s and above, keeps the per frame thresholds.
	 */
	CLOTHINGSYSTEMRUNTIMEINTERFACE_API EClothingTeleportMode CalculateClothingTeleport(EClothingTeleportMode CurrentTeleportMode, const FMatrix& CurRootBoneMat, const FMatrix& PrevRootBoneMat, bool bResetAfterTeleport, float TeleportDistanceThreshold, float TeleportRotationThreshold, float DeltaTime);

	UE_DEPRECATED(6.0, "Use the overload taking the distance threshold, the rotation threshold in degrees and the delta time instead.")
	inline EClothingTeleportMode CalculateClothingTeleport(EClothingTeleportMode CurrentTeleportMode, const FMatrix& CurRootBoneMat, const FMatrix& PrevRootBoneMat, bool bResetAfterTeleport, float ClothTeleportDistThresholdSquared, float ClothTeleportCosineThresholdInRad)
	{
		constexpr float DeltaTime = 0.f;  // Keeps the per frame thresholds
		return CalculateClothingTeleport(CurrentTeleportMode, CurRootBoneMat, PrevRootBoneMat, bResetAfterTeleport, FMath::Sqrt(ClothTeleportDistThresholdSquared), FMath::RadiansToDegrees(FMath::Acos(ClothTeleportCosineThresholdInRad)), DeltaTime);
	}
};
