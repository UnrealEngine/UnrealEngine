// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "SLoPS/SLoPSFleetEvaluator.h"
#include "Templates/Tuple.h"


namespace UE::SLoPS
{
	enum class ERmaxGrowth : uint8
	{
		None,
		Grew,
		AtCeiling
	};
}

/**
 * SLoPS algorithm core: the rate search. It chooses the rate of the next fleet and decides when to stop.
 * No I/O and no clock. The session calls Stop(Timeout) when its own timer expires.
 */

class FSLoPSRateController
{
public:
	// ServerMaxBytesPerSecond is the cap from the session grant. 0 means no server cap (unit tests).
	explicit FSLoPSRateController(const FSLoPSLimits& Limits, uint64 ServerMaxBytesPerSecond = 0);

	uint64 GetNextRate() const { return NextRate; }

	// Call when Evaluator.GetVerdict() is set
	void ApplyVerdict(const FSLoPSFleetEvaluator& Evaluator);

	// The session has the clock, so it reports Timeout and other external stops
	void Stop(ESLoPSTerminationReason Reason);

	bool IsFinished() const { return TerminationReason != ESLoPSTerminationReason::None; }
	bool IsConverged() const;
	ESLoPSTerminationReason GetTerminationReason() const { return TerminationReason; }
	TPair<uint64, uint64> GetRange() const { return { Rmin, Rmax }; }
	TOptional<TPair<uint64, uint64>> GetGreyRegion() const;
	int32 GetFleetsRun() const { return FleetsRun; }
	uint64 GetBytesConsumed() const { return BytesConsumed; }
	uint64 GetResolution() const;
	uint64 GetGreyResolution() const;
	uint64 GetBytesBudget() const;

private:
	void ClampGreyToRange();
	void UpdateTermination(bool bHitCeiling);
	void ChooseNextRate(uint64 RateBytesPerSecond, ESLoPSFleetVerdict Verdict, bool bGrewRmax);
	static uint64 Mid(uint64 Low, uint64 High) { return Low + (High - Low) / 2; }
	UE::SLoPS::ERmaxGrowth TryGrowRmax(uint64 ProbeRate);

	friend struct FSLoPSRateControllerTestAccess;
	void ApplyVerdict(uint64 RateBytesPerSecond, ESLoPSFleetVerdict Verdict, uint64 FleetBytes);

	uint64 Resolution = 1;
	uint64 GreyResolution = 1;
	uint64 Ceiling = 1;
	int32 MaxFleets = 1;
	uint64 MaxBytesBudget = 0;

	uint64 StandardCeiling = 1;
	float HighRateResolutionFraction = 0.f;
	float HighRateGreyResolutionFraction = 0.f;
	float HighRateBudgetSeconds = 0.f;

	uint64 Rmin = 0;
	uint64 Rmax = 0;
	uint64 Gmin = 0;
	uint64 Gmax = 0;
	uint64 NextRate = 0;
	uint64 PeakRmax = 0;					// Highest Rmax so far. The budget follows it and never shrinks.
	bool bGreyFound = false;
	bool bRmaxMeasured = false;				// False while Rmax is still the initial guess
	bool bRepeatedInconclusive = false;
	int32 FleetsRun = 0;
	uint64 BytesConsumed = 0;
	ESLoPSTerminationReason TerminationReason = ESLoPSTerminationReason::None;
};
