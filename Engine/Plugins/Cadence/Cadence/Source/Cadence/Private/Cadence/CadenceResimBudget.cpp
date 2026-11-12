// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceResimBudget.h"

#include "Math/UnrealMathUtility.h"

namespace UE::Cadence::ResimBudget
{
	double Pressure(double Level, double Capacity)
	{
		return (Capacity > 0.0) ? FMath::Clamp(Level / Capacity, 0.0, 1.0) : 0.0;
	}

	double PredictsAllowanceSeconds(double RemainingSeconds, double Pressure, float PressureWeight, float ReserveMs)
	{
		const double Kept = 1.0 - FMath::Max(static_cast<double>(PressureWeight), 0.0) * FMath::Clamp(Pressure, 0.0, 1.0);
		const double Allowance = FMath::Max(RemainingSeconds, 0.0) * FMath::Max(Kept, 0.0) - FMath::Max(static_cast<double>(ReserveMs), 0.0) / 1000.0;
		return FMath::Max(Allowance, 0.0);
	}

	double LowestAllowance(double A, double B)
	{
		if (A < 0.0)
		{
			return B;
		}
		return (B < 0.0) ? A : FMath::Min(A, B);
	}

	double MaxStepSecondsFrom(float MaxStepMs)
	{
		return (MaxStepMs > 0.0f) ? static_cast<double>(MaxStepMs) / 1000.0 : TNumericLimits<double>::Max();
	}

	double FrameBudgetSeconds(double StepSeconds, float FrameBudgetPhysicsSteps, float FrameBudgetMs)
	{
		if (FrameBudgetMs > 0.0f)
		{
			return static_cast<double>(FrameBudgetMs) / 1000.0;
		}
		if (FrameBudgetPhysicsSteps > 0.0f && StepSeconds > 0.0)
		{
			return StepSeconds * static_cast<double>(FrameBudgetPhysicsSteps);
		}
		return 0.0;
	}

	double ResimBudgetSeconds(double FrameBudgetSeconds, double FrameSpendSeconds, float ReserveMs, float FloorMs)
	{
		const double Left = FrameBudgetSeconds - FMath::Max(FrameSpendSeconds, 0.0) - FMath::Max(static_cast<double>(ReserveMs), 0.0) / 1000.0;
		return FMath::Max(Left, FMath::Max(static_cast<double>(FloorMs), 0.0) / 1000.0);
	}

	int32 GroupFramesFor(double RemainingBudgetSeconds, double LastStepSeconds, uint64 FramesLeft)
	{
		if (FramesLeft <= 1 || LastStepSeconds <= 0.0)
		{
			return 1;
		}
		/** A budget already spent still pays for one step: the rest of the resim folds into it, up to the time cap. */
		const double Affordable = FMath::Max(FMath::Floor(FMath::Max(RemainingBudgetSeconds, 0.0) / LastStepSeconds), 1.0);
		if (Affordable >= static_cast<double>(FramesLeft))
		{
			return 1;
		}
		const double Group = FMath::CeilToDouble(static_cast<double>(FramesLeft) / Affordable);
		return static_cast<int32>(FMath::Clamp(Group, 1.0, static_cast<double>(TNumericLimits<int32>::Max())));
	}

	uint64 LastFrameUnderTimeCap(uint64 First, uint64 Last, TFunctionRef<double(uint64)> FrameDtOf, double MaxStepSeconds)
	{
		if (Last <= First || MaxStepSeconds <= 0.0)
		{
			return First;
		}
		double Summed = FMath::Max(FrameDtOf(First), 0.0);
		uint64 Frame = First;
		while (Frame < Last)
		{
			const double Next = FMath::Max(FrameDtOf(Frame + 1), 0.0);
			/** The cap is on the summed dt; a group of one frame stands whatever that frame's dt. */
			if (Summed + Next > MaxStepSeconds + UE_DOUBLE_SMALL_NUMBER)
			{
				break;
			}
			Summed += Next;
			++Frame;
		}
		return Frame;
	}

	int32 FewestSteps(int32 AccurateHeadFrames, uint64 FramesLeft, double RemainingRecordedSeconds, double MaxStepSeconds)
	{
		/** The head never exceeds AccurateHeadFrames, an int32, and the rest is held to what an int32 count of steps still has room for. */
		const int32 HeadSteps = static_cast<int32>(FMath::Min<uint64>(static_cast<uint64>(FMath::Max(AccurateHeadFrames, 0)), FramesLeft));
		const uint64 Rest = FramesLeft - static_cast<uint64>(HeadSteps);
		const int32 RestSteps = static_cast<int32>(FMath::Min<uint64>(Rest, static_cast<uint64>(TNumericLimits<int32>::Max() - HeadSteps)));
		if (RestSteps == 0)
		{
			return HeadSteps;
		}
		if (MaxStepSeconds <= 0.0 || RemainingRecordedSeconds <= 0.0)
		{
			return HeadSteps + 1;
		}
		const double Groups = FMath::CeilToDouble(RemainingRecordedSeconds / MaxStepSeconds);
		return HeadSteps + static_cast<int32>(FMath::Clamp(Groups, 1.0, static_cast<double>(RestSteps)));
	}

	int32 FewestStepsPacked(int32 AccurateHeadFrames, uint64 First, uint64 Last, TFunctionRef<double(uint64)> FrameDtOf, double MaxStepSeconds)
	{
		if (Last < First)
		{
			return 0;
		}
		const uint64 FramesLeft = Last - First + 1;
		const int32 HeadSteps = static_cast<int32>(FMath::Min<uint64>(static_cast<uint64>(FMath::Max(AccurateHeadFrames, 0)), FramesLeft));
		uint64 Frame = First + static_cast<uint64>(HeadSteps);
		if (Frame > Last)
		{
			return HeadSteps;
		}
		if (MaxStepSeconds <= 0.0)
		{
			return HeadSteps + 1;
		}
		/** Each group runs to the last frame the cap admits, so the count is what the resim will take, frame by frame where the frames are long. */
		int32 Steps = HeadSteps;
		while (Frame <= Last && Steps < TNumericLimits<int32>::Max())
		{
			const uint64 GroupLast = LastFrameUnderTimeCap(Frame, Last, FrameDtOf, MaxStepSeconds);
			++Steps;
			if (GroupLast >= Last)
			{
				break;
			}
			Frame = GroupLast + 1;
		}
		return Steps;
	}
}
