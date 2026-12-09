// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "UAFBlendMaskEditorLibrary.generated.h"

#define UE_API UAFEDITOR_API

class UAbstractSkeletonSetCollection;
class USkeleton;
class UUAFAbstractBlendMask;
class UUAFSkeletonBlendMask;
struct FUAFSetGuid;

/**
 * Editor scripting (Python / Editor Utility Blueprint) support for UAF blend masks.
 *
 * A skeleton blend mask holds a weight per bone, and a bone without its own weight inherits the weight of its closest weighted ancestor.
 * The Blend Mask editor shows a bone with its own weight as overridden.
 * The root bone always has its own weight, and a new mask sets the root weight to 1.
 * To layer one limb, set the root weight to 0 and the weight of the limb's top bone to 1.
 *
 * An abstract blend mask holds a weight per set of its set collection, and a set without its own weight inherits the weight of its closest weighted ancestor set.
 * Root sets always have their own weight, and a new mask sets every root weight to 0.
 * Values that no set contains always blend at full weight.
 *
 * Every successful edit is one undoable transaction, and updates the mask's runtime weights without a save.
 * A Blend Layer that is already running keeps the weights it read until it restarts.
 * A failed call logs a warning and changes nothing.
 */
UCLASS(MinimalAPI)
class UUAFBlendMaskEditorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Creates a skeleton blend mask asset.
	 * The new mask matches a Blend Mask created in the editor with UAFSkeletonBlendMask and the same skeleton picked.
	 * @param PackagePath	Folder for the new asset, eg "/Game/Animation".
	 * @param AssetName		Name of the new asset.
	 * @param Skeleton		Skeleton whose bones the mask weights.
	 * Returns the new mask, or null on failure, eg if the asset already exists or its name breaks the project's asset naming rules.
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing")
	static UE_API UUAFSkeletonBlendMask* CreateSkeletonBlendMask(const FString& PackagePath, const FString& AssetName, USkeleton* Skeleton);

	/**
	 * Sets a bone's own weight, in [0, 1].
	 * Descendants without their own weight inherit this weight.
	 * Returns false and changes nothing if the bone isn't in the mask or the weight is outside [0, 1].
	 * Weights are not clamped.
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool SetBoneWeight(UUAFSkeletonBlendMask* BlendMask, FName BoneName, float Weight);

	/**
	 * Clears a bone's own weight, so the bone inherits the weight of its closest weighted ancestor.
	 * Returns false if the bone isn't in the mask or is the root bone.
	 * The root bone always keeps its own weight.
	 * Clearing a bone that already inherits its weight succeeds and changes nothing.
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool ClearBoneWeight(UUAFSkeletonBlendMask* BlendMask, FName BoneName);

	/**
	 * Gets the weight a bone blends with, whether the bone's own weight or an inherited one.
	 * Returns false if the bone isn't in the mask.
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool GetBoneWeight(const UUAFSkeletonBlendMask* BlendMask, FName BoneName, float& OutWeight);

	/** Returns true if the bone has its own weight rather than an inherited one. */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool HasOwnBoneWeight(const UUAFSkeletonBlendMask* BlendMask, FName BoneName);

	/**
	 * Creates an abstract blend mask asset.
	 * The new mask matches a Blend Mask created in the editor with UAFAbstractBlendMask and the same set collection picked.
	 * @param PackagePath	Folder for the new asset, eg "/Game/Animation".
	 * @param AssetName		Name of the new asset.
	 * @param SetCollection	Set collection whose sets the mask weights. Must be an asset, as the mask references it.
	 * Every set starts at weight 0.
	 * Returns the new mask, or null on failure, eg if the asset already exists or its name breaks the project's asset naming rules.
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing")
	static UE_API UUAFAbstractBlendMask* CreateAbstractBlendMask(const FString& PackagePath, const FString& AssetName, UAbstractSkeletonSetCollection* SetCollection);

	/**
	 * Sets a set's own weight, in [0, 1].
	 * Descendant sets without their own weight inherit this weight.
	 * Returns false and changes nothing if the set isn't in the mask or the weight is outside [0, 1].
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool SetSetWeight(UUAFAbstractBlendMask* BlendMask, FName SetName, float Weight);

	/**
	 * Clears a set's own weight, so the set inherits the weight of its closest weighted ancestor.
	 * Returns false if the set isn't in the mask or is a root set.
	 * Root sets always keep their own weight.
	 * Clearing a set that already inherits its weight succeeds and changes nothing.
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool ClearSetWeight(UUAFAbstractBlendMask* BlendMask, FName SetName);

	/**
	 * Gets the weight a set blends with, whether the set's own weight or an inherited one.
	 * Returns false if the set isn't in the mask.
	 */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool GetSetWeight(const UUAFAbstractBlendMask* BlendMask, FName SetName, float& OutWeight);

	/** Returns true if the set has its own weight rather than an inherited one. */
	UFUNCTION(BlueprintCallable, Category = "UAF|Blend Mask|Editing", meta = (ScriptMethod))
	static UE_API bool HasOwnSetWeight(const UUAFAbstractBlendMask* BlendMask, FName SetName);

private:
	// Returns the table index of the bone's entry in the mask.
	// Logs a warning and returns INDEX_NONE if the mask, its table, its skeleton or the bone is missing.
	static int32 FindBoneIndex(const UUAFSkeletonBlendMask* BlendMask, FName BoneName, const TCHAR* Function);

	// Returns the GUID of the named set in the mask's set collection.
	// Logs a warning and returns an invalid GUID if the mask, its set collection or the set is missing.
	static FUAFSetGuid FindSetGuid(const UUAFAbstractBlendMask* BlendMask, FName SetName, const TCHAR* Function);
};

#undef UE_API
