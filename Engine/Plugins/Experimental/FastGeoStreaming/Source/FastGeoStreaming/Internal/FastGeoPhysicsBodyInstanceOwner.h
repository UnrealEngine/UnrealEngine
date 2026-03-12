// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/ChaosUserEntity.h"
#include "PhysicsEngine/PhysicsBodyInstanceOwnerInterface.h"

class FFastGeoPrimitiveComponent;
class UFastGeoContainer;

class FFastGeoPhysicsBodyInstanceOwner : public FChaosUserDefinedEntity, public IPhysicsBodyInstanceOwner
{
public:
	FFastGeoPhysicsBodyInstanceOwner();
	virtual ~FFastGeoPhysicsBodyInstanceOwner() = default;

	/** Returns the IPhysicsBodyInstanceOwner based on the provided FChaosUserDefinedEntity */
	static IPhysicsBodyInstanceOwner* GetPhysicsBodyInstanceOwner(FChaosUserDefinedEntity* InUserDefinedEntity);

	//~ Begin FChaosUserDefinedEntity interface
	TWeakObjectPtr<UObject> GetOwnerObject() override;
	//~ End FChaosUserDefinedEntity interface

	//~ Begin IPhysicsBodyInstanceOwner interface
public:
	virtual bool IsStaticPhysics() const override;
	virtual bool IsMultiBodyOverlap() const override;
	virtual UObject* GetSourceObject() const override;
	virtual FTransform GetPhysicsOwnerTransform() const override;
	virtual ECollisionChannel GetCollisionObjectType() const override;
	virtual ECollisionEnabled::Type GetCollisionEnabled() const override;
	virtual ECollisionResponse GetCollisionResponseToChannel(ECollisionChannel Channel) const override;
	virtual Chaos::FPhysicsObject* GetPhysicsObjectById(Chaos::FPhysicsObjectId Id) const override;
	virtual TArray<Chaos::FPhysicsObject*> GetAllPhysicsObjects() const override;
	virtual FBodyInstance* GetBodyInstance(FName BoneName = NAME_None, bool bGetWelded = true, int32 Index = INDEX_NONE) const override;
	virtual UPhysicalMaterial* GetPhysicsMaterialOverride() const override;
	virtual UMaterialInterface* GetPhysicsMaterialBase() const override;
	virtual int32 GetNumMaterials() const override;
	virtual UMaterialInterface* GetMaterial(int32 Index) const override;
	virtual UBodySetup* GetPhysicsBodySetup() const override;
	virtual UObject* GetSourceObjectOwner() const override;
	virtual FTransform GetPhysicsOwnerSocketTransform(FName InSocketName) const override;
	virtual bool IsPhysicsOwnerMovable() const override;
	virtual bool IsPhysicsOwnerSimulatingPhysics() const override;
	virtual FVector GetPhysicsOwnerVelocity() const override;
	virtual UObject* GetPhysicsOwnerAttachmentRoot() const override;
	virtual bool IsPhysicsObjectWorldGeometry() const override;
	virtual bool DoesSocketExistOnPhysicsOwner(FName InSocketName) const override;
	virtual const FWalkableSlopeOverride& GetWalkableSlopeOverride() const override;
	//~ End IPhysicsBodyInstanceOwner interface

private:
	void Uninitialize();
	void Initialize(FFastGeoPrimitiveComponent* InOwner);

	FFastGeoPrimitiveComponent* OwnerComponent;
	TWeakObjectPtr<UFastGeoContainer> OwnerContainer;
	static const FName NAME_FastGeoPhysicsBodyInstanceOwner;

	friend class FFastGeoPrimitiveComponent;
	friend class FFastGeoInstancedStaticMeshComponent;
};