// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/PhysicsObject.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Engine/EngineTypes.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Transform.h"
#include "PackedMeshEffectiveDescriptor.h"
#include "MeshEntityComponentBaseImpl.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#if WITH_EDITOR
#include "Delegates/IDelegateInstance.h"
#include "Misc/Guid.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"
#endif // WITH_EDITOR

class FPackedMeshBodyInstanceOwner;
class IPhysicsBodyInstanceOwner;
class UMaterialInterface;
class UPackedMesh;
struct FPackedMeshBatch;
struct FPackedMeshBatchPhysicsState;
struct FPackedMeshBatchRenderState;

/**
 * mesh_component implementation for UPackedMesh. Owns one instanced scene primitive per batch, index-parallel
 * with UPackedMesh::Batches. The PackedMesh module resolves the batch render states as the component's
 * IPrimitiveComponent and IStaticMeshComponent.
 */
struct FMeshEntityComponentImpl_PackedMesh : public FMeshEntityComponentBaseImpl
{
	UE_MESH_ENTITY_COMPONENT_IMPL_TYPE(FMeshEntityComponentImpl_PackedMesh, FMeshEntityComponentBaseImpl)

	explicit FMeshEntityComponentImpl_PackedMesh(verse::mesh_component& InOwner);
	virtual ~FMeshEntityComponentImpl_PackedMesh() override;

	UPackedMesh* GetPackedMesh() const;

	/** The component-side inputs every batch's effective descriptor combines with its own; refreshed once per component rather than once per batch. */
	const UE::SceneGraph::PackedMesh::FEffectiveDescriptorComponentInputs& GetComponentDescriptorInputs() const { return ComponentDescriptorInputs; }

	/** One render state per batch, in batch order; empty while the implementation has none. */
	TConstArrayView<TUniquePtr<FPackedMeshBatchRenderState>> GetRenderStates() const { return RenderStates; }

	/** The render state of the batch at BatchIndex, or nullptr. */
	FPackedMeshBatchRenderState* FindRenderState(int32 BatchIndex) const;

	/** The physics state of the batch at BatchIndex, or nullptr while the component is out of the physics scene. */
	FPackedMeshBatchPhysicsState* FindPhysicsState(int32 BatchIndex) const;

	// FMeshEntityComponentBaseImpl interface
	virtual void OnInitialized() override;
	virtual void OnUninitializing() override;
	virtual void AddToWorld() override;
	virtual void RemoveFromWorld() override;
	virtual void BeginSimulation() override {}
	virtual void EndSimulation() override {}
	virtual UBodySetup* GetBodySetup() const override { return nullptr; }
	virtual void SetParameterFromProperty(const FProperty* InProperty) override;
	virtual void OnVisualPropertyChanged() override;
	virtual bool IsAddedToWorld() const override { return bAddedToWorld; }
	virtual const FBoxSphereBounds& GetBounds() const override { return CachedBounds; }
	virtual FBoxSphereBounds GetLocalBounds() const override;
	virtual void PrecachePSOs() override;
	virtual void FlushCustomPrimitiveDataToScene() override;
	virtual int32 GetNumMaterials() const override;
	virtual int32 GetMaterialSlotIndex(FName InMaterialSlotName) const override;
#if WITH_EDITOR
	virtual void SetRenderAsSelected(bool bSelected) override;
	virtual void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) override;
	virtual void SetHiddenInEditor(bool bHidden) override;
	virtual bool IsHiddenInEditor() const override;
#endif // WITH_EDITOR
#if MESH_DRAW_COMMAND_STATS
	virtual void SetMeshDrawCommandStatsCategory(FName InCategory) override;
#endif // MESH_DRAW_COMMAND_STATS
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	virtual void OnOwnerBeginDestroy() override;
	virtual bool IsReadyForOwnerFinishDestroy() const override;
	virtual void OnOwnerFinishDestroy() override;
	virtual void OnDetailModeChanged() override;

	// Physics, driven through FMeshEntityComponentPhysicsImpl_PackedMesh. The bodies live here because a batch defers them
	// while its render state is in the world and its part mesh compiles.
	void AddToPhysicsScene();
	void RemoveFromPhysicsScene();
	void UpdatePhysicsTransform();
	void OnCollisionSettingsChanged();
	/** Re-evaluates every batch's navigation element after the component's CanAffectNavigation changed; collision is left alone. */
	void OnNavigationSettingsChanged();
	/**
	 * The body owner of the batch whose live body PhysicsObject belongs to, or nullptr when it belongs to none, such as a handle
	 * kept past the destruction of its body: the handle is matched by address and never dereferenced. Without a physics object,
	 * the first batch owner with a live body. Off the game thread, the caller must hold the physics scene read lock, as scene
	 * queries do when they convert their results: BodyInstanceOwners only grows while the component has no body in the scene,
	 * and the implementation is only destroyed out of it, so the lock keeps both stable for the duration of the call.
	 */
	IPhysicsBodyInstanceOwner* ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle PhysicsObject);

