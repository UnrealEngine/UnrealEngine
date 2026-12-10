// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/ObjectMacros.h"

#include "AnimationAssetTestLibrary.generated.h"

class UAnimationAsset;
class USkeleton;

/** Scripting helpers for the animation asset tests, each a recorded scripting gap of the type; every helper goes through FAnimationAssetHandle */
UCLASS()
class UAnimationAssetTestLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	* Updates or sets the target skeleton for the provided UAnimationAsset.
	*
	* @param	Asset			Asset to change
	* @param	Skeleton		New skeleton, or null
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests", meta = (ScriptMethod))
	static void SetTargetSkeleton(UAnimationAsset* Asset, USkeleton* Skeleton);

	/**
	* Updates or sets the parent asset for the provided UAnimationAsset.
	*
	* @param	Asset			Asset to change
	* @param	Parent			New parent, or null
	* @param	bSetDirectly	Whether to use UAnimationAsset::SetParentAsset or write property directly
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests", meta = (ScriptMethod))
	static void SetParentAsset(UAnimationAsset* Asset, UAnimationAsset* Parent, bool bSetDirectly = false);
};
