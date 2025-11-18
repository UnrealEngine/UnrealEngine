// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectKey.h"

#define UE_API AVALANCHEMATERIAL_API

class FMaterialUpdateContext;
class UAvaMaterialCacheSettings;
class UMaterialInterface;

namespace UE::Ava
{
	struct FResolvedShaderProfile;
}

namespace UE::Ava
{

/** Helper to cache materials over multiple frames */
class FMaterialCacheHelper : public TSharedFromThis<FMaterialCacheHelper>, public FGCObject
{
	enum class EMaterialCacheStatus : uint8
	{
		/** Material is waiting to call CacheShaders */
		Waiting,
		/** Material called CacheShaders */
		Caching,
	};

	struct FMaterialKey
	{
		/** Object key to the Material being cached */
		TObjectKey<UMaterialInterface> Material;
		/** Shader profile to use for caching the material shaders */
		FName ShaderProfile;

		bool operator==(const FMaterialKey& InOther) const
		{
			return Material == InOther.Material && ShaderProfile == InOther.ShaderProfile;
		}
		friend uint32 GetTypeHash(const FMaterialKey& InKey)
		{
			return HashCombineFast(GetTypeHash(InKey.Material), GetTypeHash(InKey.ShaderProfile));
		}
	};

	struct FObjectData
	{
		/** All the keys to the materials belonging to an object that are still incomplete */
		TSet<FMaterialKey> IncompleteMaterialKeys;
	};

	struct FMaterialData
	{
		/** Material that is pending completion */
		TObjectPtr<UMaterialInterface> Material;
		/** Gives the status of cache */
		EMaterialCacheStatus CacheStatus = EMaterialCacheStatus::Waiting;
	};

public:
	UE_API static FMaterialCacheHelper& Get();

	/**
	 * Caches the materials in the given object.
	 * @param InObject the object to gather materials for via the material bridge api
	 * @param InShaderProfile the shader profile to use for caching shaders. If none, it will cache via UMaterial::CacheShaders
	 * @return true if materials were gathered for the object, false otherwise. (e.g. if object's materials were already gathered, or no material bridge found)
	 */
	UE_API bool RequestCacheMaterials(const UObject* InObject, FName InShaderProfile = NAME_None);

	/** Processes materials pending completion with a limited time budget */
	UE_API void Tick();

	/** Returns true if there are still any materials being cached */
	UE_API bool IsCaching() const;

	/** Returns true if there are materials from the given object that are still being cached */
	UE_API bool IsCaching(const UObject* InObject) const;

	/** Dumps all the materials that are still being processed (i.e. still incomplete) to the output log */
	UE_API void DumpMaterials();

	//~ Begin FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& InCollector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject

private:
	/** Resets the object and material map */
	void Reset();

	/** Registers the tick function to get called every frame */
	void RegisterTick();

	/** Unregisters the tick function from being called every frame */
	void UnregisterTick();

	/**
	 * Caches as many queued materials as the time budget allows, and updates the status of each material to 'caching'
	 * It also removes any material that is fully complete.
	 */
	void ProcessMaterials();

	/** Finds the shader profile matching the given name */
	const FResolvedShaderProfile* FindShaderProfile(FName InShaderProfile) const;

	/** Caches the given material's shaders with the given shader profile. If not found, it will use the UMaterial::CacheShaders for compilation */
	void CacheMaterial(TNotNull<UMaterialInterface*> InMaterial, FName InShaderProfile);

	/** Determines whether the given material is complete */
	bool IsMaterialComplete(TNotNull<UMaterialInterface*> InMaterial, FName InShaderProfile) const;

	/** Removes the complete materials from the objects' IncompleteMaterials set */
	void RemoveCompletedMaterials();

	/** Process async results if shader is compiling */
	void ProcessShadersCompiling();

	/**
	 * Gathers the material data for an object, or skips it if the object's materials have been gathered before.
	 * returns true if a material bridge was found for the object and visited its materials
	 */
	bool GatherMaterialData(const UObject* InObject, FName InShaderProfile);

	/** Objects that have already been gathered, mapped to the incomplete materials that were gathered for the object */
	TMap<FObjectKey, FObjectData> Objects;

	/** All the materials that have already been gathered and are pending completion. Once materials are complete, they're removed from this map */
	TMap<FMaterialKey, FMaterialData> Materials;

	/** Time when BeginFrame was called */
	double BeginFrameTime = 0.0;

	/** Current time budget left for the tick. Resets every tick */
	float RemainingTimeBudget = 0.f;

	/** Number of frames where Tick was skipped because the frame time was past max frame time */
	int32 FramesStarved = 0;

	/** Handle to the BeginFrame delegate to keep track of BeginFrameTime */
	FDelegateHandle BeginFrameHandle;

	/** Handle to the delegate for ticking */
	FDelegateHandle EndFrameHandle;

	/** Reset material cache */
	bool bResetRequested = false;
};

} // UE::Ava

#undef UE_API
