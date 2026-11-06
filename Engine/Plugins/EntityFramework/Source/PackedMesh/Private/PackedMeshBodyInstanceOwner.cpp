// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackedMeshBodyInstanceOwner.h"

#include "Entity.h"
#include "PackedMeshBatchPhysicsState.h"
#include "MeshEntityComponent.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

const FName FPackedMeshBodyInstanceOwner::EntityTypeName("PackedMeshBodyInstanceOwner");

FPackedMeshBodyInstanceOwner::FPackedMeshBodyInstanceOwner(TNotNull<verse::mesh_component*> InComponent)
	: FChaosUserDefinedEntity(EntityTypeName)
	, Component(InComponent)
	, ComponentPtr(InComponent)
{
}

void FPackedMeshBodyInstanceOwner::AttachPhysicsState(TNotNull<FPackedMeshBatchPhysicsState*> InPhysicsState)
{
	check(PhysicsState == nullptr);
	PhysicsState = InPhysicsState;
}

void FPackedMeshBodyInstanceOwner::DetachPhysicsState(TNotNull<FPackedMeshBatchPhysicsState*> InPhysicsState)
{
	check(PhysicsState == InPhysicsState);
	PhysicsState = nullptr;
}

FPackedMeshBodyInstanceOwner* FPackedMeshBodyInstanceOwner::FromPhysicsObject(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	if (PhysicsObject == nullptr)
	{
		return nullptr;
	}

	FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead(PhysicsObject);
	FChaosUserDefinedEntity* UserDefinedEntity = Interface->GetUserDefinedEntity(PhysicsObject);
	if (UserDefinedEntity != nullptr && UserDefinedEntity->GetEntityTypeName() == EntityTypeName)
	{
		return static_cast<FPackedMeshBodyInstanceOwner*>(UserDefinedEntity);
	}
	return nullptr;
}

UObject* FPackedMeshBodyInstanceOwner::GetSourceObject() const
{
	return Component;
}

UObject* FPackedMeshBodyInstanceOwner::GetSourceObjectOwner() const
{
	return Component->GetEntity();
}

FTransform FPackedMeshBodyInstanceOwner::GetPhysicsOwnerTransform() const
{
	return Component->GetTransform();
}

ECollisionChannel FPackedMeshBodyInstanceOwner::GetCollisionObjectType() const
{
	return PhysicsState != nullptr ? PhysicsState->GetBodyPrototype().GetObjectType() : ECC_WorldStatic;
}

ECollisionEnabled::Type FPackedMeshBodyInstanceOwner::GetCollisionEnabled() const
{
	return PhysicsState != nullptr ? PhysicsState->GetCollisionEnabled() : ECollisionEnabled::NoCollision;
}

UBodySetup* FPackedMeshBodyInstanceOwner::GetPhysicsBodySetup() const
{
	return PhysicsState != nullptr ? PhysicsState->GetBodySetup() : nullptr;
}

ECollisionResponse FPackedMeshBodyInstanceOwner::GetCollisionResponseToChannel(ECollisionChannel Channel) const
{
	return PhysicsState != nullptr ? PhysicsState->GetBodyPrototype().GetResponseToChannel(Channel) : ECR_Ignore;
}

const FWalkableSlopeOverride& FPackedMeshBodyInstanceOwner::GetWalkableSlopeOverride() const
{
	static const FWalkableSlopeOverride DefaultWalkableSlopeOverride;
	return PhysicsState != nullptr ? PhysicsState->GetBodyPrototype().GetWalkableSlopeOverride() : DefaultWalkableSlopeOverride;
}

Chaos::FPhysicsObject* FPackedMeshBodyInstanceOwner::GetPhysicsObjectById(Chaos::FPhysicsObjectId Id) const
{
	// PhysicsState::GetBodyInstance treats INDEX_NONE as "first live body", which is not a valid answer
	// for an id lookup, so an invalid id must fail rather than resolve to an arbitrary instance.
	if (Id == INDEX_NONE || PhysicsState == nullptr)
	{
		return nullptr;
	}

	// Ids are the instance ordinals handed to InstanceBodyIndex.
	const FBodyInstance* Body = PhysicsState->GetBodyInstance(Id);
	return Body != nullptr && Body->GetPhysicsActor() ? Body->GetPhysicsActor()->GetPhysicsObject() : nullptr;
}

UObject* FPackedMeshBodyInstanceOwner::GetPhysicsOwnerAttachmentRoot() const
{
	return Component;
}

TArray<Chaos::FPhysicsObject*> FPackedMeshBodyInstanceOwner::GetAllPhysicsObjects() const
{
	return PhysicsState != nullptr ? PhysicsState->GetAllPhysicsObjects() : TArray<Chaos::FPhysicsObject*>();
}

FBodyInstance* FPackedMeshBodyInstanceOwner::GetBodyInstance(FName BoneName, bool bGetWelded, int32 Index) const
{
	return PhysicsState != nullptr ? PhysicsState->GetBodyInstance(Index) : nullptr;
}

UPhysicalMaterial* FPackedMeshBodyInstanceOwner::GetPhysicsMaterialOverride() const
{
	return PhysicsState != nullptr ? PhysicsState->GetBodyPrototype().GetPhysMaterialOverride() : nullptr;
}

UMaterialInterface* FPackedMeshBodyInstanceOwner::GetPhysicsMaterialBase() const
{
	return GetMaterial(0);
}

int32 FPackedMeshBodyInstanceOwner::GetNumMaterials() const
{
	return PhysicsState != nullptr ? PhysicsState->GetNumMaterials() : 0;
}

UMaterialInterface* FPackedMeshBodyInstanceOwner::GetMaterial(int32 Index) const
{
	return PhysicsState != nullptr ? PhysicsState->GetMaterial(Index) : nullptr;
}
