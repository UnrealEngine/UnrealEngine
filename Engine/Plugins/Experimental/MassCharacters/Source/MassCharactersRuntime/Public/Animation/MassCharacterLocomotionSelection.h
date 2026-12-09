// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Containers/ArrayView.h"
#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

#include "MassCharacterLocomotionSelection.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

/** Maps a local movement direction range to an animation. Authored config. */
USTRUCT(BlueprintType)
struct FMassCharacterDirectionalAnimationEntry
{
	GENERATED_BODY()

	/** Minimum angle (inclusive, degrees). 0 = forward, positive = right. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation,
		meta = (ClampMin = "-180.0", ClampMax = "180.0", UIMin = "-180.0", UIMax = "180.0"))
	float MinAngle = 0.0f;

	/** Maximum angle (degrees). Exclusive, except at +180, which is inclusive because that is the one boundary
	 *  value a normalized direction angle can actually take. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation,
		meta = (ClampMin = "-180.0", ClampMax = "180.0", UIMin = "-180.0", UIMax = "180.0"))
	float MaxAngle = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	FAnimSequenceTrackAutoPlayData AutoPlayData;

	/** Direction this animation represents (degrees). 0 = forward, 90 = right, -90 = left, 180 = backward.
	 *  The residual between the actual movement direction and this angle can be applied as a visual offset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation,
		meta = (ClampMin = "-180.0", ClampMax = "180.0", UIMin = "-180.0", UIMax = "180.0"))
	float CenterAngle = 0.0f;
};

/**
 * One stance's authored locomotion animation: an idle plus optional directional entries. With no
 * directional entries the stance holds its idle at any speed.
 */
USTRUCT(BlueprintType)
struct FMassCharacterStanceAnimSet
{
	GENERATED_BODY()

	/** Played below the movement threshold, and whenever no directional entry covers the direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion)
	FAnimSequenceTrackAutoPlayData IdleAnimation;

	/** Must cover the full -180 to +180 range when non-empty. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion)
	TArray<FMassCharacterDirectionalAnimationEntry> DirectionalAnimations;
};

/** Speed and play rate tuning for one stance. */
USTRUCT(BlueprintType)
struct FMassCharacterLocomotionTuning
{
	GENERATED_BODY()

	/** Below this speed the stance is treated as at rest. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion, meta = (ClampMin = "0.0"))
	float SpeedThreshold = 5.0f;

	/** Speed at which a directional clip plays at MaxPlayRate. At or below SpeedThreshold disables scaling. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion, meta = (ClampMin = "0.0"))
	float ReferenceSpeed = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion,
		meta = (ClampMin = "0.01", EditCondition = "ReferenceSpeed > SpeedThreshold"))
	float MinPlayRate = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion,
		meta = (ClampMin = "0.01", EditCondition = "ReferenceSpeed > SpeedThreshold"))
	float MaxPlayRate = 2.0f;

	/** Buckets the speed alpha driving PlayRate, so a jittering speed does not re-push the rate every frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion,
		meta = (ClampMin = "0.0", EditCondition = "ReferenceSpeed > SpeedThreshold"))
	float PlayRateAlphaSteps = 32.0f;

	/** Degrees of slack that keep the playing directional entry selected past its authored edge. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Locomotion,
		meta = (ClampMin = "0.0", ClampMax = "180.0", UIMax = "45.0"))
	float DirectionalHysteresis = 0.0f;
};

namespace UE::MassCharacters::Locomotion
{
	/** Degrees of authoring slack allowed when checking that ranges cover the circle. */
	inline constexpr float CoverageTolerance = 0.01f;

	/** What a stance resolved to for one entity this frame. */
	struct FStancePose
	{
		/** The pose to offer the full body slot. */
		FAnimSequenceTrackAutoPlayData Pose;

		/** Authored facing of the selected directional entry, or zero when the idle fallback was used. */
		float CenterAngle = 0.0f;

		/** False when the idle fallback was used, either at rest or because nothing covered the direction. */
		bool bUsedDirectional = false;
	};

	/**
	 * Resolves a stance to a pose from speed and local movement direction. Only directional clips are speed
	 * scaled. CurrentSequenceIndex is the caller's own previous selection, used for hysteresis.
	 */
	UE_API FStancePose EvaluateStancePose(const FMassCharacterStanceAnimSet& AnimSet,
		const FMassCharacterLocomotionTuning& Tuning, float Speed, float DirectionAngle, int32 CurrentSequenceIndex);

