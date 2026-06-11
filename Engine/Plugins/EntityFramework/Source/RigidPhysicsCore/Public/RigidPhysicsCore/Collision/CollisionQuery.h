// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Component.h"
#include "Chaos/PhysicsObject.h"
#include "RigidPhysicsCore/RigidPhysicsCoreFwd.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Transform.h"
#include "UObject/Interface.h"

#include "SceneGraph.collision_hit.gen.h"
#include "SceneGraph.collision_volume_pair.gen.h"
#include "SceneGraph.contact_point.gen.h"
#include "SceneGraph.overlap_hit.gen.h"
#include "SceneGraph.sweep_hit.gen.h"

#include "CollisionQuery.generated.h"

class AActor;
class UActorEntitySubsystem;
class USceneComponent;

struct FActorInstanceHandle;

namespace Chaos
{
	struct FCollidingData;
}

namespace verse
{
	struct overlap_hit
	{
		OVERLAP_HIT_BODY();

	public:
		RIGIDPHYSICSCORE_API overlap_hit();

		// Verse API
		TOptional<TNonNullPtr<verse::component>> SourceComponent;
		TNonNullPtr<verse::collision_volume> SourceVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		FVTransform SourceGlobalTransform;
		TNonNullPtr<verse::component> TargetComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TNonNullPtr<verse::collision_element> TargetVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

	struct sweep_hit
	{
		SWEEP_HIT_BODY();

	public:
		RIGIDPHYSICSCORE_API sweep_hit();

		// Verse API
		TOptional<TNonNullPtr<verse::component>> SourceComponent;
		TNonNullPtr<verse::collision_volume> SourceVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		FVTransform SourceStartGlobalTransform;
		FVVector3 SourceHitTranslation;
		double SourceHitDistance = 0.0;
		TNonNullPtr<verse::component> TargetComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TNonNullPtr<verse::collision_element> TargetVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		FVVector3 ContactPosition;
		FVVector3 ContactNormal;
		FVVector3 ContactFaceNormal;
	};

	struct contact_point
	{
		CONTACT_POINT_BODY();

	public:
		RIGIDPHYSICSCORE_API contact_point();

		// Verse API
		FVVector3 ContactPosition;
		FVVector3 ContactNormal;
		FVVector3 ContactImpulse;
		double ContactDepth = 0.0;
	};


	struct collision_volume_pair
	{
		COLLISION_VOLUME_PAIR_BODY();

	public:
		RIGIDPHYSICSCORE_API collision_volume_pair();

		// Verse API
		TNonNullPtr<verse::component> SourceComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TNonNullPtr<verse::collision_element> SourceVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TNonNullPtr<verse::component> TargetComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TNonNullPtr<verse::collision_element> TargetVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

	struct collision_hit
	{
		COLLISION_HIT_BODY();

	public:
		RIGIDPHYSICSCORE_API collision_hit();

		// Verse API
		verse::collision_volume_pair CollisionVolumes;
		TArray<verse::contact_point> ContactPoints;
	};

	// TODO: The Hash and comparison operator are for use in TSet but they only use the
	// component and volume pointers and are not general purpose. Can we specialize just for 
	// our TSet use case? (See rigid_body_component event dispatch)
	inline uint32 GetTypeHash(const overlap_hit& Hit)
	{
		uint32 Hash = 0;
		if (Hit.SourceComponent.IsSet())
		{
			Hash = HashCombine(Hash, PointerHash(Hit.SourceComponent.GetValue().Get()));
		}
		if (Hit.TargetComponent.IsInitialized())
		{
			Hash = HashCombine(Hash, PointerHash(Hit.TargetComponent.Get()));
		}
		if (Hit.SourceVolume.IsInitialized())
		{
			Hash = HashCombine(Hash, PointerHash(Hit.SourceVolume.Get()));
		}
		if (Hit.TargetVolume.IsInitialized())
		{
			Hash = HashCombine(Hash, PointerHash(Hit.TargetVolume.Get()));
		}
		return Hash;
	}

	inline bool operator==(const overlap_hit& L, const overlap_hit& R)
	{
		return (L.SourceComponent == R.SourceComponent)
			&& (L.SourceVolume == R.SourceVolume)
			&& (L.TargetComponent == R.TargetComponent)
			&& (L.TargetVolume == R.TargetVolume)
			;
	}

	RIGIDPHYSICSCORE_API overlap_hit FromFOverlapResult(const FOverlapResult& Hit, component* SourceComponent, const FTransform SourceTransform, ICollisionQueryActorConvertor* QueryConvertor, ICollisionElementBuilder* CollisionElementBuilder = nullptr);
	RIGIDPHYSICSCORE_API sweep_hit FromFHitResult(const FHitResult& Hit, component* SourceComponent, const FTransform SourceStartTransform, ICollisionQueryActorConvertor* QueryConvertor, ICollisionElementBuilder* CollisionElementBuilder = nullptr);
	RIGIDPHYSICSCORE_API collision_hit FromFCollidingData(const Chaos::FCollidingData& Hit, bool bSwapOrder);
}

// To be injected into the physics scene and passed to the query methods to facilitate
// conversion from Actors and ActorComponents to Entities and EntityComponents.
// Implemented using the ActoreEntitySubsystem which sits at a higher level that this module.
UINTERFACE(MinimalAPI)
class UCollisionQueryActorConvertor : public UInterface
{
	GENERATED_BODY()
};

class ICollisionQueryActorConvertor
{
	GENERATED_BODY()

public:
	virtual verse::component* GetEntityComponent(const FActorInstanceHandle& ActorHandle, USceneComponent* ActorComponent) = 0;
};

// Builds the verse::collision_element that describes which sub-volume of a hit component was struck
// (e.g., a mesh_part within a mesh_component). Lives separately from ICollisionQueryActorConvertor
// so the Component module can supply this independently of whether the actor<->entity bridge
// (ActorEntitySubsystem) is active.
UINTERFACE(MinimalAPI)
class UCollisionElementBuilder : public UInterface
{
	GENERATED_BODY()
};

class ICollisionElementBuilder
{
	GENERATED_BODY()

public:
	virtual verse::collision_element* BuildCollisionElement(verse::component* HitComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, int32 ElementIndex) = 0;
};
