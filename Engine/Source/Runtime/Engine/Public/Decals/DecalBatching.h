// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Decals/DecalPrimitiveComponent.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "SceneProxies/DecalSceneProxy.h"

#define UE_API ENGINE_API

struct FDeferredDecalSceneProxyDesc;
class FSceneInterface;
class UMaterialInterface;
class UObject;

/**
 * Batched static decals: decals sharing a group (streaming cell or spatial cell of the owner), material,
 * sort order and visibility flags register as ONE decal primitive with one instance per decal.
 * Decals that gameplay addresses individually (owner-see, lifespan or destroy-after-fade) stay single-instance primitives.
 */
namespace UE::Decal::Batching
{
	/** Decals with equal keys share one primitive. */
	struct FBatchKey
	{
		/** The effective decal material (FDecalSceneProxy::GetEffectiveDecalMaterial). */
		const UMaterialInterface* Material = nullptr;
		/** Owner defined group, the streaming cell (FastGeo component cluster) or spatial cell (Mass). */
		uint64 GroupId = 0;
		int32 SortOrder = 0;
		bool bDrawInGame = false;
		bool bDrawInEditor = false;
		/** Negative determinant: the cull mode of the cached draw is per primitive, mirrored decals batch apart. */
		bool bMirrored = false;

		bool operator==(FBatchKey const& InOther) const = default;

		friend uint32 GetTypeHash(FBatchKey const& InKey)
		{
			uint32 Hash = PointerHash(InKey.Material);
			Hash = HashCombineFast(Hash, ::GetTypeHash(InKey.GroupId));
			Hash = HashCombineFast(Hash, ::GetTypeHash(InKey.SortOrder));
			const uint32 Flags = (InKey.bDrawInGame ? 1u : 0u) | (InKey.bDrawInEditor ? 2u : 0u) | (InKey.bMirrored ? 4u : 0u);
			return HashCombineFast(Hash, Flags);
		}
	};

	/**
	 * True when the decal may share a primitive with others: no owner-see flag and not addressed individually by
	 * gameplay (bInAddressedIndividually, for example a lifespan timer or destroy-after-fade).
	 */
	UE_API bool CanBatch(FDeferredDecalSceneProxyDesc const& InDesc, const bool bInAddressedIndividually);

	/** The batch key of a decal in owner group InGroupId. */
	UE_API FBatchKey MakeBatchKey(FDeferredDecalSceneProxyDesc const& InDesc, const uint64 InGroupId);

	/**
	 * Groups decals by key. InKeys holds one entry per decal, unset for decals that cannot batch. Returns the groups,
	 * each listing its decal indices in ascending order (the instance order, stable), the groups ordered by their first
	 * decal. Decals without a key, and keys with one decal only, form a group of one.
	 */
	UE_API TArray<TArray<int32>> MakeGroups(TConstArrayView<TOptional<FBatchKey>> InKeys);

	/**
	 * The instance of a decal in a batched primitive whose transform is a translation to InPrimitiveOrigin.
	 * InSpawnTime arms the lifetime fade when InDesc.bShouldFade is set (InitializationWorldTimeSeconds is ignored).
	 */
	UE_API FDecalInstance MakeInstance(FDeferredDecalSceneProxyDesc const& InDesc, FVector const& InPrimitiveOrigin, const float InSpawnTime);
}

/**
 * Game thread owner of one decal primitive, single-instance or batched (CPU-built instances), registered through the
 * decal owner API (FDecalSceneProxy, FPrimitiveSceneDesc). Used by owners without a UDecalComponent (FastGeo, Mass).
 * Created, updated and removed from the game thread or from the owner's render state tasks (FastGeo creates render
 * state on worker threads, as it adds its other primitives), one thread at a time per primitive. Deleted on the render
 * thread after its removal.
 */
class FDecalPrimitive
{
public:
	/** Owner fields of the primitive, may all be null. */
	struct FOwnerInfo
	{
		UObject* PrimitiveUObject = nullptr;
		UObject* Owner = nullptr;
		/**
		 * The owner's IPrimitiveComponent for this primitive, as the owner's mesh primitives have. With it the engine's
		 * material change propagation (object cache, render state recreation) reaches the decal. It must outlive the
		 * primitive, and the owner notifies the object cache of render state changes as it does for its meshes.
		 */
		IPrimitiveComponent* PrimitiveComponentInterface = nullptr;
#if STATS
		TStatId StatId;
#endif
	};

	/**
	 * Adds a single-instance decal primitive (the decal transform in the primitive, as UDecalComponent). InSpawnTime arms
	 * the lifetime fade when InDecalDesc.bShouldFade is set.
	 */
	static UE_API FDecalPrimitive* CreateSingle(FSceneInterface& InScene, FDeferredDecalSceneProxyDesc const& InDecalDesc, const float InSpawnTime, FOwnerInfo const& InOwnerInfo);

	/**
	 * Adds a batched decal primitive at InPrimitiveOrigin with InInstances (relative to it, see
	 * UE::Decal::Batching::MakeInstance) in draw order. InDecalDesc gives the material, sort order and visibility flags
	 * shared by every instance, its transform and values are not used.
	 */
	static UE_API FDecalPrimitive* CreateBatched(FSceneInterface& InScene, FDeferredDecalSceneProxyDesc const& InDecalDesc, FVector const& InPrimitiveOrigin, TArray<FDecalInstance>&& InInstances, FOwnerInfo const& InOwnerInfo);

