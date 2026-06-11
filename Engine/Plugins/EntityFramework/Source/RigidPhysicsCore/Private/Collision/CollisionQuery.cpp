// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysicsCore/Collision/CollisionQuery.h"

#include "Chaos/ExternalCollisionData.h"
#include "Components/PrimitiveComponent.h"
#include "Component.h"
#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Entity.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "RigidPhysicsCore/Collision/CollisionChannel.h"
#include "RigidPhysicsCore/Collision/CollisionVolume.h"
#include "RigidPhysicsCore/Scene/EntityComponentChaosData.h"

#include "SceneGraph.collision_hit.gen.ipp"
#include "SceneGraph.collision_volume_pair.gen.ipp"
#include "SceneGraph.contact_point.gen.ipp"
#include "SceneGraph.overlap_hit.gen.ipp"
#include "SceneGraph.sweep_hit.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CollisionQuery)

namespace verse
{
	component* GetEntityComponentFromQueryResult(const FActorInstanceHandle& ActorHandle, UPrimitiveComponent* ActorComponent, const TWeakObjectPtr<UObject>& PhysicsObjectOwner, const Chaos::FPhysicsObjectHandle& PhysicsObject, ICollisionQueryActorConvertor* QueryConvertor)
	{
		if (QueryConvertor != nullptr)
		{
			if (component* EntityComp = QueryConvertor->GetEntityComponent(ActorHandle, ActorComponent))
			{
				return EntityComp;
			}
		}
		return FEntityComponentChaosData::GetEntityComponentFromPhysicsObject(PhysicsObjectOwner, PhysicsObject);
	}

	collision_element* GetTargetVolumeFromQueryResult(component* HitComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, int32 ElementIndex, ICollisionElementBuilder* CollisionElementBuilder)
	{
		if (CollisionElementBuilder == nullptr || HitComponent == nullptr)
		{
			return nullptr;
		}
		return CollisionElementBuilder->BuildCollisionElement(HitComponent, PhysicsObject, ElementIndex);
	}

	overlap_hit FromFOverlapResult(const FOverlapResult& Hit, component* SourceComponent, const FTransform SourceTransform, ICollisionQueryActorConvertor* QueryConvertor, ICollisionElementBuilder* CollisionElementBuilder)
	{
		overlap_hit VerseHit;

		if (SourceComponent != nullptr)
		{
			VerseHit.SourceComponent = SourceComponent;
		}
		if (component* HitComponent = GetEntityComponentFromQueryResult(Hit.OverlapObjectHandle, Hit.GetComponent(), Hit.PhysicsObjectOwner, Hit.PhysicsObject, QueryConvertor))
		{
			VerseHit.TargetComponent = HitComponent;

			if (collision_element* TargetElement = GetTargetVolumeFromQueryResult(HitComponent, Hit.PhysicsObject, Hit.GetItemIndex(), CollisionElementBuilder))
			{
				VerseHit.TargetVolume = TargetElement;
			}
		}

		// TODO: when we have verse volumes per collision shape
		//VerseHit.SourceVolume = ...;

		VerseHit.SourceGlobalTransform = VerseSpatialMath::CreateFromFTransform(SourceTransform);

		return VerseHit;
	}

	sweep_hit FromFHitResult(const FHitResult& Hit, component* SourceComponent, const FTransform SourceStartTransform, ICollisionQueryActorConvertor* QueryConvertor, ICollisionElementBuilder* CollisionElementBuilder)
	{
		sweep_hit VerseHit;

		if (SourceComponent != nullptr)
		{
			VerseHit.SourceComponent = SourceComponent;
		}
		if (component* HitComponent = GetEntityComponentFromQueryResult(Hit.HitObjectHandle, Hit.GetComponent(), Hit.PhysicsObjectOwner, Hit.PhysicsObject, QueryConvertor))
		{
			VerseHit.TargetComponent = HitComponent;

			if (collision_element* TargetElement = GetTargetVolumeFromQueryResult(HitComponent, Hit.PhysicsObject, Hit.ElementIndex, CollisionElementBuilder))
			{
				VerseHit.TargetVolume = TargetElement;
			}
		}

		// TODO: when we have verse volumes per collision shape
		//VerseHit.SourceVolume = ...;

		VerseHit.SourceStartGlobalTransform = VerseSpatialMath::CreateFromFTransform(SourceStartTransform);
		VerseHit.SourceHitTranslation = VerseSpatialMath::FromFVector(Hit.Location - SourceStartTransform.GetLocation());
		VerseHit.SourceHitDistance = Hit.Distance;
		VerseHit.ContactPosition = VerseSpatialMath::FromFVector(Hit.ImpactPoint);
		VerseHit.ContactNormal = VerseSpatialMath::FromFVector(Hit.Normal);
		VerseHit.ContactFaceNormal = VerseSpatialMath::FromFVector(Hit.ImpactNormal);

		return VerseHit;
	}

	collision_hit FromFCollidingData(const Chaos::FCollidingData& Hit, const bool bSwapOrder)
	{
		collision_hit VerseHit;

		component* SourceComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(Hit.Proxy1);
		component* TargetComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(Hit.Proxy2);
		if (bSwapOrder)
		{
			Swap(SourceComponent, TargetComponent);
		}

		if (SourceComponent != nullptr)
		{
			VerseHit.CollisionVolumes.SourceComponent = SourceComponent;
		}

		if (TargetComponent != nullptr)
		{
			VerseHit.CollisionVolumes.TargetComponent = TargetComponent;
		}

		// TODO: when we have verse volumes per collision shape
		//VerseHit.CollisionVolumes.SourceVolume = ...;
		//VerseHit.CollisionVolumes.TargetVolume = ...;

		contact_point VerseContact;
		if (!bSwapOrder)
		{
			VerseContact.ContactPosition = VerseSpatialMath::FromFVector(Hit.Location);
			VerseContact.ContactNormal = VerseSpatialMath::FromFVector(Hit.Normal);
			VerseContact.ContactImpulse = VerseSpatialMath::FromFVector(Hit.AccumulatedImpulse);
		}
		else
		{
			VerseContact.ContactPosition = VerseSpatialMath::FromFVector(-Hit.Location);
			VerseContact.ContactNormal = VerseSpatialMath::FromFVector(-Hit.Normal);
			VerseContact.ContactImpulse = VerseSpatialMath::FromFVector(-Hit.AccumulatedImpulse);
		}
		VerseContact.ContactDepth = Hit.PenetrationDepth;
		VerseHit.ContactPoints.Add(VerseContact);

		return VerseHit;
	}
}

namespace verse
{
	overlap_hit::overlap_hit()
	{
	}

	sweep_hit::sweep_hit()
	{
	}

	collision_volume_pair::collision_volume_pair()
	{
	}

	collision_hit::collision_hit()
	{
	}

	contact_point::contact_point()
	{
	}
}
