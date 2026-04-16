// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOpCore/UAFAnimOpNotifyEvaluator.h"

#include "Animation/AnimNotifyQueue.h"

namespace UE::UAF
{
	FUAFAnimOpNotifyEvaluator::FUAFAnimOpNotifyEvaluator(UObject* InHostObject)
		: FUAFAnimOpEvaluator(InHostObject)
	{
	}

	FUAFAnimOpNotifyEvaluator::~FUAFAnimOpNotifyEvaluator() = default;
}
