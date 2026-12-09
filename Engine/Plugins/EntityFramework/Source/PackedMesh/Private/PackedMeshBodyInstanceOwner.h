// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/ChaosUserEntity.h"
#include "Chaos/PhysicsObject.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Misc/NotNull.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "PhysicsEngine/PhysicsBodyInstanceOwnerInterface.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

namespace verse
{
	class mesh_component;
}
struct FPackedMeshBatchPhysicsState;

/**
 * Non-UObject owner of the static bodies of one packed mesh batch. Chaos stores it as the user-defined entity of every
 * body, so hit and overlap results resolve back to the mesh_component through GetOwnerObject(), and
 * mesh_component::ResolvePhysicsBodyInstanceOwner hands it out as the IPhysicsBodyInstanceOwner. That resolution goes
 * through HasLivePhysicsObject rather than through the user-defined entity: a caller can hold on to a physics object
 * handle past the destruction of its body, so the handle is never dereferenced.
 *
 * Engine code can keep a raw pointer to it (a character's movement base) and only checks it through GetSourceObject(),
 * the component, which outlives the batch's bodies. The packed mesh implementation therefore keeps the owner for its own
 * lifetime, or until the component is gone when the component outlives the implementation, and the batch's physics state
 * attaches to it while it exists. A detached owner answers as a batch with no body.
 *
 * It answers as static, immovable world geometry with no velocity, whether or not the entity moves: a packed mesh is
 * static scenery (see UPackedMesh), so a movement base on it never inherits its motion.
 */
class FPackedMeshBodyInstanceOwner : public FChaosUserDefinedEntity, public IPhysicsBodyInstanceOwner
{
public:
	static const FName EntityTypeName;

	explicit FPackedMeshBodyInstanceOwner(TNotNull<verse::mesh_component*> InComponent);
	virtual ~FPackedMeshBodyInstanceOwner() override = default;

	// Chaos stores this object's address as the user-defined entity of every body it owns, a movement base can cache it,
	// and it holds a back-pointer to its attached physics state, so instances must never be copied or moved.
	FPackedMeshBodyInstanceOwner(const FPackedMeshBodyInstanceOwner&) = delete;
	FPackedMeshBodyInstanceOwner(FPackedMeshBodyInstanceOwner&&) = delete;
	FPackedMeshBodyInstanceOwner& operator=(const FPackedMeshBodyInstanceOwner&) = delete;
	FPackedMeshBodyInstanceOwner& operator=(FPackedMeshBodyInstanceOwner&&) = delete;

	verse::mesh_component* GetComponent() const { return Component; }

	/** Called by a batch physics state when it is created and destroyed. An owner has at most one state attached at a time. */
	void AttachPhysicsState(TNotNull<FPackedMeshBatchPhysicsState*> InPhysicsState);
	void DetachPhysicsState(TNotNull<FPackedMeshBatchPhysicsState*> InPhysicsState);

	/**
	 * Whether PhysicsObject is the physics object of one of the attached state's live bodies. The handle is only compared by
	 * address, so one kept past the destruction of its body is safe to pass, and a detached owner answers no. This call is safe
	 * from any thread, because the set is written on the game thread outside the physics scene lock: asynchronous scene queries
	 * resolve the owners of their overlap results on task graph workers or the physics thread. The rest of the owner is not:
	 * its getters read the attached physics state, which only the scene read lock held by those queries keeps alive.
	 */
	bool HasLivePhysicsObject(Chaos::FConstPhysicsObjectHandle PhysicsObject) const;

	/** Called on the game thread by the attached batch physics state once its bodies are created, and before it releases them. */
	void SetLivePhysicsObjects(TConstArrayView<Chaos::FPhysicsObject*> PhysicsObjects);
	void ResetLivePhysicsObjects();

	/** Memory the live physics object set allocated. Game thread only. */
	SIZE_T GetLivePhysicsObjectsAllocatedSize() const { return LivePhysicsObjects.GetAllocatedSize(); }

	//~ Begin FChaosUserDefinedEntity interface
	virtual TWeakObjectPtr<UObject> GetOwnerObject() override { return ComponentPtr; }
	//~ End FChaosUserDefinedEntity interface

	//~ Begin IPhysicsBodyInstanceOwner interface
	virtual bool IsStaticPhysics() const override { return true; }
	virtual bool IsMultiBodyOverlap() const override { return false; }
	virtual UObject* GetSourceObject() const override;
	virtual UObject* GetSourceObjectOwner() const override;
	virtual FTransform GetPhysicsOwnerTransform() const override;
	virtual FTransform GetPhysicsOwnerSocketTransform(FName InSocketName) const override { return FTransform::Identity; }
	virtual ECollisionChannel GetCollisionObjectType() const override;
	virtual ECollisionEnabled::Type GetCollisionEnabled() const override;
	virtual UBodySetup* GetPhysicsBodySetup() const override;
	virtual ECollisionResponse GetCollisionResponseToChannel(ECollisionChannel Channel) const override;
	virtual const FWalkableSlopeOverride& GetWalkableSlopeOverride() const override;
	virtual Chaos::FPhysicsObject* GetPhysicsObjectById(Chaos::FPhysicsObjectId Id) const override;
	virtual bool IsPhysicsOwnerMovable() const override { return false; }
	virtual bool IsPhysicsOwnerSimulatingPhysics() const override { return false; }
	virtual FVector GetPhysicsOwnerVelocity() const override { return FVector::ZeroVector; }
	virtual UObject* GetPhysicsOwnerAttachmentRoot() const override;
	virtual bool IsPhysicsObjectWorldGeometry() const override { return true; }
	virtual bool DoesSocketExistOnPhysicsOwner(FName InSocketName) const override { return false; }
	virtual TArray<Chaos::FPhysicsObject*> GetAllPhysicsObjects() const override;
	virtual FBodyInstance* GetBodyInstance(FName BoneName = NAME_None, bool bGetWelded = true, int32 Index = INDEX_NONE) const override;
	virtual UPhysicalMaterial* GetPhysicsMaterialOverride() const override;
	virtual UMaterialInterface* GetPhysicsMaterialBase() const override;
	virtual int32 GetNumMaterials() const override;
	virtual UMaterialInterface* GetMaterial(int32 Index) const override;
	//~ End IPhysicsBodyInstanceOwner interface

private:
	verse::mesh_component* Component = nullptr;
	TWeakObjectPtr<UObject> ComponentPtr;
	/** The attached batch physics state, or nullptr while the batch has none. */
	FPackedMeshBatchPhysicsState* PhysicsState = nullptr;
	/** Physics objects of the attached state's live bodies, compared by address only. Written on the game thread only. */
	TSet<Chaos::FConstPhysicsObjectHandle> LivePhysicsObjects;
	/** Guards LivePhysicsObjects against readers off the game thread; a reader on the game thread does not take it. */
	mutable FTransactionallySafeRWLock LivePhysicsObjectsLock;
};
