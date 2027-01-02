// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/SkeletalMesh.h"
#include "Misc/Optional.h"
#include "SkinnedAssetBuildFunctions.h"
#include "Templates/SharedPointer.h"

#include "SkeletalMeshBuildData.generated.h"

#define UE_API ENGINE_API

#if WITH_EDITOR

class FEvent;
class FSkeletalMeshModel;
class FSkeletalMeshRenderData;
class FSkinnedAssetCompilationContext;
class ITargetPlatform;
struct FAppendToClassSchemaContext;
struct FMeshDescription;
struct FMorphTargetLODModel;
struct FSkeletalMeshLODGroupSettings;
struct FSkeletalMeshLODInfo;
struct FSkinnedAssetBuildSettings;

namespace UE::Cook { class FCookEventContext; }
namespace UE::Cook { enum class ECookEvent : uint32; }

/* Scoped SkeletalMeshRenderData
 * All to get access to SkeletalMeshRenderData for a given platform an ensuring the data are thread-safe during the entire scope
 */
struct FScopedSkeletalMeshRenderData
{
public:
	UE_DEPRECATED(5.4, "This class is deprecated, there is no replacement because this is not a safe async design.")
	UE_API FScopedSkeletalMeshRenderData(USkeletalMesh* Mesh);

	UE_API ~FScopedSkeletalMeshRenderData();

	UE_DEPRECATED(5.4, "This class is deprecated, there is no replacement because this is not a safe async design.")
	UE_API const FSkeletalMeshRenderData* GetData() const;

private:
	FEvent* Lock = nullptr;
	USkeletalMesh* Mesh = nullptr;
	FSkeletalMeshRenderData* Data = nullptr;

	friend struct FSkeletalMeshBuildData;
};

/**
 * What a skeletal mesh is built from and how it's built: its imported model, the functions that edit the model and the source mesh
 * descriptions, its derived data key, and the render data it caches for the running platform and for cook platforms.
 * Code calls them as Mesh->GetPartial<FSkeletalMeshBuildData>().X().
 */
UPARTIAL(USkeletalMesh)
struct FSkeletalMeshBuildData
{
	GENERATED_BODY()

	FSkeletalMeshBuildData();

	// The functions the runtime calls on partials