	/**
	 * Returns whether Angle falls inside [MinAngle, MaxAngle), handling ranges that wrap past 180. A MaxAngle
	 * of exactly +180 is inclusive, since a normalized angle can take +180 but not -180.
	 */
	inline bool IsAngleInRange(const float Angle, const float MinAngle, const float MaxAngle)
	{
		const bool bBelowMax = (MaxAngle >= 180.0f) ? (Angle <= MaxAngle) : (Angle < MaxAngle);
		return (MinAngle <= MaxAngle)
			? (Angle >= MinAngle && bBelowMax)
			: (Angle >= MinAngle || bBelowMax);
	}

	/**
	 * Returns whether Angle is inside the range or within Hysteresis degrees of either edge. Edge distance is
	 * a normalized delta, so the widening is correct across the +/-180 seam.
	 */
	inline bool IsAngleInWidenedRange(const float Angle, const float MinAngle, const float MaxAngle, const float Hysteresis)
	{
		if (IsAngleInRange(Angle, MinAngle, MaxAngle))
		{
			return true;
		}

		// Without this, an angle sitting exactly on the exclusive max edge is zero degrees past it and so
		// passes the widened test even with no hysteresis, letting both neighbours claim the edge.
		if (Hysteresis <= 0.0f)
		{
			return false;
		}

		const float PastMin = FMath::Abs(FRotator::NormalizeAxis(Angle - MinAngle));
		const float PastMax = FMath::Abs(FRotator::NormalizeAxis(Angle - MaxAngle));
		return PastMin <= Hysteresis || PastMax <= Hysteresis;
	}

	/**
	 * Picks the entry covering DirectionAngle, or null when nothing covers it. The entry already playing wins
	 * while still within its widened range. Only the first entry using CurrentSequenceIndex gets the widening.
	 */
	inline const FMassCharacterDirectionalAnimationEntry* SelectDirectionalEntry(
		const TConstArrayView<FMassCharacterDirectionalAnimationEntry> Entries, const float DirectionAngle,
		const int32 CurrentSequenceIndex, const float Hysteresis)
	{
		const bool bStickyEnabled = (Hysteresis > 0.0f);
		bool bStickyEvaluated = false;
		const FMassCharacterDirectionalAnimationEntry* BaseMatch = nullptr;

		for (const FMassCharacterDirectionalAnimationEntry& Entry : Entries)
		{
			if (bStickyEnabled && !bStickyEvaluated && Entry.AutoPlayData.SequenceIndex == CurrentSequenceIndex)
			{
				bStickyEvaluated = true;
				if (IsAngleInWidenedRange(DirectionAngle, Entry.MinAngle, Entry.MaxAngle, Hysteresis))
				{
					return &Entry;
				}
			}

			if (BaseMatch == nullptr && IsAngleInRange(DirectionAngle, Entry.MinAngle, Entry.MaxAngle))
			{
				BaseMatch = &Entry;
			}
		}

		return BaseMatch;
	}

	/**
	 * Quantizes a 0-1 speed alpha to Steps buckets, keeping the authored minimum and maximum exactly
	 * reachable. Steps at or below zero disables quantization.
	 */
	inline float QuantizeSpeedAlpha(const float Alpha, const float Steps)
	{
		return (Steps > 0.0f) ? (FMath::RoundToFloat(Alpha * Steps) / Steps) : Alpha;
	}

	/**
	 * Local movement direction in degrees, with the 2D ground speed in OutSpeed. 0 = forward, positive =
	 * right.
	 */
	inline float ComputeDirectionAngle(const FTransform& Transform, const FVector& Velocity, float& OutSpeed)
	{
		const FVector LocalVelocity = Transform.InverseTransformVectorNoScale(Velocity);
		OutSpeed = LocalVelocity.Size2D();
		return FMath::RadiansToDegrees(FMath::Atan2(LocalVelocity.Y, LocalVelocity.X));
	}

	/** Moves CurrentAngle toward Target at AlignSpeed degrees per second. An AlignSpeed of zero snaps. */
	inline float StepFacingAngle(const float CurrentAngle, const float Target, const float AlignSpeed,
		const float DeltaTime)
	{
		if (AlignSpeed <= 0.0f)
		{
			return Target;
		}

		const float MaxStep = AlignSpeed * DeltaTime;
		const float Delta = FRotator::NormalizeAxis(Target - CurrentAngle);
		return FRotator::NormalizeAxis(CurrentAngle + FMath::Clamp(Delta, -MaxStep, MaxStep));
	}

	/** The facing angle, in degrees, as a rotation about the up axis. */
	inline FQuat MakeFacingRotation(const float Angle)
	{
		return FQuat(FVector::UpVector, FMath::DegreesToRadians(Angle));
	}

	/** Returns whether Entries cover every direction, logging the first gap when they do not. */
	UE_API bool IsDirectionalCoverageComplete(TConstArrayView<FMassCharacterDirectionalAnimationEntry> Entries,
		const TCHAR* ArrayName);
}

#undef UE_API
