// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ClothingSimulationTeleportHelpers.h"
#include "ClothingSystemRuntimeTypes.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<bool> CVarClothTeleportOverride(TEXT("p.Cloth.TeleportOverride"), false, TEXT("Force console variable teleport override values over skeletal mesh properties.\n Default: false."));
static TAutoConsoleVariable<bool> CVarClothResetAfterTeleport(TEXT("p.Cloth.ResetAfterTeleport"), true, TEXT("Require p.Cloth.TeleportOverride. Reset the clothing after moving the clothing position (called teleport).\n Default: true."));
static TAutoConsoleVariable<float> CVarClothTeleportDistanceThreshold(TEXT("p.Cloth.TeleportDistanceThreshold"), 300.f, TEXT("Require p.Cloth.TeleportOverride. Conduct teleportation if the character's movement is greater than this threshold in 1 frame.\n Zero or negative values will skip the check.\n Default: 300."));
static TAutoConsoleVariable<float> CVarClothTeleportRotationThreshold(TEXT("p.Cloth.TeleportRotationThreshold"), 0.f, TEXT("Require p.Cloth.TeleportOverride. Rotation threshold in degrees, ranging from 0 to 180.\n Conduct teleportation if the character's rotation is greater than this threshold in 1 frame.\n Zero or negative values will skip the check.\n Default 0."));
static TAutoConsoleVariable<bool> CVarClothTeleportVelocityThresholds(TEXT("p.Cloth.TeleportVelocityThresholds"), false, TEXT("Treat the teleport thresholds as velocities, taken from their per frame values at 60 fps.\n Delta times of 1/60 s and above keep the per frame thresholds.\n Default: false."));

namespace UE::ClothingSimulation::TeleportHelpers
{
	EClothingTeleportMode CalculateClothingTeleport(EClothingTeleportMode CurrentTeleportMode, const FMatrix& CurRootBoneMat, const FMatrix& PrevRootBoneMat, bool bResetAfterTeleport, float TeleportDistanceThreshold, float TeleportRotationThreshold, float DeltaTime)
	{
		EClothingTeleportMode ClothTeleportMode = CurrentTeleportMode;

		// CVar overrides
		bool bResetAfterTeleportOverride;
		float TeleportDistanceThresholdOverride;
		float TeleportRotationThresholdOverride;

		if (CVarClothTeleportOverride.GetValueOnGameThread())
		{
			bResetAfterTeleportOverride = CVarClothResetAfterTeleport.GetValueOnGameThread();
			TeleportDistanceThresholdOverride = CVarClothTeleportDistanceThreshold.GetValueOnGameThread();
			TeleportRotationThresholdOverride = CVarClothTeleportRotationThreshold.GetValueOnGameThread();
		}
		else
		{
			bResetAfterTeleportOverride = bResetAfterTeleport;
			TeleportDistanceThresholdOverride = TeleportDistanceThreshold;
			TeleportRotationThresholdOverride = TeleportRotationThreshold;
		}

		const bool bVelocityThresholds = CVarClothTeleportVelocityThresholds.GetValueOnGameThread();
		if (bVelocityThresholds)
		{
			constexpr float ThresholdFrameRate = 60.f;  // The thresholds are per frame values at this frame rate
			const float ThresholdScale = DeltaTime * ThresholdFrameRate;
			if (ThresholdScale > 0.f && ThresholdScale < 1.f)
			{
				TeleportDistanceThresholdOverride *= ThresholdScale;
				if (TeleportRotationThresholdOverride > 0.f)
				{
					constexpr float MinRotationThreshold = 0.05f;  // Degrees, near the precision of the float trace
					TeleportRotationThresholdOverride = FMath::Max(TeleportRotationThresholdOverride * ThresholdScale, MinRotationThreshold);
				}
			}
		}

		// distance check 
		// TeleportDistanceThreshold is greater than Zero and not teleported yet
		const float ClothTeleportDistThresholdSquaredOverride = ComputeTeleportDistanceThresholdSquared(TeleportDistanceThresholdOverride);
		if (ClothTeleportDistThresholdSquaredOverride > 0 && ClothTeleportMode == EClothingTeleportMode::None)
		{
			float DistSquared = FVector::DistSquared(PrevRootBoneMat.GetOrigin(), CurRootBoneMat.GetOrigin());
			if (DistSquared > ClothTeleportDistThresholdSquaredOverride) // if it has traveled too far
			{
				ClothTeleportMode = bResetAfterTeleportOverride ? EClothingTeleportMode::TeleportAndReset : EClothingTeleportMode::Teleport;
			}
		}

		// rotation check
		// if TeleportRotationThreshold is greater than Zero and the user didn't do force teleport
		const float ClothTeleportCosineThresholdInRadOverride = ComputeTeleportCosineRotationThreshold(TeleportRotationThresholdOverride);
		if (ClothTeleportCosineThresholdInRadOverride < 1 && ClothTeleportMode == EClothingTeleportMode::None)
		{
			// Detect whether teleportation is needed or not
			float CosineTheta;
			if (bVelocityThresholds)
			{
				// Ignores uniform scale changes, but reads a scale sign flip as a rotation. Cloth does not support a non uniform scale.
				const FQuat DeltaRotation = FTransform(CurRootBoneMat).GetRotation() * FTransform(PrevRootBoneMat).GetRotation().Inverse();
				CosineTheta = (float)FMath::Cos(DeltaRotation.GetAngle());
			}
			else
			{
				// Legacy, reads a scale change as a rotation
				const FMatrix AInvB = CurRootBoneMat * PrevRootBoneMat.InverseFast();
				const float Trace = AInvB.M[0][0] + AInvB.M[1][1] + AInvB.M[2][2];
				CosineTheta = (Trace - 1.0f) / 2.0f; // trace = 1+2cos(theta) for a 3x3 matrix
			}

			if (CosineTheta < ClothTeleportCosineThresholdInRadOverride) // has the root bone rotated too much
			{
				ClothTeleportMode = bResetAfterTeleportOverride ? EClothingTeleportMode::TeleportAndReset : EClothingTeleportMode::Teleport;
			}
		}

		return ClothTeleportMode;
	}
}
