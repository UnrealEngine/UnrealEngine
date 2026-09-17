// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::GraphDsl
{
	// Shortest decimal that restores the same float32 bits without exposing promoted double noise.
	GRAPHDSL_API FString CanonicalFloatText(float Value);

	// Double value represented by CanonicalFloatText(Value).
	GRAPHDSL_API double CanonicalFloat(float Value);

	// Shortest round-trippable double spelling, retaining a decimal point or exponent for finite values.
	GRAPHDSL_API FString CanonicalDoubleText(double Value);
}
