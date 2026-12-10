// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Math/Vector.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "BlendSpaceTestLibrary.generated.h"

class UBlendSpace;
class USkeleton;

/** Resulting evaluated state of a single BlendspaceSample */
USTRUCT(BlueprintType)
struct FBlendSpaceTickSample
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation Tests")
	int32 SampleIndex = INDEX_NONE;

	// The sample's own time in seconds, as the tick advanced it (by marker phase when the blend space syncs by markers, by normalized time otherwise)
	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation Tests")
	float Time = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation Tests")
	float Weight = 0.0f;
};

/** Result of a single blendspace tick, all per-sample data and the blend's normalized time */
USTRUCT(BlueprintType)
struct FBlendSpaceTickResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation Tests")
	float NormalizedTime = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation Tests")
	TArray<FBlendSpaceTickSample> Samples;
};

/** Scripting helpers for the blend space tests, each a recorded scripting gap of the type */
UCLASS()
class UBlendSpaceTestLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	* Creates a blend space of the requested class with its target skeleton set.
	*
	* @param	BlendSpaceClass	Concrete blend space class
	* @param	Skeleton		Skeleton of the blend space
	* @param	Name			Name of the blend space and its package
	*
	* @return	The new blend space
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static UBlendSpace* MakeTestBlendSpace(TSubclassOf<UBlendSpace> BlendSpaceClass, USkeleton* Skeleton, FName Name);

	/**
	* Ticks the provided Blendspace and returns its result, only Blendspace data - no pose is evaluated.
	*
	* @param	BlendSpace		Blend space to play
	* @param	BlendInput		Blend input held for every tick
	* @param	DeltaTime		Seconds per tick
	* @param	Steps			Number of ticks
	* @param	bLooping		Whether the samples loop
	*
	* @return	instance of FBlendSpaceTickResult containing all the result tick data
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static FBlendSpaceTickResult TickBlendSpace(UBlendSpace* BlendSpace, FVector BlendInput, float DeltaTime, int32 Steps, bool bLooping);
};
