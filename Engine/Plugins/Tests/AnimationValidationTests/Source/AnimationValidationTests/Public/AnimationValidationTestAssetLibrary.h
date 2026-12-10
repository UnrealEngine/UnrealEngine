// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimTypes.h"
#include "Animation/BlendProfile.h"
#include "Containers/Array.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "AnimationValidationTestAssetLibrary.generated.h"

class UAnimSequence;
class UAnimSequenceBase;
class UMirrorDataTable;
class USkeleton;

/**
 * Scripting helpers for animation assets a script cannot reach today, each a recorded scripting gap of the type it names (ScriptingGapsRegister).
 * A helper goes the day the engine closes its gap: a scriptable skeleton modifier, a mirror table factory whose skeleton and row struct are editor properties, a blend profile with a scriptable SetSkeleton and a visible BlendMask mode, a data controller that accepts zero frames.
 */
UCLASS()
class UAnimationValidationTestAssetLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	* Creates a skeleton with one root bone in its hierarchy.
	*
	* @param	Name			Name of the skeleton and its package
	*
	* @return	The new created skeleton
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static USkeleton* MakeTestSkeleton(FName Name);

	/**
	* Creates a new Animation Sequence sampled at 30Hz.
	*
	* @param	Skeleton		Target Skeleton for the sequence
	* @param	Name			Name of the sequence and its package
	* @param	NumFrames		Desired number of frames for the sequence
	* @param	AdditiveType	Additive type, against the reference pose when additive
	*
	* @return	The new sequence, or null if it failed to create
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static UAnimSequence* MakeTestSequence(USkeleton* Skeleton, FName Name, int32 NumFrames = 30, EAdditiveAnimationType AdditiveType = AAT_None);

	/**
	* Writes AnimSequenceBase::SequenceLength directly (by-passing the DataModel notifies), for testing purposes only.
	*
	* @param	Sequence		Sequence to change
	* @param	Length			Desired Play length in seconds
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests", meta = (ScriptMethod))
	static void SetCachedSequenceLength(UAnimSequence* Sequence, float Length);

	/**
	* Replaces the sync markers on the Animation Sequence, placed at 0.2 s intervals starting from 0.1 s.
	*
	* @param	Sequence		Sequence to change
	* @param	MarkerNames		Names of the new markers, in time order
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests", meta = (ScriptMethod))
	static void SetSyncMarkers(UAnimSequence* Sequence, const TArray<FName>& MarkerNames);

	/**
	* Replaces the sync markers on the Animation Sequence, at the times given.
	*
	* @param	Sequence		Sequence to change
	* @param	MarkerNames		Names of the new markers
	* @param	Times			Time in seconds of each marker, pairwise with MarkerNames; a count mismatch logs an error and writes nothing
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests", meta = (ScriptMethod))
	static void SetSyncMarkersAtTimes(UAnimSequence* Sequence, const TArray<FName>& MarkerNames, const TArray<float>& Times);

	/**
	* Creates a blend profile on the provided skeleton.
	*
	* @param	Skeleton		Skeleton of the profile, and its outer
	* @param	Mode			Mode of the profile
	*
	* @return	The new blend profile, or null without a skeleton
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static UBlendProfile* MakeBlendProfile(USkeleton* Skeleton, EBlendProfileMode Mode);

	/**
	* Creates a blend mask on the provided skeleton.
	*
	* @param	Skeleton		Skeleton of the mask, and its outer
	*
	* @return	The new blend mask, or null without a skeleton
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static UBlendProfile* MakeBlendMask(USkeleton* Skeleton);

	/**
	* Creates a mirror table for the provided skeleton.
	*
	* @param	Skeleton		Skeleton to mirror
	*
	* @return	The new mirror table, or null without a skeleton
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static UMirrorDataTable* MakeMirrorTable(USkeleton* Skeleton);
};