	/** Removes the primitive from the scene and deletes the owner on the render thread. Null is ignored. */
	static UE_API void RemoveAndDelete(FDecalPrimitive* InPrimitive);

	/**
	 * Replaces the instances [InFirstInstance, InFirstInstance + InInstances.Num()) of a batched primitive in place. The
	 * primitive bounds grow when an instance leaves them. The instance count cannot change, re-create for that.
	 * InInstances are relative to the primitive origin as given to CreateBatched (UE::Decal::Batching::MakeInstance), with
	 * the handedness of the batch. Do not pass GetInstances() values back for a mirrored batch.
	 * For a single-instance primitive this replaces the values of its one instance (color, fade screen size, lifetime
	 * fade), its transform is the primitive transform (UpdateTransform).
	 */
	UE_API void UpdateInstances(const int32 InFirstInstance, TArray<FDecalInstance>&& InInstances);

	/**
	 * Moves a single-instance primitive, as UDecalComponent moves its own. The sign of the transform determinant is taken at
	 * creation (the cull mode of the cached draw comes from the primitive transform), re-create the primitive when it flips.
	 * Inside an FSceneInterface::FPrimitiveTransformUpdateScope the move joins the batched transform update of the scope.
	 */
	UE_API void UpdateTransform(FTransform const& InTransformWithDecalScale);

	int32 GetNumInstances() const { return bBatched ? Instances.Num() : 1; }
	bool IsBatched() const { return bBatched; }
	FVector GetPrimitiveOrigin() const { return PrimitiveOrigin; }
	/**
	 * The instances as stored. For a mirrored batch their transforms are un-mirrored (the primitive transform carries the
	 * mirroring), not the transforms given to CreateBatched or UpdateInstances.
	 */
	TConstArrayView<FDecalInstance> GetInstances() const { return Instances; }
	FPrimitiveComponentId GetPrimitiveSceneId() const { return SceneData.PrimitiveSceneId; }
	/** The proxy of the primitive, for the owner's IPrimitiveComponent (FOwnerInfo::PrimitiveComponentInterface). */
	FPrimitiveSceneProxy* GetSceneProxy() const { return SceneData.SceneProxy; }
	FSceneInterface* GetScene() const { return Scene; }

	/** Number of live FDecalPrimitive objects created on the game thread and not yet removed (leak checks, tests). */
	static UE_API int32 GetNumLive();

private:
	FDecalPrimitive() = default;
	~FDecalPrimitive() = default;

	void Register(FDecalSceneProxy* InProxy, FBoxSphereBounds const& InLocalBounds, FMatrix const& InPrimitiveToWorld, FOwnerInfo const& InOwnerInfo);
	/** Moves the mirroring of a mirrored batch's instances to the primitive transform (no-op for unmirrored batches). */
	void UnmirrorInstances(TArrayView<FDecalInstance> InOutInstances) const;
	static void InitOwnerFields(FDecalPrimitiveSceneProxyDesc& OutProxyDesc, FSceneInterface& InScene, FPrimitiveComponentId InComponentId, FOwnerInfo const& InOwnerInfo);

	FSceneInterface* Scene = nullptr;
	FPrimitiveSceneInfoData SceneData;
	FPrimitiveSceneDesc SceneDesc;
	/** CPU copy of the batched instances (bounds). Empty for single-instance primitives. */
	TArray<FDecalInstance> Instances;
	FVector PrimitiveOrigin = FVector::ZeroVector;
	bool bBatched = false;
	/**
	 * The batch holds mirrored decals: the primitive transform carries the mirroring and the instances are stored
	 * un-mirrored relative to it, because the cull mode of the cached draw comes from the primitive transform.
	 */
	bool bMirroredPrimitive = false;
};

/**
 * Base of the IPrimitiveComponent an owner gives its FDecalPrimitive (FDecalPrimitive::FOwnerInfo), with the answers
 * that come from the primitive. The owner adds what only it knows: world, names, owner, registration, used materials,
 * bounds, and what marking the render state dirty means for it.
 */
class FDecalPrimitiveOwnerComponent : public FDecalPrimitiveComponentBase
{
public:
	/** The primitive this component stands for, null while it has none. */
	virtual FDecalPrimitive const* GetDecalPrimitive() const = 0;

	virtual FPrimitiveComponentId GetPrimitiveSceneId() const override
	{
		FDecalPrimitive const* DecalPrimitive = GetDecalPrimitive();
		return DecalPrimitive ? DecalPrimitive->GetPrimitiveSceneId() : FPrimitiveComponentId();
	}

	virtual FPrimitiveSceneProxy* GetSceneProxy() const override
	{
		// The engine's material sweeps skip a primitive component without a proxy.
		FDecalPrimitive const* DecalPrimitive = GetDecalPrimitive();
		return DecalPrimitive ? DecalPrimitive->GetSceneProxy() : nullptr;
	}

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override
	{
		// FDecalPrimitive constructs and registers the proxy, the scene is never asked to.
		return nullptr;
	}

	virtual float GetLastRenderTimeOnScreen() const override
	{
		// Not tracked, the scene data of the primitive belongs to FDecalPrimitive. The value of a primitive never rendered.
		return -1000.0f;
	}

	virtual ULevel* GetComponentLevel() const override
	{
		return nullptr;
	}
};

#undef UE_API
