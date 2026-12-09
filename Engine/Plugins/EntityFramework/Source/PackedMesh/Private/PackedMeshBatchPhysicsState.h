// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/PhysicsObject.h"
#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "Math/Transform.h"
#include "PackedMeshBatchNavigation.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsInterfaceDeclaresCore.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"

class FPackedMeshBodyInstanceOwner;
class FReferenceCollector;
class IPhysicsProxyBase;
class UBodySetup;
class UMaterialInterface;
class UObject;
class UPackedMesh;
class UStaticMesh;
struct FPackedMeshBatch;
struct FResourceSizeEx;

namespace verse
{
	class FVersePhysicsScene;
}

/**
 * Static bodies for one packed mesh batch, one per non-zero-scale instance, index-parallel with the instances
 * (a zero-scale instance keeps its ordinal with a null body). Creation and destruction run on the game thread.
 * The state is attached to the batch's body owner from construction to destruction; the owner itself outlives it,
 * and CreateBodies and DestroyBodies keep the owner's set of live physics objects in step with the bodies.
 */
struct FPackedMeshBatchPhysicsState
{
	/** InVersePhysicsScene is the Verse physics scene the batch's bodies register with, if the component's simulation has one. */
	FPackedMeshBatchPhysicsState(FPackedMeshBodyInstanceOwner& InOwner, int32 InBatchIndex, TWeakPtr<verse::FVersePhysicsScene> InVersePhysicsScene);
	~FPackedMeshBatchPhysicsState();

	// The owner points back to the state while it is attached, so a state must never be copied or moved.
	FPackedMeshBatchPhysicsState(const FPackedMeshBatchPhysicsState&) = delete;
	FPackedMeshBatchPhysicsState(FPackedMeshBatchPhysicsState&&) = delete;
	FPackedMeshBatchPhysicsState& operator=(const FPackedMeshBatchPhysicsState&) = delete;
	FPackedMeshBatchPhysicsState& operator=(FPackedMeshBatchPhysicsState&&) = delete;

	int32 GetBatchIndex() const { return BatchIndex; }

	/**
	 * Bodies copy the batch descriptor's body (or the mesh default instance) and take GatedCollisionEnabled. None are created
	 * when the mesh has no body setup or the gated mode is NoCollision. They are registered with the Verse physics scene,
	 * whose collision events report a contact only when it knows both bodies, so a Verse body touching the batch reports
	 * the contact. The batch has no FVerseRigidBody, so its own component receives no collision events.
	 */
	void CreateBodies(const FPackedMeshBatch& Batch, const FTransform& ComponentTransform, ECollisionEnabled::Type GatedCollisionEnabled, FPhysScene& PhysScene);
	void DestroyBodies();
	bool HasBodies() const { return NumBodies > 0; }
	int32 GetNumBodies() const { return NumBodies; }
	/**
	 * Batch instance count as of the last CreateBodies call, recorded there unconditionally, even when the gate or a
	 * missing body setup keeps every body from being created. Compare against the batch's live GetNumInstances() to
	 * tell whether the batch was rebuilt with a different instance count since.
	 */
	int32 GetNumInstancesBuiltFor() const { return NumInstancesBuiltFor; }

	void SetCollisionEnabled(ECollisionEnabled::Type NewCollisionEnabled);
	ECollisionEnabled::Type GetCollisionEnabled() const { return BodyPrototype.GetCollisionEnabled(); }

	/** Re-evaluates the batch's navigation element against the component's current settings, at the transform the bodies stand at. */
	void RefreshNavigation();

	/** Takes the batch out of navigation until its bodies are created again. */
	void ResetNavigation();

	/**
	 * Follows a moved owning entity. Bodies are teleported while the component scale is unchanged and rebuilt once it
	 * changes, because shape scale and the zero-scale skip are settled when the bodies are created. The batch's own
	 * instance transforms are baked and are never revisited.
	 */
	void UpdateBodyTransforms(const FPackedMeshBatch& Batch, const FTransform& ComponentTransform, ECollisionEnabled::Type GatedCollisionEnabled, FPhysScene& PhysScene);

