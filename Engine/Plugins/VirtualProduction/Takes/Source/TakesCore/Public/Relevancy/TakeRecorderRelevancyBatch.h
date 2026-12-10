// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Misc/CoreMiscDefines.h"

class UObject;
class UWorld;
struct FTakeRecorderRelevancyEvaluatorState;

/** The candidate set handed to a relevancy filter for one evaluation. Valid only for the duration of that evaluation. */
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyBatch
{
	/** World the candidates live in. Never null during evaluation. */
	UWorld* World = nullptr;

	/**
	 * Candidate objects, each non-null and valid when the evaluation started. One may no longer be valid if an earlier evaluator
	 * destroyed it. The index of an object is its candidate slot.
	 */
	TConstArrayView<UObject*> Objects;

	/** Relevancy result of the evaluator's rule set from the previous update, one bit per slot. Never null during evaluation. */
	const TBitArray<>* PreviouslyRelevant = nullptr;

	/** State the evaluator created for this rule set. Null if the evaluator creates none. */
	FTakeRecorderRelevancyEvaluatorState* State = nullptr;
};
