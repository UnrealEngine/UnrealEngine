// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/MassCharacterLocomotionSelection.h"

#include "MassCharacterTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterLocomotionSelection)

namespace UE::MassCharacters::Locomotion
{
	FStancePose EvaluateStancePose(const FMassCharacterStanceAnimSet& AnimSet,
		const FMassCharacterLocomotionTuning& Tuning, const float Speed, const float DirectionAngle,
		const int32 CurrentSequenceIndex)
	{
		FStancePose Result;

		const bool bIsMoving = (Speed > Tuning.SpeedThreshold);
		if (bIsMoving)
		{
			if (const FMassCharacterDirectionalAnimationEntry* Entry = SelectDirectionalEntry(
				AnimSet.DirectionalAnimations, DirectionAngle, CurrentSequenceIndex, Tuning.DirectionalHysteresis))
			{
				Result.Pose = Entry->AutoPlayData;
				Result.CenterAngle = Entry->CenterAngle;
				Result.bUsedDirectional = true;
			}
		}

		if (!Result.bUsedDirectional)
		{
			// Reached either at rest or because the authored set does not cover this direction. Validation
			// reports incomplete coverage but cannot stop a spawn, so the fallback has to be unconditional.
			Result.Pose = AnimSet.IdleAnimation;
			return Result;
		}

		const bool bScalePlayRate = (Tuning.ReferenceSpeed > Tuning.SpeedThreshold);
		if (bScalePlayRate)
		{
			const float RawAlpha = FMath::Clamp(
				FMath::GetRangePct(Tuning.SpeedThreshold, Tuning.ReferenceSpeed, Speed), 0.0f, 1.0f);
			const float Alpha = QuantizeSpeedAlpha(RawAlpha, Tuning.PlayRateAlphaSteps);
			Result.Pose.PlayRate = FMath::Lerp(Tuning.MinPlayRate, Tuning.MaxPlayRate, Alpha);
		}

		return Result;
	}

	bool IsDirectionalCoverageComplete(const TConstArrayView<FMassCharacterDirectionalAnimationEntry> Entries,
		const TCHAR* ArrayName)
	{
		if (Entries.IsEmpty())
		{
			UE_LOGF(LogMassCharacters, Error, "%ls is empty. At least one entry covering the full circle is required.", ArrayName);
			return false;
		}

		TArray<TPair<float, float>, TInlineAllocator<16>> Ranges;
		Ranges.Reserve(Entries.Num() + 1);

		for (const FMassCharacterDirectionalAnimationEntry& Entry : Entries)
		{
			const float Min = FMath::Clamp(Entry.MinAngle, -180.0f, 180.0f);
			const float Max = FMath::Clamp(Entry.MaxAngle, -180.0f, 180.0f);

			if (Min <= Max)
			{
				if (Max - Min > CoverageTolerance)
				{
					Ranges.Emplace(Min, Max);
				}
			}
			else
			{
				// Wraps past the seam at +/-180, so it covers two arcs: up to +180, and on from -180.
				Ranges.Emplace(Min, 180.0f);
				if (Max - -180.0f > CoverageTolerance)
				{
					Ranges.Emplace(-180.0f, Max);
				}
			}
		}

		Ranges.Sort([](const TPair<float, float>& A, const TPair<float, float>& B) { return A.Key < B.Key; });

		// Walk from the start of the circle, extending as far as the ranges reach without a break. Ranges are
		// half open except at +180, which is why reaching 180 is enough to be complete: an end of exactly 180
		// can only come from an entry that includes it.
		float CoveredTo = -180.0f;
		for (const TPair<float, float>& Range : Ranges)
		{
			if (Range.Key > CoveredTo + CoverageTolerance)
			{
				break;
			}
			CoveredTo = FMath::Max(CoveredTo, Range.Value);
		}

		// Only a range ending at exactly +180 includes it, so anything short leaves +180 on the idle.
		if (CoveredTo < 180.0f)
		{
			UE_LOGF(LogMassCharacters, Error,
				"%ls has a gap starting at %.2f degrees. Entries must cover the full -180 to +180 range.",
				ArrayName, CoveredTo);
			return false;
		}

		return true;
	}
}
