// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Engine/SkinnedAsset.h"
#include "UObject/ObjectMacros.h"

#include "SkinnedAssetExtension.generated.h"

class FArchive;
struct FSkinWeightProfilesData;

/**
 * What a skinned asset needs from objects that its own module doesn't know, such as its skeleton, body setup and mesh deformers. The asset
 * calls these functions while it loads, changes and is destroyed. The module that knows the objects overrides them in a partial of the asset
 * type that derives from this one, which is constructed in place of this one. The functions here are for assets without these objects.
 */
UPARTIAL(USkinnedAsset)
struct FSkinnedAssetExtension
{
	GENERATED_BODY()

	virtual ~FSkinnedAssetExtension();

	/** Adds the objects that must be loaded before the asset is serialized. */
	virtual void AddPreloadDependencies(TArray<UObject*>& OutDeps);

	/**
	 * Reads or writes the data at the end of the asset's export, after everything that the asset serializes itself. The default can't know
	 * what is there, so it skips to the end of the export when it loads one.
	 */
	virtual void SerializeEnd(FArchive& Ar);

	/**
	 * Brings the reference skeleton up to date with the skeleton, whose virtual bones it has after the asset's own bones. Called before the
	 * rest of the asset's post load, and after an undo.
	 */
	virtual void UpdateReferenceSkeleton();

	/** The reference skeleton changed or is about to, or the asset is being destroyed: what was cached for its bones is no longer valid. */
	virtual void OnReferenceSkeletonChanged();

	/** Whether a mesh deformer of the asset reads the half-edge buffer. */
	virtual bool NeedsHalfEdgeBuffer() const;

	/** Lets the default skin weight profile of a LOD replace its skin weights. Called when the LOD's profiles are loaded, on any thread. */
	virtual void ApplyDefaultSkinWeightProfile(int32 LODIndex, FSkinWeightProfilesData& ProfilesData);
};
