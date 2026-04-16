// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOpCore/UAFAnimOpEvaluator.h"

namespace UE::UAF
{
	FUAFAnimOpEvaluator::FUAFAnimOpEvaluator(UObject* InHostObject)
		: HostObject(InHostObject)
	{
	}

	FUAFAnimOpEvaluator::~FUAFAnimOpEvaluator() = default;
}
