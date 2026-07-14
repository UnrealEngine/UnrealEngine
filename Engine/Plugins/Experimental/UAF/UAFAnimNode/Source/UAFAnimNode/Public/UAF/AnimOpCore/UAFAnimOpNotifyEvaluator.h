// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Notify/UAFNotifyDispatchEntry.h"
#include "UAF/AnimOpCore/UAFAnimOpEvaluator.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/** Output of AnimOp notify evaluation. Stored as payload struct so we can avoid frequent method signature changes. */
	struct FUAFNotifyEvaluationResult
	{
		// Notifies sampled over the current frame's advanced interval.
		TArray<FUAFNotifyDispatchEntry> Notifies;

		// Speculative one-frame-ahead notifies (same delta / phase velocity) for prediction-enabled consumers.
		TArray<FUAFNotifyDispatchEntry> PredictedNotifies;
	};

	/**
	 * FUAFAnimOpNotifyEvaluator
	 *
	 * The AnimOp notify evaluator provides the necessary machinery for notify evaluation.
	 */
	class FUAFAnimOpNotifyEvaluator : public FUAFAnimOpEvaluator
	{
	public:
		UE_API FUAFAnimOpNotifyEvaluator(UObject* HostObject, FUAFNotifyEvaluationResult& InResult);
		UE_API ~FUAFAnimOpNotifyEvaluator();

		// Returns the list of notifies currently being evaluated
		[[nodiscard]] TArray<FUAFNotifyDispatchEntry>& GetNotifies();
		[[nodiscard]] const TArray<FUAFNotifyDispatchEntry>& GetNotifies() const;

		// Returns the speculative one-frame-ahead notifies (same delta / phase velocity) for prediction.
		[[nodiscard]] TArray<FUAFNotifyDispatchEntry>& GetPredictedNotifies();
		[[nodiscard]] const TArray<FUAFNotifyDispatchEntry>& GetPredictedNotifies() const;

	private:
		// Destination for produced notifies, owned by the caller of EvaluateNotifies.
		FUAFNotifyEvaluationResult& Result;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline TArray<FUAFNotifyDispatchEntry>& FUAFAnimOpNotifyEvaluator::GetNotifies()
	{
		return Result.Notifies;
	}

	inline const TArray<FUAFNotifyDispatchEntry>& FUAFAnimOpNotifyEvaluator::GetNotifies() const
	{
		return Result.Notifies;
	}

	inline TArray<FUAFNotifyDispatchEntry>& FUAFAnimOpNotifyEvaluator::GetPredictedNotifies()
	{
		return Result.PredictedNotifies;
	}

	inline const TArray<FUAFNotifyDispatchEntry>& FUAFAnimOpNotifyEvaluator::GetPredictedNotifies() const
	{
		return Result.PredictedNotifies;
	}
}

#undef UE_API