#if WITH_EDITOR
	/**
	 * Called by a batch render state when its mesh finishes compiling, before the batch rebuilds its proxy, and after a
	 * synchronous build of its mesh. The mesh's slot layout may have changed, so the batch's materials are resolved again,
	 * even while the component is out of the world. While it is in the world, the component bounds follow the batch's
	 * box. While it is in the physics scene, the bodies are rebuilt from the current collision settings, at the transform
	 * the other batches' bodies were last pushed to (a push still pending takes them to the current one): none were created
	 * or updated while the mesh compiled, and a collision edit leaves existing bodies with the previous shapes.
	 */
	void OnBatchMeshCompiled(int32 BatchIndex);

	/**
	 * Called by a batch render state when its part mesh starts compiling. The batch leaves navigation until
	 * OnBatchMeshCompiled rebuilds its bodies: a compiling mesh can only be waited on from the game thread, and the
	 * navigation generator exports from its workers.
	 */
	void OnBatchMeshCompiling(int32 BatchIndex);

	/** Called by a batch render state when it creates its render state and finds its live box actually refreshed (not merely reused, and not left standing while its mesh is compiling); the component bounds follow while the component is in the world. */
	void OnBatchBoundsRefreshed();

	/**
	 * Bound to UPackedMesh::GetOnRefreshedDelegate() while this implementation has the packed mesh resolved.
	 * A refresh from its parts, or an undo or redo of one, may have re-sorted the packed mesh's unique materials, so the
	 * owning mesh_component's name-keyed material cache is re-derived before the batches and cached bounds are refreshed
	 * from it. A rebuild in place (a BuildId other than the one the states were created for) replaced the batches
	 * themselves, so the render and physics states are recreated instead. A batch whose part mesh was replaced by another
	 * object or by none within the same bake (a force delete or a consolidation repointing it) is refreshed in place, see
	 * RefreshBatchesWithReplacedPartMeshes; the bodies of every other batch take the physical materials of whatever its
	 * slots resolve to now, which a redirect of a baked material changes. OldUniqueMaterialSlotNames is the packed mesh's
	 * unique material slot names as they were just before the change.
	 */
	void OnPackedMeshRefreshed(UPackedMesh& RefreshedPackedMesh, TConstArrayView<FName> OldUniqueMaterialSlotNames);
#endif // WITH_EDITOR

private:
	void CreateRenderStates();
	/** Deletes every batch render state, or retires one the rendering thread or a PSO precache completion task can still reach (see PackedMeshRetiredRenderStates.h). */
	void DestroyRenderStates();
#if WITH_EDITOR
	/** Idempotent; safe to call whether or not a subscription is currently held. */
	void SubscribeToPackedMeshRefresh(UPackedMesh& PackedMesh);
	void UnsubscribeFromPackedMeshRefresh();
	/** Takes the component through the same steps as a re-initialization with this implementation kept, for batches rebuilt in place. */
	void RecreateStatesForRebuiltPackedMesh(TConstArrayView<FName> OldUniqueMaterialSlotNames);
	/**
	 * Refreshes every batch whose part mesh is no longer the one recorded in StatesBatchMeshes as after a compile of its new
	 * part: live box, materials, bodies and proxy, or none of them without a part. The batch render states are kept rather
	 * than recreated: the global render state recreate context a force delete or a consolidation opens holds raw pointers
	 * to them until the replacement completes, and it only rebuilds proxies, so the bodies built from the previous part
	 * would otherwise outlive it.
	 */
	void RefreshBatchesWithReplacedPartMeshes(const UPackedMesh& PackedMesh);