	void PostInitProperties();
	static void AppendToClassSchema(FAppendToClassSchemaContext& Context);
	void OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext);
	bool IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform);
	void ClearAllCachedCookedPlatformData();

	// Imported model

	/** Returns the imported model. Waits for an asynchronous build of the mesh that still uses it. */
	FSkeletalMeshModel* GetImportedModel() const;

	/** Returns the number of vertices as they appear in the source asset, for example 8 for a cube. */
	UE_API int32 GetNumImportedVertices() const;

	/** Serializes the imported model. */
	void SerializeImportedModel(FArchive& Ar);

	/** Reads and drops the copy of the source model that old meshes were saved with. */
	void SkipLegacySourceModel(FArchive& Ar);

	/** Gives the imported model a new id, so that the mesh gets a new derived data key. */
	void InvalidateImportedModel();

	/** Reports the sections whose settings differ between the imported model and the render data. */
	void CheckRenderDataInSync() const;

	// Derived data key

	/** Returns the project and platform settings that the mesh is built with. Logs an error and returns nothing if its class doesn't supply them. */
	TOptional<FSkinnedAssetBuildSettings> FindBuildSettings(const ITargetPlatform& TargetPlatform) const;

	/**
	 * Returns the derived data key of the mesh, or an empty string if FindBuildSettings finds none.
	 * DirectConversionOverride is the value of r.SkeletalMesh.DirectConversionOverride to use. An asynchronous build passes the one it started
	 * with, so that the key and the data match if the console variable changes during the build.
	 */
	FString BuildDerivedDataKey(const ITargetPlatform* TargetPlatform, int32 DirectConversionOverride);

	/**
	 * Returns the part of the derived data key that the settings of an LOD give.
	 * @param bIncludeDirectConversionSettings Whether the settings that only apply when the render mesh is built directly from the
	 *   mesh description are part of the key. Leaving them out keeps the keys of other meshes unchanged.
	 * @param TargetPlatform Optional target platform for per-platform vertex attribute filtering when bIncludeDirectConversionSettings is true.
	 */
	UE_API static FGuid ComputeLODInfoKey(
		FSkeletalMeshLODInfo& LODInfo,
		const FSkeletalMeshLODGroupSettings* SkeletalMeshLODGroupSettings,
		bool bIncludeDirectConversionSettings = false,
		const ITargetPlatform* TargetPlatform = nullptr);

	/** Returns whether the Nanite build may replace LOD 0 by a fallback with fewer triangles. */
	UE_API bool IsNaniteFallbackPotentiallyReduced() const;

	// Build

	/** Returns whether the mesh has been built since it was created. */
	bool IsInitialBuildDone() const;

	/** Returns whether the reduction settings of an LOD make the build reduce it. */
	UE_API bool IsReductionActive(int32 LODIndex) const;

	/** Loads the modules that the build uses on other threads. Call it on the game thread. */
	void PrepareForAsyncCompilation();

	/** Makes room for what the reduction of each LOD keeps. The LODs are reduced on several threads, so call it before the build starts. */
	void SetNumReductionCaches(int32 NumLODs);

	/** Removes what the reduction of an LOD kept, when the LOD is removed. */
	void RemoveReductionCache(int32 LODIndex);

	// Render data

	/** Caches the render data of the running platform. */
	void CacheDerivedData(FSkinnedAssetCompilationContext& Context);

	/** Caches the render data of the active target platforms other than the running one. */
	void PrepareDerivedDataForActiveTargetPlatforms();

	/** Returns the render data of a platform, and caches it if it isn't there yet. */
	FSkeletalMeshRenderData& GetPlatformRenderData(const ITargetPlatform* TargetPlatform, bool bIsSerializeSaving);

	/** Get a skeletal mesh render data for requested platform. */
	UE_API static void GetPlatformSkeletalMeshRenderData(const ITargetPlatform* TargetPlatform, FScopedSkeletalMeshRenderData& Out);

	// Morph targets

	/**
	 * Removes the morph targets with the specified names from all LODs, in one transaction.
	 * @param bInRebuildRenderMesh True to build the render mesh again. Otherwise only its morph targets are updated.
	 * @return true if the mesh had at least one of them.
	 */
	UE_API bool RemoveMorphTargets(TConstArrayView<FName> InMorphTargetNames, bool bInRebuildRenderMesh = false);

	/**
	 * Removes a morph target from all LODs.
	 * @param bInRebuildRenderMesh True to build the render mesh again. Otherwise only its morph targets are updated.
	 * @return true if the mesh had the morph target.
	 */
	UFUNCTION(BlueprintCallable, Category = Mesh, meta = (DevelopmentOnly))
	bool RemoveMorphTarget(const FName InMorphTargetName, bool bInRebuildRenderMesh = false);

	/** Renames a morph target in all LODs. Returns false if it doesn't exist, or if the new name is invalid or in use. */
	UFUNCTION(BlueprintCallable, Category = Mesh, meta = (DevelopmentOnly))
	UE_API bool RenameMorphTarget(FName InOldName, FName InNewName);

	/**
	 * Adds the morph targets of the imported model's LODs to the mesh's list of names. Names that are already in the list keep their order.
	 * @param bInKeepExistingNames False to also remove the names that neither an LOD nor a source model has.
	 */
	UE_API void RebuildMorphTargetNamesFromLODModels(bool bInKeepExistingNames = false);

	/**
	 * Replaces the morph targets of one LOD of the imported model, and updates the mesh's list of names. The render data isn't updated.
	 * Mesh descriptions don't change, so callers that want the edit to survive a full rebuild must also commit it to the mesh description.
	 */
	UE_API void SetMorphTargetsForLOD(int32 LODIndex, TMap<FName, FMorphTargetLODModel>&& InMorphTargets);

	// Skin weight profiles

	/**
	 * Removes the skin weight profiles with the specified names from the mesh descriptions of all LODs, in one transaction.
	 * @param bInRebuildRenderMesh True to build the render mesh again, which is needed for the change to be visible.
	 * @return true if a mesh description had at least one of them.
	 */
	UE_API bool RemoveSkinWeightProfiles(TConstArrayView<FName> InProfileNames, bool bInRebuildRenderMesh = false);

	/**
	 * Removes a skin weight profile from the mesh descriptions of all LODs.
	 * @param bInRebuildRenderMesh True to build the render mesh again, which is needed for the change to be visible.
	 * @return true if a mesh description had the profile.
	 */
	UFUNCTION(BlueprintCallable, Category = Mesh, meta = (DevelopmentOnly))
	bool RemoveSkinWeightProfile(const FName InProfileName, bool bInRebuildRenderMesh = false);

	/**
	 * Renames a skin weight profile in the mesh's list of profiles, and in the imported model and mesh description of each LOD.
	 * Components that use the old name aren't updated. Callers that care must handle them. Call it on the game thread only.
	 *
	 * @param InOldName             An existing user-defined profile name.
	 * @param InNewName             New name. Must not already be in use.
	 * @param bInRebuildRenderMesh  True to build the render mesh again, which is needed for the change to be visible.
	 * @return false on invalid names, missing InOldName, or already in use InNewName.
	 */
	UE_API bool RenameSkinWeightProfile(FName InOldName, FName InNewName, bool bInRebuildRenderMesh = false);

	// Sections and LODs

	/** Disables a section of an LOD and builds the mesh again. Does nothing if clothing is bound to the section. */
	UE_API void RemoveMeshSection(int32 InLodIndex, int32 InSectionIndex);

	/** Replaces material indices that aren't valid, in the sections and the LODMaterialMap of all LODs. */
	UE_API void ValidateAllLodMaterialIndexes();

	/** Raises GenerateUpToLodIndex of sections that have it set to an LOD before their own. */
	UE_API void UpdateGenerateUpToData();

	/** Adds bones to those that the reduction of an LOD removes. */
	UE_API void AddBoneToReductionSetting(int32 LODIndex, const TArray<FName>& BoneNames);
	UE_API void AddBoneToReductionSetting(int32 LODIndex, FName BoneName);

	/**
	 * Clothing used to need a copy of its section with the original one hidden. This removes the copies of meshes that were saved that
	 * way and binds the clothing to the original sections. Call it in the post load only: it reads the version the mesh was saved with.
	 */
	void RemoveLegacyClothingSections();

	/**
	 * Returns the vertex colors of an LOD of the imported model by position.
	 * For matching to reimported meshes that may have changed or copying vertex paint data from mesh to mesh.
	 */
	UE_API TMap<FVector3f, FColor> GetVertexColorData(uint32 PaintingMeshLODIndex = 0) const;

	/** Makes a mesh description from an LOD of the imported model, for LODs that don't have one of their own. The model must have the LOD. */
	UE_API void GetMeshDescriptionFromLODModel(int32 LODIndex, FMeshDescription& OutMeshDescription) const;

