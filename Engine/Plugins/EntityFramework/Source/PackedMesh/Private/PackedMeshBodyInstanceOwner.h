// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/ChaosUserEntity.h"
#include "Chaos/PhysicsObject.h"
#include "Misc/NotNull.h"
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
 * mesh_component::ResolvePhysicsBodyInstanceOwner hands it out as the IPhysicsBodyInstanceOwner.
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

	/** The owner stored on PhysicsObject, or nullptr when the object belongs to something else. */
	static FPackedMeshBodyInstanceOwner* FromPhysicsObject(Chaos::FConstPhysicsObjectHandle PhysicsObject);

	verse::mesh_component* GetComponent() const { return Component; }

	/** Called by a batch physics state when it is created and destroyed. An owner has at most one state attached at a time. */
	void AttachPhysicsState(TNotNull<FPackedMeshBatchPhysicsState*> InPhysicsState);
	void DetachPhysicsState(TNotNull<FPackedMeshBatchPhysicsState*> InPhysicsState);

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
};