	UBodySetup* GetBodySetup() const { return BodySetup.Get(); }
	UStaticMesh* GetMesh() const { return Mesh.Get(); }
	/** Index is the instance ordinal; INDEX_NONE returns the first live body. */
	FBodyInstance* GetBodyInstance(int32 Index) const;
	TArray<Chaos::FPhysicsObject*> GetAllPhysicsObjects() const;
	const FBodyInstance& GetBodyPrototype() const { return BodyPrototype; }

	const FPackedMeshBatchNavigation& GetNavigation() const
	{
		return Navigation;
	}

	/** Material slot count of the batch mesh. */
	int32 GetNumMaterials() const;
	/** The batch mesh default for the slot, with the batch's unique material substituted when it resolves. Component-level overrides do not reach physics. */
	UMaterialInterface* GetMaterial(int32 SlotIndex) const;

#if WITH_EDITOR
	/**
	 * Re-applies the physical materials onto the shapes of the bodies when the materials GetMaterial resolves, or the physical materials
	 * the bodies resolve, changed since the bodies were created. A shape keeps the physical material it was created with, so a redirect
	 * that repoints the packed mesh at another material or physical material (a consolidation) would otherwise leave hits on the batch
	 * reporting the previous one. Called from the packed mesh refresh only: a physical material repointed inside a part's body setup
	 * or inside a material, neither of which the packed mesh references, reaches the shapes the next time the bodies are rebuilt.
	 */
	void RefreshPhysicalMaterials();
#endif

	/**
	 * Reports the objects the bodies use, such as the physical material override, on behalf of ReferencingObject. Only the prototype
	 * holds them: every body is a copy of it that leaves the override to the body owner, which answers from the prototype.
	 */
	void AddReferencedObjects(FReferenceCollector& Collector, const UObject* ReferencingObject);

	/** Memory of this state, its bodies and the instance copy its navigation keeps. */
	void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const;

private:
	/** Bodies that came back from InitStaticBodies with a live physics actor. */
	int32 CountInitializedBodies() const;
	void RegisterVerseProxies();
	/** Called before the bodies are released: an entry left behind is dereferenced by IsValidProxy once its proxy is freed. */
	void UnregisterVerseProxies();
	const UPackedMesh* GetPackedMesh() const;
	const FPackedMeshBatch* GetBatch() const;
#if WITH_EDITOR
	/** The material GetMaterial resolves for each slot, then the physical materials the first live body resolves, by identity. */
	void GetMaterialKeys(TArray<FObjectKey>& OutMaterialKeys) const;
#endif

	/** Kept by the packed mesh implementation beyond this state, so a cached pointer to it never dangles when the bodies go away. */
	FPackedMeshBodyInstanceOwner& Owner;
	FBodyInstance BodyPrototype;
	TArray<FBodyInstance*> Bodies;
	TWeakObjectPtr<UBodySetup> BodySetup;
	TWeakObjectPtr<UStaticMesh> Mesh;
	/** Component transform the bodies were last built or teleported with. */
	FTransform AppliedComponentTransform = FTransform::Identity;
	int32 BatchIndex = INDEX_NONE;
	int32 NumBodies = 0;
	/** Backs GetNumInstancesBuiltFor(). Only CreateBodies writes it; DestroyBodies has no batch to read a new count from, so it leaves the last recorded count alone. */
	int32 NumInstancesBuiltFor = 0;
	/** The batch's navigation element, registered only while bodies exist: see FPackedMeshBatchNavigation. */
	FPackedMeshBatchNavigation Navigation;
	/** Weak: the scene clears its own proxies when it leaves the world, and can go away before the bodies do. */
	TWeakPtr<verse::FVersePhysicsScene> VersePhysicsScene;
	/** The proxies of the bodies RegisterVerseProxies registered, so exactly those are unregistered. */
	TArray<const IPhysicsProxyBase*> RegisteredVerseProxies;
#if WITH_EDITOR
	/** GetMaterialKeys when the bodies were created or last refreshed. Compared by identity: a previous material may already be gone. */
	TArray<FObjectKey> BodyMaterialKeys;
#endif
};
