// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Engine/SkinnedAsset.h"
#include "UObject/ObjectMacros.h"

#include "SkinnedAssetBuildFunctions.generated.h"

#if WITH_EDITOR

class FArchive;
class FSkeletalMeshRenderData;
class FSkinnedAssetCompilationContext;
class ITargetPlatform;

/**
 * What a skinned asset needs from the code that builds it: its derived data key, its render data for the running platform and for cook
 * platforms, and its imported model. The asset's class calls these functions, and the code that builds the type overrides them in a partial
 * of the class that derives from this one, which is constructed in place of this one. So the class doesn't name the build code.
 *
 * The functions here are for types that aren't built this way. An asset that calls one of them that has to do something, without a partial
 * that overrides it, is an error: they report it instead of leaving data out.
 */
UPARTIAL(USkinnedAsset)
struct FSkinnedAssetBuildFunctions
{
	GENERATED_BODY()

	virtual ~FSkinnedAssetBuildFunctions();

	/** Returns the derived data key of the asset's render data. DirectConversionOverride is the value of r.SkeletalMesh.DirectConversionOverride to use. */
	virtual FString BuildDerivedDataKey(const ITargetPlatform* TargetPlatform, int32 DirectConversionOverride);

	/** Returns whether the asset has been built since it was created. */
	virtual bool IsInitialBuildDone() const;

	/** Loads the modules that the build uses on other threads. Call it on the game thread, before the asset is built asynchronously. */
	virtual void PrepareForAsyncCompilation();

	/** Caches the asset's render data for the running platform. */
	virtual void CacheDerivedData(FSkinnedAssetCompilationContext& Context);

	/** Caches the asset's render data for the active target platforms other than the running one. */
	virtual void PrepareDerivedDataForActiveTargetPlatforms();

	/** Returns the asset's render data for a platform, and caches it if it isn't there yet. Null if the type isn't built this way. */
	virtual FSkeletalMeshRenderData* GetPlatformRenderData(const ITargetPlatform* TargetPlatform, bool bIsSerializeSaving);

	/** Reports the sections whose settings differ between the imported model and the render data. */
	virtual void CheckRenderDataInSync() const;

	/** Serializes the imported model. The asset calls it at a fixed place in its own data, so the place can't change with the names of partials. */
	virtual void SerializeImportedModel(FArchive& Ar);

	/** Reads and drops the copy of the source model that old assets were saved with. */
	virtual void SkipLegacySourceModel(FArchive& Ar);

	/** Gives the imported model a new id, so that the asset gets a new derived data key. */
	virtual void InvalidateImportedModel();

	/** Makes room for what the reduction of each LOD keeps. The LODs are reduced on several threads, so call it before the build starts. */
	virtual void SetNumReductionCaches(int32 NumLODs);

	/** Removes what the reduction of an LOD kept, when the LOD is removed. */
	virtual void RemoveReductionCache(int32 LODIndex);

	/** Returns whether an asset that doesn't override the project's setting streams its LODs on the platform. */
	virtual bool StreamsLODsByDefault(const ITargetPlatform& TargetPlatform) const;

	/** Returns whether the cook for the platform leaves out the optional LODs of an asset that doesn't override the project's setting. */
	virtual bool DiscardsOptionalLODsByDefault(const ITargetPlatform& TargetPlatform) const;
};

#endif // WITH_EDITOR
