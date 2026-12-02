// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/Function.h"

namespace UE::Cadence
{
	/** The predicts circuit breaker as Cadence reads it at a drive or around a step: the per-tick budget, what is left of it, and the abort bucket. */
	struct FCadencePredictsBudgetState
	{
		double BudgetSeconds = 0.0;
		double SpentSeconds = 0.0;
		double RemainingSeconds = 0.0;
		double Level = 0.0;
		double Capacity = 0.0;
		bool bAbortedThisFrame = false;
		bool bTripped = false;
	};
}

/** The budgets a game-thread resim fits into, the frame's (cadence.Perf.FrameBudget*) and the predicts circuit breaker's (cadence.Perf.UsePredictsBudget), and the sizing of a coalesced resim's steps against them (cadence.Resim.Coalescing.*): pure functions, tested on their own. */
namespace UE::Cadence::ResimBudget
{
	/** The abort bucket's pressure in 0..1: its level over its capacity; 0 without a capacity. */
	CADENCE_API double Pressure(double Level, double Capacity);

	/** What a resim may charge the predicts budget: the remainder times (1 - PressureWeight x Pressure), less the reserve; never below 0. */
	CADENCE_API double PredictsAllowanceSeconds(double RemainingSeconds, double Pressure, float PressureWeight, float ReserveMs);

	/** The tighter of two allowances, a negative one being absent: the lowest present, negative when neither is. */
	CADENCE_API double LowestAllowance(double A, double B);

	/** The time cap in seconds from cadence.Resim.Coalescing.MaxStepMs; the double's largest value at 0 or below, no cap. */
	CADENCE_API double MaxStepSecondsFrom(float MaxStepMs);

	/** The frame budget in seconds: FrameBudgetMs when positive, else the physics step times FrameBudgetPhysicsSteps; 0 when neither is set, meaning no frame budget. */
	CADENCE_API double FrameBudgetSeconds(double StepSeconds, float FrameBudgetPhysicsSteps, float FrameBudgetMs);

	/** What a resim starting now may spend: the frame budget less what the frame has spent and the reserve kept for the frame's tail, never below FloorMs. */
	CADENCE_API double ResimBudgetSeconds(double FrameBudgetSeconds, double FrameSpendSeconds, float ReserveMs, float FloorMs);

	/** The frames the next step folds: 1 while the steps the remaining budget pays for at the last step's cost cover every frame left, else the fewest that fit the remainder; never below 1. */
	CADENCE_API int32 GroupFramesFor(double RemainingBudgetSeconds, double LastStepSeconds, uint64 FramesLeft);

	/** The last frame of First..Last a group may fold without its summed dt (FrameDtOf per frame) passing MaxStepSeconds; First itself always. */
	CADENCE_API uint64 LastFrameUnderTimeCap(uint64 First, uint64 Last, TFunctionRef<double(uint64)> FrameDtOf, double MaxStepSeconds);

	/** A lower bound on the steps a resim can take: the accurate head's frames one by one, then the remaining recorded seconds in groups of MaxStepSeconds, as if a group could split a frame. */
	CADENCE_API int32 FewestSteps(int32 AccurateHeadFrames, uint64 FramesLeft, double RemainingRecordedSeconds, double MaxStepSeconds);

	/** The fewest steps a resim of First..Last can take with groups of whole frames: the accurate head's frames one by one, then the frames packed in order under MaxStepSeconds (a frame longer than the cap is a group of its own); no cap folds the rest into one. */
	CADENCE_API int32 FewestStepsPacked(int32 AccurateHeadFrames, uint64 First, uint64 Last, TFunctionRef<double(uint64)> FrameDtOf, double MaxStepSeconds);
}
