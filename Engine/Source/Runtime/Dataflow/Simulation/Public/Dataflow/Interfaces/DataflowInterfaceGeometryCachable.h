// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/Interface.h"
#include "Misc/Optional.h"
#include "Containers/ArrayView.h"
#include "Math/MathFwd.h"
#include "Templates/UniquePtr.h"
#include "DataflowInterfaceGeometryCachable.generated.h"

class USkeletalMesh;
class USkeletalMeshComponent;
class USkinnedAsset;
class UStaticMesh;

UINTERFACE(meta = (CannotImplementInterfaceInBlueprint), MinimalAPI)
class UDataflowGeometryCachable : public UInterface
{
	GENERATED_BODY()
};

/** An asset that can produces a geometry cache */
class IDataflowGeometryCachable
{
	GENERATED_BODY()

public:
	/**
	* State interface used by BeginGeometryCacheGeneration / EndGeometryCacheGeneration.
	* Owned by the caller for the length of the generation, so an implementation keeps none of its own.
	*/
	struct IState
	{
		virtual ~IState() = default;
	};

	/**
	* Called at the beginning of the geometry cache generation
	* Always paired, including when a bake is cancelled.
	* @see EndGeometryCacheGeneration
	* @return an IState compatible object that can be used for state book-keepping, will be passed to EndGeometryCacheGeneration
	*/
	virtual TUniquePtr<IState> BeginGeometryCacheGeneration() { return nullptr; }

	/** Called once per geometry cache frame before sampling, whichever mesh is being cached, so an implementation always has a per-frame hook. */
	virtual void AdvanceGeometryCacheFrame() {}

	/** Computes skeletal mesh positions for geometry cache. Empty when the asset embeds no skeletal mesh. */
	virtual TArray<FVector3f> GetGeometryCachePositions(const USkeletalMesh* SkeletalMesh) const { return TArray<FVector3f>(); }

	/** Computes static mesh positions for geometry cache. Empty when the asset embeds no static mesh. */
	virtual TArray<FVector3f> GetGeometryCachePositions(const UStaticMesh* StaticMesh) const { return TArray<FVector3f>(); }

	/**
	 * Computes positions for the asset's own render mesh. Empty when the asset only caches embedded meshes.
	 * A read of whatever the last AdvanceGeometryCacheFrame produced, so calling it again is free.
	 */
	virtual TArray<FVector3f> GetGeometryCachePositions() const { return TArray<FVector3f>(); }

	/** Skinned asset the cache track topology is built from, when caching the asset's own render mesh. */
	virtual const USkinnedAsset* GetGeometryCacheSkinnedAsset() const { return nullptr; }

	/** Restores what BeginGeometryCacheGeneration changed. Takes back exactly the state that call returned. */
	virtual void EndGeometryCacheGeneration(TUniquePtr<IState> CaptureState) {}

	/** Get mapping from final mesh vertex index to raw import vertex index */
	virtual TOptional<TArray<int32>> GetMeshImportVertexMap(const USkinnedAsset& SkinnedMeshAsset) const { return TOptional<TArray<int32>>(); }

	/** Returns true if the asset supports animation update from a skeletal mesh  */
	virtual bool IsSkeletalMeshAnimationCompatible(const USkeletalMeshComponent* SkeletalMeshComponent) const { return true; };
};
