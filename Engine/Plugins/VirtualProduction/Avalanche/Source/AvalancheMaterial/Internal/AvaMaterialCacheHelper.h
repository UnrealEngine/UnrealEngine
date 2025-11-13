// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectKey.h"

#define UE_API AVALANCHEMATERIAL_API

class UMaterialInterface;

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

	struct FObjectData
	{
		/** All the materials belonging to an object that are still incomplete */
		TSet<TObjectKey<UMaterialInterface>> IncompleteMaterials;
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
	 * The materials are found via the material bridge api.
	 * Returns true if materials were gathered for the object, false otherwise. (e.g. if object's materials were already gathered, or no material bridge found)
	 */
	UE_API bool RequestCacheMaterials(const UObject* InObject);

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

	/** Removes the complete materials from the objects' IncompleteMaterials set */
	void RemoveCompletedMaterials();

	/** Process async results if shader is compiling */
	void ProcessShadersCompiling();

	/**
	 * Gathers the material data for an object, or skips it if the object's materials have been gathered before.
	 * returns true if a material bridge was found for the object and visited its materials
	 */
	bool GatherMaterialData(const UObject* InObject);

	/** Objects that have already been gathered, mapped to the incomplete materials that were gathered for the object */
	TMap<FObjectKey, FObjectData> Objects;

	/** All the materials that have already been gathered and are pending completion. Once materials are complete, they're removed from this map */
	TMap<TObjectKey<UMaterialInterface>, FMaterialData> Materials;

	/** Current time budget left for the tick. Resets every tick */
	float RemainingTimeBudget = 0.f;

	/** Handle to the delegate for ticking */
	FDelegateHandle TickHandle;
};

} // UE::Ava

#undef UE_API
