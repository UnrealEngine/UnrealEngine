// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Component.h"
#include "Chaos/PhysicsObject.h"
#include "RigidPhysicsCoreFwd.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Transform.h"
#include "UObject/Interface.h"
#include "MeshPartHandle.h"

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
		// Deliberately ignores the mesh_part handles, to match operator==. Reading them needs a call into
		// Verse, which is blocked while Verse types are linked at startup.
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

	// Shared objects the hit converters hand to Verse. FVersePhysicsScene::GetHitPlaceholders supplies
	// them from physics_scene_component, which builds them up front, so the converters never create
	// anything while a query runs.
	struct FHitPlaceholders
	{
		// Stands in for the deprecated SourceVolume and TargetVolume. Must not be null.
		collision_volume_internal* DummyVolume = nullptr;

		// Holds the dummy handle that every hit shares while SceneGraph.GenerateMeshHits is off.
		// May be null, in which case each hit builds its own handles.
		mesh_part_cache* MeshPartCache = nullptr;
	};

	// One hit per resolved target mesh_part, or one with the part unset. Either end may be a non-mesh
	// component, so its mesh fields are unset. Nothing is returned for a target with no component or entity.
	// A null source is anchored on the simulation entity (FromFCollidingData returns nothing instead).
	// SourceMeshPart is only set for mesh_part has_collision callbacks. OutTargetMeshPartHandleData gets
	// each hit's target, since native code can't read it back off the hit.
	COMPONENT_API TArray<overlap_hit, TInlineAllocator<2>> FromFOverlapResult(
		const FOverlapResult& Hit,
		component* SourceComponent,
		mesh_part* SourceMeshPart,
		const FTransform SourceTransform,
		ICollisionQueryActorConvertor* QueryConvertor,
		const FHitPlaceholders& Placeholders,
		TArray<mesh_part_handle_data, TInlineAllocator<2>>* OutTargetMeshPartHandleData = nullptr);
	COMPONENT_API TArray<sweep_hit, TInlineAllocator<2>> FromFHitResult(
		const FHitResult& Hit,
		component* SourceComponent,
		mesh_part* SourceMeshPart,
		const FTransform SourceStartTransform,
		ICollisionQueryActorConvertor* QueryConvertor,
		const FHitPlaceholders& Placeholders);
	COMPONENT_API TArray<collision_hit, TInlineAllocator<2>> FromFCollidingData(
		const Chaos::FCollidingData& Hit,
		bool bSwapOrder,
		const FHitPlaceholders& Placeholders,
		mesh_part* SourceMeshPart = nullptr,
		TArray<mesh_part_handle_data, TInlineAllocator<2>>* OutTargetMeshPartHandleData = nullptr);

	// The entity an overlap result names, for callers that want the target but not a hit.
	COMPONENT_API entity* ResolveOverlapTargetEntity(const FOverlapResult& Hit, ICollisionQueryActorConvertor* QueryConvertor);

	// Builds the collision_hit for an ended collision from the target data recorded on enter.
	// TargetComponent is only used for a liveness check. Unset when either end is gone or the Verse call fails.
	COMPONENT_API TOptional<collision_hit> MakeCollisionExitHit(
		component* SourceComponent,
		component* TargetComponent,
		const mesh_part_handle_data& TargetMeshPartHandleData,
		const FHitPlaceholders& Placeholders,
		mesh_part* SourceMeshPart = nullptr);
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
