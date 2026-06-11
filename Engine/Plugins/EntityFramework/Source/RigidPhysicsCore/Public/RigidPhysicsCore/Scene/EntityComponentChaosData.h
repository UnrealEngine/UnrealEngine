// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/ChaosUserEntity.h"
#include "Chaos/PhysicsObject.h"

struct FHitResult;
struct FOverlapResult;

namespace verse
{
	class component;
	class entity;
}

class FEntityComponentChaosData : public FChaosUserDefinedEntity
{
public:
	RIGIDPHYSICSCORE_API FEntityComponentChaosData(TNotNull<verse::component*> InAssociatedComponent);

	virtual ~FEntityComponentChaosData() = default;

	TWeakObjectPtr<UObject> GetOwnerObject() override
	{
		return ComponentPtr;
	}

	static verse::component* GetEntityComponent(FChaosUserDefinedEntity* UserDefinedEntity)
	{
		if (UserDefinedEntity && UserDefinedEntity->GetEntityTypeName() == TEXT("FEntityComponentChaosData"))
		{
			return static_cast<FEntityComponentChaosData*>(UserDefinedEntity)->AssociatedComponent;
		}

		return nullptr;
	}

	RIGIDPHYSICSCORE_API static verse::component* GetEntityComponentFromHitResult(const FHitResult& HitResult);
	RIGIDPHYSICSCORE_API static verse::entity* GetEntityFromHitResult(const FHitResult& HitResult);

	RIGIDPHYSICSCORE_API static verse::component* GetEntityComponentFromOverlapResult(const FOverlapResult& OverlapResult);
	RIGIDPHYSICSCORE_API static verse::entity* GetEntityFromOverlapResult(const FOverlapResult& OverlapResult);

	RIGIDPHYSICSCORE_API static verse::component* GetEntityComponentFromPhysicsObject(const TWeakObjectPtr<UObject>& PhysicsObjectOwner, const Chaos::FPhysicsObjectHandle PhysicsObject);
	RIGIDPHYSICSCORE_API static verse::entity* GetEntityFromPhysicsObject(const TWeakObjectPtr<UObject>& PhysicsObjectOwner, const Chaos::FPhysicsObjectHandle PhysicsObject);

	RIGIDPHYSICSCORE_API static verse::component* GetComponentFromPhysicsProxy(const IPhysicsProxyBase* ProxyBase);

	TNotNull<verse::component*> AssociatedComponent;
	TWeakObjectPtr<UObject> ComponentPtr;
};


