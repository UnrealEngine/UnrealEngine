// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/Object.h"

#include "MovieScenePropertyTypeSafetyTests.generated.h"

/**
 * Test object used to verify that sequencer property tracks only bind to properties whose reflected
 * type matches the track's storage type. Carries one property of each of two unrelated types so a
 * track can be deliberately bound to the "wrong" one.
 */
UCLASS(MinimalAPI)
class UMovieScenePropertyTypeSafetyTestObject : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY()
	int32 IntProperty = 0;

	UPROPERTY()
	FString StringProperty;

	UPROPERTY()
	double DoubleProperty = 0.0;
};
