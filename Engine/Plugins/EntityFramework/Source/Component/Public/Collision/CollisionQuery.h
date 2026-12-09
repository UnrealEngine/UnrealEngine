// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Component.h"
#include "Chaos/PhysicsObject.h"
#include "RigidPhysicsCoreFwd.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Transform.h"
#include "UObject/Interface.h"
#include "UObject/ObjectKey.h"
#include "MeshPartHandle.h"

#include "SceneGraph.collision_hit.gen.h"
#include "SceneGraph.collision_volume_pair.gen.h"
#include "SceneGraph.contact_point.gen.h"
#include "SceneGraph.overlap_hit.gen.h"
#include "SceneGraph.sweep_hit.gen.h"

#include "CollisionQuery.generated.h"

class AActor;
class IPhysicsProxyBase;
class UActorEntitySubsystem;
class UPrimitiveComponent;
class USceneComponent;

struct FActorInstanceHandle;

namespace Chaos
{
	struct FCollidingData;
}

namespace verse
{
	class FVersePhysicsScene;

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

	// Identity of the far body of a collision across frames, by object identity so a destroyed target still
	// matches its entry: what the hit reports, the component owning the body (a welded child's own
	// component, which the reported Verse component cannot tell from its parent's), and for an actor body
	// its proxy, since one primitive component owns a body per instance or bone. The proxy is an opaque id
	// here and is never dereferenced; it is null for a Verse body.
	// TODO: Multi-body actors are not supported yet. Each body is tracked on its own, so several bodies of
	// one actor mapped to one entity give enters with identical handles and an exit when the first body
	// leaves. Key on the reported object plus handle and keep the set of bodies behind it.
	struct FCollisionTargetId
	{
		TObjectKey<UObject> Object;
		TObjectKey<UObject> BodyOwner;
		const IPhysicsProxyBase* BodyProxy = nullptr;

		friend bool operator==(const FCollisionTargetId& L, const FCollisionTargetId& R)
		{
			return (L.Object == R.Object) && (L.BodyOwner == R.BodyOwner) && (L.BodyProxy == R.BodyProxy);
		}

		friend uint32 GetTypeHash(const FCollisionTargetId& Id)
		{
			return HashCombine(HashCombine(GetTypeHash(Id.Object), GetTypeHash(Id.BodyOwner)), PointerHash(Id.BodyProxy));
		}
	};

	// The far end of a physics-engine collision, resolved from its proxy for this frame. A Verse body sets
	// Component. An actor body sets PrimitiveComponent, and Component too when the query convertor maps the
	// actor to an entity. Neither is set for a body nothing here can name.
	struct FCollisionTarget
	{
		component* Component = nullptr;
		UPrimitiveComponent* PrimitiveComponent = nullptr;

		// The actor body's proxy, for identity only. Null for a Verse body.
		const IPhysicsProxyBase* BodyProxy = nullptr;

		bool IsSet() const
		{
			return (Component != nullptr) || (PrimitiveComponent != nullptr);
		}

		// What the hit reports.
		COMPONENT_API UObject* GetReportedObject() const;

		// The component owning the body: the primitive component for an actor, else the Verse component.
		COMPONENT_API UObject* GetBodyOwner() const;

		// What tracking is keyed on.
		COMPONENT_API FCollisionTargetId GetId() const;
	};

	// Resolves the far end of a collision. A body the Verse scene owns resolves to its component; any other
	// body to the primitive component owning the body the engine scene maps its proxy and shape to, which
	// for a welded or instanced body is the child or instance that was hit.
	COMPONENT_API FCollisionTarget ResolveCollisionTarget(const FVersePhysicsScene& PhysicsScene, const IPhysicsProxyBase* TargetProxy, int32 TargetShapeIndex);

	// True while the component's body is in the scene and asleep. False for a component without a body.
	COMPONENT_API bool IsComponentBodySleeping(component* Component);

	// Same for the far body of a collision, which may be an actor's. False once the body is gone.
	COMPONENT_API bool IsCollisionTargetBodySleeping(const FVersePhysicsScene& PhysicsScene, const IPhysicsProxyBase* TargetProxy);

	// Whether the far body of a tracked collision is still the target recorded for it: the recorded objects
	// are alive, and the body's owner still owns or is welded to the proxy. False once the body is gone, a
	// welded child was unwelded, or the proxy address now belongs to another body. Neither check
	// dereferences a proxy the registries do not know.
	COMPONENT_API bool IsCollisionTargetUnchanged(const FVersePhysicsScene& PhysicsScene, const IPhysicsProxyBase* TargetProxy, const FCollisionTargetId& RecordedTarget);

	// Keys a tracked collision on its far body plus what the hit reports for it. Two actors with no entity
	// both report an all-unset handle, so the handle alone could not tell them apart.
	struct FCollisionTargetKey
	{
		FCollisionTargetId Target;
		mesh_part_handle_data TargetMeshPartHandleData;

		friend bool operator==(const FCollisionTargetKey& L, const FCollisionTargetKey& R)
		{
			return (L.Target == R.Target) && MeshPartHandleDataIdentityEquals(L.TargetMeshPartHandleData, R.TargetMeshPartHandleData);
		}

		friend uint32 GetTypeHash(const FCollisionTargetKey& Key)
		{
			return HashCombine(GetTypeHash(Key.Target), GetMeshPartHandleDataIdentityHash(Key.TargetMeshPartHandleData));
		}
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
	// Target is the resolved far end; an actor target with no entity yields one hit whose target handle is
	// all unset. Nothing is returned for an unset target or a source with no entity.
	COMPONENT_API TArray<collision_hit, TInlineAllocator<2>> FromFCollidingData(
		const Chaos::FCollidingData& Hit,
		bool bSwapOrder,
		const FCollisionTarget& Target,
		const FHitPlaceholders& Placeholders,
		mesh_part* SourceMeshPart = nullptr,
		TArray<mesh_part_handle_data, TInlineAllocator<2>>* OutTargetMeshPartHandleData = nullptr);

	// The entity an overlap result names, for callers that want the target but not a hit.
	COMPONENT_API entity* ResolveOverlapTargetEntity(const FOverlapResult& Hit, ICollisionQueryActorConvertor* QueryConvertor);

	// Builds the collision_hit for an ended collision from the target recorded on enter. An entity target
	// and everything its handle names must still be alive; an actor target with no entity is reported even
	// once destroyed, since the hit names nothing of it. Unset when a check or the Verse call fails.
	COMPONENT_API TOptional<collision_hit> MakeCollisionExitHit(
		component* SourceComponent,
		const FCollisionTargetKey& Target,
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
