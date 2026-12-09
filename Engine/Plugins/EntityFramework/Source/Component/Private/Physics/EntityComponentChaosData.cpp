// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Physics/EntityComponentChaosData.h"

#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Entity.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/ClusterUnionPhysicsProxy.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

FEntityComponentChaosData::FEntityComponentChaosData(TNotNull<verse::component*> InAssociatedComponent)
	: FChaosUserDefinedEntity{ TEXT("FEntityComponentChaosData") }
	, AssociatedComponent(InAssociatedComponent)
	, ComponentPtr(InAssociatedComponent)
{
}

verse::component* FEntityComponentChaosData::GetEntityComponentFromHitResult(const FHitResult& HitResult)
{
	return GetEntityComponentFromPhysicsObject(HitResult.PhysicsObjectOwner, HitResult.PhysicsObject);
}

verse::entity* FEntityComponentChaosData::GetEntityFromHitResult(const FHitResult& HitResult)
{
	return GetEntityFromPhysicsObject(HitResult.PhysicsObjectOwner, HitResult.PhysicsObject);
}

verse::component* FEntityComponentChaosData::GetEntityComponentFromOverlapResult(const FOverlapResult& OverlapResult)
{
	return GetEntityComponentFromPhysicsObject(OverlapResult.PhysicsObjectOwner, OverlapResult.PhysicsObject);
}

verse::entity* FEntityComponentChaosData::GetEntityFromOverlapResult(const FOverlapResult& OverlapResult)
{
	return GetEntityFromPhysicsObject(OverlapResult.PhysicsObjectOwner, OverlapResult.PhysicsObject);
}

verse::component* FEntityComponentChaosData::GetEntityComponentFromPhysicsObject(const TWeakObjectPtr<UObject>& PhysicsObjectOwner, const Chaos::FPhysicsObjectHandle PhysicsObject)
{
	if (PhysicsObjectOwner.IsValid() && (PhysicsObject != nullptr))
	{
		return Cast<verse::component>(PhysicsObjectOwner.Get());
	}
	return nullptr;
}

verse::entity* FEntityComponentChaosData::GetEntityFromPhysicsObject(const TWeakObjectPtr<UObject>& PhysicsObjectOwner, const Chaos::FPhysicsObjectHandle PhysicsObject)
{
	if (verse::component* Component = GetEntityComponentFromPhysicsObject(PhysicsObjectOwner, PhysicsObject))
	{
		return Component->GetEntity();
	}
	return nullptr;
}

verse::component* FEntityComponentChaosData::GetComponentFromPhysicsProxy(const IPhysicsProxyBase* ProxyBase)
{
	if (ProxyBase != nullptr && !ProxyBase->GetMarkedDeleted())
	{
		const EPhysicsProxyType CurrentType = ProxyBase->GetType();
		switch(CurrentType)
		{
		case EPhysicsProxyType::SingleParticleProxy:
			{
				const Chaos::FSingleParticlePhysicsProxy* Proxy = static_cast<const Chaos::FSingleParticlePhysicsProxy*>(ProxyBase);
				if (Chaos::FPhysicsObjectHandle PhysicsObject = Proxy->GetPhysicsObject())
				{
					FLockedReadPhysicsObjectExternalInterface PhysicsObjectInterface = FPhysicsObjectExternalInterface::LockRead(PhysicsObject);
					if (FChaosUserDefinedEntity* UserDefinedEntity = PhysicsObjectInterface->GetUserDefinedEntity(PhysicsObject))
					{
						return Cast<verse::component>(UserDefinedEntity->GetOwnerObject());
					}
				}
			}
			break;

		case EPhysicsProxyType::ClusterUnionProxy:
			{
				const Chaos::FClusterUnionPhysicsProxy* Proxy = static_cast<const Chaos::FClusterUnionPhysicsProxy*>(ProxyBase);
				if (Chaos::FPhysicsObjectHandle PhysicsObject = Proxy->GetPhysicsObjectHandle())
				{
					FLockedReadPhysicsObjectExternalInterface PhysicsObjectInterface = FPhysicsObjectExternalInterface::LockRead(PhysicsObject);
					if (FChaosUserDefinedEntity* UserDefinedEntity = PhysicsObjectInterface->GetUserDefinedEntity(PhysicsObject))
					{
						return Cast<verse::component>(UserDefinedEntity->GetOwnerObject());
					}
				}
			}
			break;
		}
	}
	return nullptr;
}

