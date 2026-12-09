// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	COMPONENT_API FEntityComponentChaosData(TNotNull<verse::component*> InAssociatedComponent);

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

	COMPONENT_API static verse::component* GetEntityComponentFromHitResult(const FHitResult& HitResult);
	COMPONENT_API static verse::entity* GetEntityFromHitResult(const FHitResult& HitResult);

	COMPONENT_API static verse::component* GetEntityComponentFromOverlapResult(const FOverlapResult& OverlapResult);
	COMPONENT_API static verse::entity* GetEntityFromOverlapResult(const FOverlapResult& OverlapResult);

	COMPONENT_API static verse::component* GetEntityComponentFromPhysicsObject(const TWeakObjectPtr<UObject>& PhysicsObjectOwner, const Chaos::FPhysicsObjectHandle PhysicsObject);
	COMPONENT_API static verse::entity* GetEntityFromPhysicsObject(const TWeakObjectPtr<UObject>& PhysicsObjectOwner, const Chaos::FPhysicsObjectHandle PhysicsObject);

	COMPONENT_API static verse::component* GetComponentFromPhysicsProxy(const IPhysicsProxyBase* ProxyBase);

	TNotNull<verse::component*> AssociatedComponent;
	TWeakObjectPtr<UObject> ComponentPtr;
};


