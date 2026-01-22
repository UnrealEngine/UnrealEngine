// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoPhysicsBodyInstanceOwner.h"
#include "FastGeoPrimitiveComponent.h"
#include "FastGeoContainer.h"

const FName FFastGeoPhysicsBodyInstanceOwner::NAME_FastGeoPhysicsBodyInstanceOwner = TEXT("FastGeoPhysicsBodyInstanceOwner");

FFastGeoPhysicsBodyInstanceOwner::FFastGeoPhysicsBodyInstanceOwner()
	: FChaosUserDefinedEntity(FFastGeoPhysicsBodyInstanceOwner::NAME_FastGeoPhysicsBodyInstanceOwner)
	, OwnerComponent(nullptr)
{
}

void FFastGeoPhysicsBodyInstanceOwner::Uninitialize()
{
	Initialize(nullptr);
}

void FFastGeoPhysicsBodyInstanceOwner::Initialize(FFastGeoPrimitiveComponent* InOwnerComponent)
{
	OwnerComponent = InOwnerComponent;
	UFastGeoContainer* NewContainer = OwnerComponent ? OwnerComponent->GetOwnerContainer() : nullptr;
	check(!OwnerComponent || NewContainer);
	check(OwnerContainer.IsExplicitlyNull() || !NewContainer || OwnerContainer == NewContainer);
	OwnerContainer = NewContainer;
}

TWeakObjectPtr<UObject> FFastGeoPhysicsBodyInstanceOwner::GetOwnerObject()
{
	return OwnerContainer;
}

IPhysicsBodyInstanceOwner* FFastGeoPhysicsBodyInstanceOwner::GetPhysicsBodyInstanceOwner(FChaosUserDefinedEntity* InUserDefinedEntity)
{
	if (InUserDefinedEntity && InUserDefinedEntity->GetEntityTypeName() == NAME_FastGeoPhysicsBodyInstanceOwner)
	{
		FFastGeoPhysicsBodyInstanceOwner* FastGeoPhysicsBodyInstanceOwner = static_cast<FFastGeoPhysicsBodyInstanceOwner*>(InUserDefinedEntity);
		check(FastGeoPhysicsBodyInstanceOwner->GetOwnerObject().IsValid());
		return FastGeoPhysicsBodyInstanceOwner;
	}
	return nullptr;
}

bool FFastGeoPhysicsBodyInstanceOwner::IsStaticPhysics() const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->IsStaticPhysics();
}

UObject* FFastGeoPhysicsBodyInstanceOwner::GetSourceObject() const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetSourceObject();
}

FTransform FFastGeoPhysicsBodyInstanceOwner::GetTransform() const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetComponentTransform();
}

ECollisionChannel FFastGeoPhysicsBodyInstanceOwner::GetCollisionObjectType() const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetCollisionObjectType();
}

ECollisionEnabled::Type FFastGeoPhysicsBodyInstanceOwner::GetCollisionEnabled() const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetCollisionEnabled();
}

ECollisionResponse FFastGeoPhysicsBodyInstanceOwner::GetCollisionResponseToChannel(ECollisionChannel Channel) const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetCollisionResponseToChannel(Channel);
}

UPhysicalMaterial* FFastGeoPhysicsBodyInstanceOwner::GetSimplePhysicalMaterial(const TWeakObjectPtr<UBodySetup>& InBodySetup) const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetSimplePhysicalMaterial(InBodySetup);
}

void FFastGeoPhysicsBodyInstanceOwner::GetComplexPhysicalMaterials(TArray<UPhysicalMaterial*>& OutPhysMaterials, TArray<FPhysicalMaterialMaskParams>* OutPhysMaterialMasks) const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetComplexPhysicalMaterials(OutPhysMaterials, OutPhysMaterialMasks);
}

Chaos::FPhysicsObject* FFastGeoPhysicsBodyInstanceOwner::GetPhysicsObjectById(Chaos::FPhysicsObjectId Id) const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetPhysicsObjectById(Id);
}

TArray<Chaos::FPhysicsObject*> FFastGeoPhysicsBodyInstanceOwner::GetAllPhysicsObjects() const
{
	check(OwnerContainer.IsValid());
	return OwnerComponent->GetAllPhysicsObjects();
}