private:
	void CachePlatform(const ITargetPlatform* TargetPlatform, FSkeletalMeshRenderData& PlatformRenderData, bool bIsSerializeSaving);

	/** Warns about LODs with more bone influences than mobile platforms support. */
	void ValidateBoneWeights(const ITargetPlatform* TargetPlatform) const;

	TSharedPtr<FSkeletalMeshModel> ImportedModel;
};

/** Makes the functions of FSkeletalMeshBuildData the ones that the asset's classes call to build a skeletal mesh. */
UPARTIAL(USkeletalMesh)
struct FSkeletalMeshBuildFunctions : public FSkinnedAssetBuildFunctions
{
	GENERATED_BODY()

	virtual FString BuildDerivedDataKey(const ITargetPlatform* TargetPlatform, int32 DirectConversionOverride) override;
	virtual bool IsInitialBuildDone() const override;
	virtual void PrepareForAsyncCompilation() override;
	virtual void CacheDerivedData(FSkinnedAssetCompilationContext& Context) override;
	virtual void PrepareDerivedDataForActiveTargetPlatforms() override;
	virtual FSkeletalMeshRenderData* GetPlatformRenderData(const ITargetPlatform* TargetPlatform, bool bIsSerializeSaving) override;
	virtual void CheckRenderDataInSync() const override;
	virtual void SerializeImportedModel(FArchive& Ar) override;
	virtual void SkipLegacySourceModel(FArchive& Ar) override;
	virtual void InvalidateImportedModel() override;
	virtual void SetNumReductionCaches(int32 NumLODs) override;
	virtual void RemoveReductionCache(int32 LODIndex) override;
	virtual bool StreamsLODsByDefault(const ITargetPlatform& TargetPlatform) const override;
	virtual bool DiscardsOptionalLODsByDefault(const ITargetPlatform& TargetPlatform) const override;
};

#endif // WITH_EDITOR

#undef UE_API
