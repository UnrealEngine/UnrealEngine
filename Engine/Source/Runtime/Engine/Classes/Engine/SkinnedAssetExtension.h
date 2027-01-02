// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetBuildScope.h"
#include "Misc/Optional.h"
#include "ReferenceSkeleton.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectMacros.h"

#include "SkinnedAssetExtension.generated.h"

#define UE_API ENGINE_API

class FArchive;
class ITargetPlatform;
struct FGuid;
struct FPropertyChangedEvent;
struct FSkinWeightProfilesData;

#if WITH_EDITOR

/**
 * The project and platform settings in a skinned asset's derived data key that its own module doesn't know. They only make the key: the
 * build reads the same settings itself, so a value here that differs from them gives the asset the data of another build.
 */
struct FSkinnedAssetBuildSettings
{
	/** The most bones that a section can have. The build doesn't read it. */
	int32 MaxGPUSkinBones = 0;

	/** The most bones that influence a vertex, for LODs that don't set a limit. 0 is no limit. */
	int32 DefaultBoneInfluenceLimit = 0;

	/** Whether a vertex can have any number of bone influences. */
	bool bUnlimitedBoneInfluences = false;

	/** Whether the sections store which of their vertices are duplicates, for recomputing tangents in the skin cache. */
	bool bStoreDuplicatedVertices = false;
};

#endif // WITH_EDITOR

/**
 * What a skinned asset needs from objects that its own module doesn't know, such as its skeleton, body setup, clothing and mesh deformers.
 * The asset calls these functions while it loads, is built, changes and is destroyed. The module that knows the objects overrides them in a
 * partial of the asset type that derives from this one, which is constructed in place of this one. The functions here are for assets without
 * these objects. They are exported for the partials of asset types in other modules, such as the one in EditorTests.
 */
UPARTIAL(USkinnedAsset)
struct FSkinnedAssetExtension
{
	GENERATED_BODY()

	UE_API virtual ~FSkinnedAssetExtension();

#if WITH_EDITOR
	/**
	 * Returns the settings for the asset's derived data key on a platform. The default can't know them and returns nothing, and an asset
	 * without them has no key and isn't built. Called on any thread.
	 */
	UE_API virtual TOptional<FSkinnedAssetBuildSettings> GetBuildSettings(const ITargetPlatform& TargetPlatform) const;
#endif

	/** Adds the objects that must be loaded before the asset is serialized. */
	UE_API virtual void AddPreloadDependencies(TArray<UObject*>& OutDeps);

	/**
	 * Reads or writes the data at the end of the asset's export, after everything that the asset serializes itself. The default can't know
	 * what is there, so it skips to the end of the export when it loads one.
	 */
	UE_API virtual void SerializeEnd(FArchive& Ar);

	/**
	 * Brings the reference skeleton up to date with the skeleton, whose virtual bones it has after the asset's own bones. Called before the
	 * rest of the asset's post load, and after an undo.
	 */
	UE_API virtual void UpdateReferenceSkeleton();

	/** The reference skeleton changed or is about to, or the asset is being destroyed: what was cached for its bones is no longer valid. */
	UE_API virtual void OnReferenceSkeletonChanged();

	/** Whether a mesh deformer of the asset reads the half-edge buffer. */
	UE_API virtual bool NeedsHalfEdgeBuffer() const;

	/** Lets the default skin weight profile of a LOD replace its skin weights. Called when the LOD's profiles are loaded, on any thread. */
	UE_API virtual void ApplyDefaultSkinWeightProfile(int32 LODIndex, FSkinWeightProfilesData& ProfilesData);

#if WITH_EDITORONLY_DATA
	/**
	 * Reads what old versions saved for these objects before the data that SerializeEnd reads, and converts their old properties. An asset
	 * reads nothing of its own after this, so the default leaves the data to SerializeEnd, which skips it.
	 */
	UE_API virtual void SerializeLegacyEditorData(FArchive& Ar);

	/** The bones that the skeleton adds after the asset's own. */
	UE_API virtual TArray<FDerivedBoneInfo, TInlineAllocator<8>> GetDerivedBones() const;
#endif

#if WITH_EDITOR
	/** Called on the game thread before the asset is built. The scope is destroyed there when the build is finished. Null if it needs none. */
	UE_API virtual TUniquePtr<ISkinnedAssetBuildScope> BeginBuild();

	/** Adds the other skinned assets that the build reads, which have to be compiled first. Can add null, and an asset twice. */
	UE_API virtual void GetBuildDependencies(TArray<USkinnedAsset*>& OutDependencies) const;

	/** Adds what the build reads from the clothing to the suffix of the derived data key. */
	UE_API virtual void AppendDerivedDataKey(FString& KeySuffix) const;

	UE_API virtual bool HasClothingAssets() const;

	/** The index of the clothing asset with the GUID, which sections refer to it by, or INDEX_NONE. */
	UE_API virtual int32 GetClothingAssetIndex(const FGuid& AssetGuid) const;

	/** Post loads the clothing, which the rest of the asset's post load uses. */
	UE_API virtual void PostLoadClothing();

	/** Unbinds the clothing that no section of the render data uses. Called at the end of the asset's post load. */
	UE_API virtual void UnbindUnusedClothing();

	/** The ray tracing or clothing LOD bias changed. Called before the build that follows. */
	UE_API virtual void UpdateClothingLODBias();

	/**
	 * Updates the components and the physics data after an edit, and after the build that it causes.
	 * @return Whether the components that use the asset have to be registered again.
	 */
	UE_API virtual bool OnPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent);

	/** Registers the components that use the asset again. */
	UE_API virtual void ReregisterComponents();
#endif
};

#undef UE_API
