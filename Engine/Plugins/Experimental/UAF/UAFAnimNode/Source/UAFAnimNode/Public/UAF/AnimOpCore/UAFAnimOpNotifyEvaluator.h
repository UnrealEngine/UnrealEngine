// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Notify/UAFNotifyDispatchEntry.h"
#include "UAF/AnimOpCore/UAFAnimOpEvaluator.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/*
	 * FUAFAnimOpNotifyEvaluator
	 *
	 * The AnimOp notify evaluator provides the necessary machinery for notify evaluation.
	 */
	class FUAFAnimOpNotifyEvaluator : public FUAFAnimOpEvaluator
	{
	public:
		UE_API explicit FUAFAnimOpNotifyEvaluator(UObject* HostObject);
		UE_API ~FUAFAnimOpNotifyEvaluator();

		// Returns the list of notifies currently being evaluated
		[[nodiscard]] TArray<FUAFNotifyDispatchEntry>& GetNotifies();
		[[nodiscard]] const TArray<FUAFNotifyDispatchEntry>& GetNotifies() const;

	private:
		// The list of notifies being produced
		TArray<FUAFNotifyDispatchEntry> Notifies;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline TArray<FUAFNotifyDispatchEntry>& FUAFAnimOpNotifyEvaluator::GetNotifies()
	{
		return Notifies;
	}

	inline const TArray<FUAFNotifyDispatchEntry>& FUAFAnimOpNotifyEvaluator::GetNotifies() const
	{
		return Notifies;
	}
}

#undef UE_API