#endif // WITH_EDITOR
	void CreatePhysicsStates();
	void DestroyPhysicsStates();
	/** Pushes a changed component transform onto every batch's bodies. Does nothing while the component has not moved. */
	void UpdateBatchBodyTransforms();
	/** Collision mode the batch's bodies should carry: what its descriptor asks for, gated by the component's Collidable and Queryable flags. */
	ECollisionEnabled::Type GetGatedCollisionEnabled(const FPackedMeshBatch& Batch) const;
	/**
	 * Whether the batch's bodies are left alone for now: its part mesh compiles and its render state will be told when the
	 * compile lands, at which point OnBatchMeshCompiled rebuilds them. A batch whose render state is not in the world is
	 * never deferred: a dedicated server has none, and one the component's detail mode kept out of the world may never
	 * have registered as a dependent of its part.
	 */
	bool ShouldDeferBatchBodies(const FPackedMeshBatch& Batch, int32 BatchIndex) const;
	/** Pushes the component's material overrides onto every batch; marks batches whose slots changed render-state dirty when asked. */
	void RefreshBatchMaterials(bool bMarkChangedBatchesDirty);
	/** Resolves ComponentDescriptorInputs from the component's reflected properties, once per refresh sweep across every batch. */
	void RefreshComponentDescriptorInputs();
	void UpdateCachedBounds();

	/** Union of the batches' live boxes; the baked packed mesh box when no batch has one (no render states, or meshes without bounds). */
	FBox ComputeLocalBox() const;

	TArray<TUniquePtr<FPackedMeshBatchRenderState>> RenderStates;
	/**
	 * Body owner of each batch, by batch index; added as batches need them and kept for the lifetime of this implementation.
	 * Engine code keeps raw pointers to them (a character's movement base) and only checks them through GetSourceObject(),
	 * the component, so an owner has to outlive every physics state attached to it, and the component itself when that
	 * outlives this implementation: the destructor retires them then (see ShutdownRetiredBodyInstanceOwners). Declared
	 * before PhysicsStates so the states, which detach on destruction, go first.
	 */
	TArray<TUniquePtr<FPackedMeshBodyInstanceOwner>> BodyInstanceOwners;
	TArray<TUniquePtr<FPackedMeshBatchPhysicsState>> PhysicsStates;
	TArray<TObjectPtr<UMaterialInterface>> ComponentOverrideMaterials;
	FBoxSphereBounds CachedBounds = FBoxSphereBounds(ForceInit);

	/** See GetComponentDescriptorInputs; kept alongside ComponentOverrideMaterials as the other component-wide input every batch shares. */
	UE::SceneGraph::PackedMesh::FEffectiveDescriptorComponentInputs ComponentDescriptorInputs;

	/**
	 * Component transform the batch bodies were last pushed to, or created at by CreatePhysicsStates, so an unmoved component
	 * costs one comparison a frame. Bodies created between two pushes are created at it too: when the component moved since,
	 * the push it signaled then moves them along with the others, even if the component ends the frame back at this transform.
	 */
	FTransform LastBodyComponentTransform = FTransform::Identity;
	bool bAddedToWorld = false;

	/** Set between AddToPhysicsScene and RemoveFromPhysicsScene, independently of bAddedToWorld, which the component's detail mode also gates. */
	bool bAddedToPhysicsScene = false;

#if WITH_EDITOR
	/** The packed mesh the refresh delegate below is currently bound to; captured at subscribe time so unsubscribing does not depend on re-resolving GetPackedMesh(), which may already point elsewhere by teardown. */
	TWeakObjectPtr<UPackedMesh> SubscribedPackedMesh;
	FDelegateHandle PackedMeshRefreshedHandle;

	/** UPackedMesh::BuildId of the bake the render and physics states were created for; see OnPackedMeshRefreshed. */
	FGuid StatesBuildId;

	/** The part mesh each batch's states were last derived from, index-parallel with UPackedMesh::Batches. Compared by identity: the previous part may already be gone. */
	TArray<FObjectKey> StatesBatchMeshes;

	/** Applied to every batch as CreateRenderStates makes it, so a re-initialization (a details edit, an undo, a rebuild in place) keeps them. */
	bool bRenderAsSelected = false;
	bool bLevelInstanceEditingState = false;
#endif // WITH_EDITOR

#if MESH_DRAW_COMMAND_STATS
	/** Applied to every batch as CreateRenderStates makes it; see SetMeshDrawCommandStatsCategory. */
	FName MeshDrawCommandStatsCategory;
#endif // MESH_DRAW_COMMAND_STATS
};
