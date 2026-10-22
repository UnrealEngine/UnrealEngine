// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

/**
 * Data an evaluator keeps for one rule set of one monitor during a take. An evaluator derives from this to hold its own
 * data, so the evaluator object itself stays free of per-take data and can serve several monitors.
 */
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyEvaluatorState
{
	virtual ~FTakeRecorderRelevancyEvaluatorState() = default;

protected:
	FTakeRecorderRelevancyEvaluatorState() = default;
};
