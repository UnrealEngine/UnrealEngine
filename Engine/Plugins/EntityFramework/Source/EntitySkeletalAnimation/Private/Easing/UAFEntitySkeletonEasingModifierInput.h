// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UAF/ValueRuntime/ValueBundle.h"
#include "Variables/AnimNextVariableReference.h"
#include "UAFEntitySkeletonEasingModifierInput.generated.h"

// UAF 'public interface' struct used to communicate with the instanced graph
USTRUCT(meta=(Hidden))
struct FUAFEntitySkeletonEasingModifierInput
{
	GENERATED_BODY()

	// The target input pose to use
	UPROPERTY(VisibleAnywhere, Category=Debug)
	FUAFValueBundle TargetInputPose;

	// Variable reference for the source of the blend
	UPROPERTY(VisibleAnywhere, Category=Debug)
	FAnimNextVariableReference Source;

	// Variable reference for target of the blend
	UPROPERTY(VisibleAnywhere, Category=Debug)
	FAnimNextVariableReference Target;

	// The weight to use for the TargetInputPose
	UPROPERTY(VisibleAnywhere, Category=Debug)
	float TargetInputWeight = 0.0f;
};