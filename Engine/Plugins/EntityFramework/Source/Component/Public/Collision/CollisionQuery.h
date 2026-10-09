// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Component.h"
#include "Chaos/PhysicsObject.h"
#include "RigidPhysicsCoreFwd.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Transform.h"
#include "UObject/Interface.h"

#include "SceneGraph.mesh_hit_data.gen.h"
#include "SceneGraph.mesh_hit_cache.gen.h"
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
	struct mesh_hit_data
	{
		MESH_HIT_DATA_BODY();

	public:
		COMPONENT_API mesh_hit_data();

		// Verse API
		// Unset when the end has no component, or none with an entity yet. Overlap and sweep sources are
		// never unset - MakeSourceMeshHitData anchors those on the simulation entity instead.
		TOptional<TNonNullPtr<verse::entity>> HitEntity;
		TOptional<TNonNullPtr<verse::mesh_component>> HitMeshComponent;
		TOptional<TNonNullPtr<verse::mesh_part>> HitMeshPart;
	};

	// Storage for the shared dummy handed out when SceneGraph.GenerateMeshHits is off. Empty by design: the
	// dummy is a Verse-only field that Verse builds - see mesh_hit_cache in CollisionQuery.native.verse.
	class mesh_hit_cache : public UObject
	{
		MESH_HIT_CACHE_DEF();
	};

	// Identity of one end of a hit - which entity, mesh_component and mesh_part - so the same hit
	// compares equal across frames even though fresh hit values are built each frame. Used by the
	// enter/continue/exit tracking. Keyed on mesh_hit_data because native code cannot read a hit's
	// TargetMeshHit back (mesh_hit is an opaque UObject handle natively), so it keys on what it passed in.
	//
	// A KeyFuncs rather than operator==/GetTypeHash on mesh_hit_data, so nothing general-purpose is
	// implied about equality of that Verse-facing struct and adding a field cannot silently change
	// event behaviour.
	//
	// HitEntity participates because HitMeshComponent is unset for non-mesh ends, which would otherwise
	// all collapse onto one entry. Nothing here prevents a fully unset key, which would collapse the same
	// way; today's producers avoid it by only recording entity-guarded target ends.
	template <typename ValueType>
	struct TMeshHitDataIdentityKeyFuncs : TDefaultMapKeyFuncs<verse::mesh_hit_data, ValueType, false>
	{
		using KeyInitType = typename TDefaultMapKeyFuncs<verse::mesh_hit_data, ValueType, false>::KeyInitType;

		static bool Matches(KeyInitType A, KeyInitType B)
		{
			return GetEntity(A) == GetEntity(B) && GetMeshComponent(A) == GetMeshComponent(B) && GetMeshPart(A) == GetMeshPart(B);
		}

		static uint32 GetKeyHash(KeyInitType Key)
		{
			return HashCombine(HashCombine(PointerHash(GetEntity(Key)), PointerHash(GetMeshComponent(Key))), PointerHash(GetMeshPart(Key)));
		}

	private:
		// All three are optional on mesh_hit_data - unset for an end with no object, no mesh, or no
		// resolvable part - so each reads as null when unset, including on a default-constructed key.
		static const verse::entity* GetEntity(KeyInitType Key)
		{
			return Key.HitEntity.IsSet() ? Key.HitEntity.GetValue().Get() : nullptr;
		}

		static const verse::mesh_component* GetMeshComponent(KeyInitType Key)
		{
			return Key.HitMeshComponent.IsSet() ? Key.HitMeshComponent.GetValue().Get() : nullptr;
		}

		static const verse::mesh_part* GetMeshPart(KeyInitType Key)
		{
			return Key.HitMeshPart.IsSet() ? Key.HitMeshPart.GetValue().Get() : nullptr;
		}
	};

	struct overlap_hit
	{
		OVERLAP_HIT_BODY();

	public:
		COMPONENT_API overlap_hit();

		// Verse API
		TOptional<TNonNullPtr<verse::component>> SourceComponent;
		TNonNullPtr<verse::collision_volume> SourceVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		FVTransform SourceGlobalTransform;
		TNonNullPtr<verse::component> TargetComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TNonNullPtr<verse::collision_element> TargetVolume{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

		// TODO: The Hash and comparison operator are for use in TSet but they only use the
		// component and volume pointers and are not general purpose. Can we specialize just for 
		// our TSet use case? (See rigid_body_component event dispatch)
		friend uint32 GetTypeHash(const overlap_hit& Hit)
		{
			uint32 Hash = 0;
			if (Hit.SourceComponent.IsSet())
			{
				Hash = ::HashCombine(Hash, ::PointerHash(Hit.SourceComponent.GetValue().Get()));
			}
			if (Hit.TargetComponent.IsInitialized())
			{
				Hash = ::HashCombine(Hash, ::PointerHash(Hit.TargetComponent.Get()));
			}
			if (Hit.SourceVolume.IsInitialized())
			{
				Hash = ::HashCombine(Hash, ::PointerHash(Hit.SourceVolume.Get()));
			}
			if (Hit.TargetVolume.IsInitialized())
			{
				Hash = ::HashCombine(Hash, ::PointerHash(Hit.TargetVolume.Get()));
			}
			return Hash;
		}

		friend bool operator==(const overlap_hit& L, const overlap_hit& R)
		{
			return (L.SourceComponent == R.SourceComponent)
				&& (L.SourceVolume == R.SourceVolume)
				&& (L.TargetComponent == R.TargetComponent)
				&& (L.TargetVolume == R.TargetVolume)
				;
		}
	};

	struct sweep_hit
	{
		SWEEP_HIT_BODY();

	public:
		COMPONENT_API sweep_hit();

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
		COMPONENT_API contact_point();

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
		COMPONENT_API collision_volume_pair();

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
		COMPONENT_API collision_hit();

		// Verse API
		TArray<verse::contact_point> ContactPoints;
	};

	// One hit per target mesh_part the result resolves to, each with its own TargetMeshHit; a single
	// hit with the part unset when none applies. See
	// FMeshPartPhysicsAssociation::FindMeshPartsForPhysicsObject for how results with no shape index
	// resolve.
	//
	// Either end may be a component that is not a mesh - an actor-backed entity resolves to its
	// transform_component, and coronado_ball_component and modular_vehicle_component derive from
	// component while dispatching collision events. Those ends name the entity with the mesh unset,
	// which is why mesh_hit's mesh accessors are <decides>. Nothing is returned when the hit target
	// resolves to no component, or to one with no entity yet.
	//
	// SourceComponent feeds SourceMeshHit and the deprecated SourceComponent field. The query converters
	// anchor a null source - bare-volume queries and line traces - on the simulation entity;
	// FromFCollidingData returns nothing instead, its source coming from a physics proxy.
	//
	// SourceMeshPart is supplied only for mesh_part has_collision callbacks; null everywhere else.
	// OutTargetMeshHitData receives one entry per returned hit naming its target, since native code
	// cannot read a hit's TargetMeshHit back.
	COMPONENT_API TArray<overlap_hit, TInlineAllocator<2>> FromFOverlapResult(const FOverlapResult& Hit, component* SourceComponent, mesh_part* SourceMeshPart, const FTransform SourceTransform, ICollisionQueryActorConvertor* QueryConvertor, TArray<mesh_hit_data, TInlineAllocator<2>>* OutTargetMeshHitData = nullptr);
	COMPONENT_API TArray<sweep_hit, TInlineAllocator<2>> FromFHitResult(const FHitResult& Hit, component* SourceComponent, mesh_part* SourceMeshPart, const FTransform SourceStartTransform, ICollisionQueryActorConvertor* QueryConvertor);
	COMPONENT_API TArray<collision_hit, TInlineAllocator<2>> FromFCollidingData(const Chaos::FCollidingData& Hit, bool bSwapOrder, mesh_part* SourceMeshPart = nullptr, TArray<mesh_hit_data, TInlineAllocator<2>>* OutTargetMeshHitData = nullptr);

	// The entity an overlap result names, for callers that want the target but not a hit.
	COMPONENT_API entity* ResolveOverlapTargetEntity(const FOverlapResult& Hit, ICollisionQueryActorConvertor* QueryConvertor);

	// Builds the collision_hit for a collision that has ended. No contact points, by definition. The
	// target comes from the mesh_hit_data recorded on enter, so an exit names the same target its enter
	// did and nothing is read off a component that may since have been destroyed. TargetComponent is
	// passed separately only so the target's liveness can be checked; it is not recoverable from the
	// recorded data for a non-mesh target. Unset when either end is gone, the source has no entity, or
	// the Verse call fails.
	COMPONENT_API TOptional<collision_hit> MakeCollisionExitHit(component* SourceComponent, component* TargetComponent, const mesh_hit_data& TargetMeshHitData, mesh_part* SourceMeshPart = nullptr);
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
