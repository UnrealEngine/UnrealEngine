// Copyright Epic Games, Inc. All Rights Reserved.
#include "Collision/CollisionQuery.h"

#include "Chaos/ExternalCollisionData.h"
#include "Components/PrimitiveComponent.h"
#include "Component.h"
#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Entity.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Collision/CollisionChannel.h"
#include "Collision/CollisionVolume.h"
#include "Physics/EntityComponentChaosData.h"
#include "MeshPart.h"
#include "MeshEntityComponent.h"
#include "MeshPartPhysicsAssociation.h"
#include "SimulationEntity.h"

// Declares the verse::SceneGraph functions implemented at the bottom of this file, with the module
// API macro. Without it the definitions are seen first and conflict with the generated declaration
// (C2375, different linkage) once this file shares a unity blob with anything that includes it.
#include "Component.gen.h"

#include "SceneGraph.mesh_hit_data.gen.ipp"
#include "SceneGraph.mesh_hit_cache.gen.ipp"
#include "SceneGraph.collision_hit.gen.ipp"
#include "SceneGraph.collision_volume_pair.gen.ipp"
#include "SceneGraph.contact_point.gen.ipp"
#include "SceneGraph.overlap_hit.gen.ipp"
#include "SceneGraph.sweep_hit.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CollisionQuery)

DEFINE_LOG_CATEGORY_STATIC(LogVerseCollision, Log, All);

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

	// The placeholder every hit's deprecated SourceVolume/TargetVolume points at. Shared because these
	// are UObjects and the converters run per query result and per contact; volume contents never
	// shipped. Verse cannot hold a module-scope instance to share instead - constructing the class
	// transacts, which module scope disallows (Script Error 3512) - so it comes from here.
	//
	// The scene and the dispatcher overwrite it with their own pooled volumes afterwards; it survives
	// only on the has_collision paths, which is safe because collision_hit has no equality and the
	// overlap tracking keys on mesh_hit_data.
	//
	// Rooted and never released. A TStrongObjectPtr in a function-local static would unroot during
	// static destruction, after the UObject system has gone. Game thread only, as every caller is.
	static collision_volume_internal* GetSharedDummyVolume()
	{
		check(IsInGameThread());

		static collision_volume_internal* DummyVolume = nullptr;
		if (!IsValid(DummyVolume))
		{
			DummyVolume = NewObject<collision_volume_internal>();
			DummyVolume->AddToRoot();
		}
		return DummyVolume;
	}

	bool bGenerateMeshHits = true;
	FAutoConsoleVariableRef CVarGenerateMeshHits(
		TEXT("SceneGraph.GenerateMeshHits"),
		bGenerateMeshHits,
		TEXT("When false, hits share one dummy mesh_hit instead of allocating a pair per hit. mesh_hit "
			 "is a UObject today and the converters run per query result and per contact, so the pair "
			 "is measurable on collision-heavy content that never reads the fields. Interim escape "
			 "hatch until Verse classes are VCells and instantiation is cheap."));

	// A <native> class needs its interop in exactly one TU, unlike the structs above. Mirrors
	// COLLISION_VOLUME_INTERNAL_IMPL in CollisionVolume.cpp.
	MESH_HIT_CACHE_IMPL();

	// Unset means "build real hits"; set hands the factories the shared dummy. Pure storage - Verse builds
	// and owns the dummy - so nothing here goes stale and there is no teardown hook. Lazily created, not at
	// startup: the Verse class its `var` needs does not exist yet at module-init. Rooted, game thread only.
	static mesh_hit_cache* SharedMeshHitCache = nullptr;

	static TOptional<TNonNullPtr<mesh_hit_cache>> GetSharedMeshHitCache()
	{
		check(IsInGameThread());

		if (bGenerateMeshHits)
		{
			return {};
		}

		if (!IsValid(SharedMeshHitCache))
		{
			SharedMeshHitCache = NewObject<mesh_hit_cache>();
			SharedMeshHitCache->AddToRoot();
		}
		return TNonNullPtr<mesh_hit_cache>(SharedMeshHitCache);
	}

	// Resolves the target mesh_parts that a single query result should produce hits for. Returns
	// empty when no part applies, in which case the caller emits one hit with the target mesh_part
	// unset. ShapeIndex may be INDEX_NONE when the query did not report which shape was involved;
	// FindMeshPartsFor* handles that by naming only parts that claim the whole body.
	//
	// TODO: overlap queries should be reporting the overlapped shape but currently do not, so
	// FromFOverlapResult always lands in the INDEX_NONE case. FOverlapResult has no shape-index
	// field at all: ConvertQueryOverlap in Engine/Private/Collision/CollisionConversions.cpp fills
	// ItemIndex with an instanced-static-mesh body index, a physics object id, or a geometry
	// collection item index, never the overlapped shape. Sweeps do this correctly via
	// FHitResult::ElementIndex. Fixing it means carrying a shape index on FOverlapResult and
	// populating it in that conversion, after which overlaps will resolve target mesh_parts as
	// precisely as sweeps already do.
	static TSet<TNonNullPtr<mesh_part>> ResolveTargetMeshParts(mesh_component* HitMeshComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, int32 ShapeIndex)
	{
		if (HitMeshComponent == nullptr)
		{
			return {};
		}
		return FMeshPartPhysicsAssociation::FindMeshPartsForPhysicsObject(HitMeshComponent, PhysicsObject, ShapeIndex);
	}

	// Same, for physics-engine collisions, which identify the body by proxy rather than by handle.
	static TSet<TNonNullPtr<mesh_part>> ResolveTargetMeshPartsForBody(mesh_component* HitMeshComponent, int32 ShapeIndex)
	{
		if (HitMeshComponent == nullptr)
		{
			return {};
		}
		return FMeshPartPhysicsAssociation::FindMeshPartsForBody(HitMeshComponent, HitMeshComponent->GetVerseRigidBody(), ShapeIndex);
	}

	// Builds the mesh_hit_data for one end of a hit. The end need not be a mesh - see the note on the
	// converters in CollisionQuery.h - in which case the entity is reported with the mesh fields unset.
	// All fields stay unset when the entity does not resolve, so the mesh never travels without it.
	static mesh_hit_data MakeMeshHitData(component* Component, mesh_part* MeshPart)
	{
		mesh_hit_data OutMeshHitData;

		entity* HitEntity = Component ? Component->GetEntity() : nullptr;
		if (HitEntity == nullptr)
		{
			// Everything stays unset: the mesh fields would name a component whose entity did not
			// resolve, which callers substituting an entity would then carry alongside a different one.
			return OutMeshHitData;
		}

		mesh_component* MeshComponent = Cast<mesh_component>(Component);
		OutMeshHitData.HitEntity = TNonNullPtr<entity>(HitEntity);
		OutMeshHitData.HitMeshComponent = (MeshComponent != nullptr) ? TOptional<TNonNullPtr<mesh_component>>(MeshComponent) : TOptional<TNonNullPtr<mesh_component>>();
		// A mesh_part only means anything alongside its mesh_component.
		OutMeshHitData.HitMeshPart = ((MeshComponent != nullptr) && (MeshPart != nullptr)) ? TOptional<TNonNullPtr<mesh_part>>(MeshPart) : TOptional<TNonNullPtr<mesh_part>>();
		return OutMeshHitData;
	}

	// Builds the source mesh_hit_data and the deprecated SourceComponent together, so the two can never
	// name different sources.
	static mesh_hit_data MakeSourceMeshHitData(component* SourceComponent, mesh_part* SourceMeshPart, TNonNullPtr<entity> TargetEntity, TOptional<TNonNullPtr<component>>& OutVerseSourceComponent)
	{
		mesh_hit_data OutMeshHitData = MakeMeshHitData(SourceComponent, SourceMeshPart);

		if (OutMeshHitData.HitEntity.IsSet())
		{
			OutVerseSourceComponent = SourceComponent;
			return OutMeshHitData;
		}

		OutVerseSourceComponent.Reset();

		OutMeshHitData.HitEntity = TargetEntity;
		if (simulation_entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(TargetEntity.Get()))
		{
			OutMeshHitData.HitEntity = SimulationEntity;
		}
		return OutMeshHitData;
	}

	// Resolves the target of a hit to its entity, and to its mesh_component when it has one.
	// OutHitMeshComponent is left null for a target that is not a mesh, which is a supported case -
	// see MakeMeshHitData. Returns false only when there is no scenegraph target at all to report a
	// hit for.
	static bool TryResolveHitTarget(component* HitComponent, mesh_component*& OutHitMeshComponent, TNonNullPtr<entity>& OutTargetEntity)
	{
		if (HitComponent == nullptr)
		{
			// Not a scenegraph object. Callers discarded these hits anyway.
			return false;
		}

		entity* TargetEntity = HitComponent->GetEntity();
		if (TargetEntity == nullptr)
		{
			UE_LOGF(LogVerseCollision, Verbose, "Hit target '%ls' has no entity yet", *HitComponent->GetName());
			return false;
		}

		OutHitMeshComponent = Cast<mesh_component>(HitComponent);
		OutTargetEntity = TargetEntity;
		return true;
	}

	entity* ResolveOverlapTargetEntity(const FOverlapResult& Hit, ICollisionQueryActorConvertor* QueryConvertor)
	{
		component* HitComponent = GetEntityComponentFromQueryResult(Hit.OverlapObjectHandle, Hit.GetComponent(), Hit.PhysicsObjectOwner, Hit.PhysicsObject, QueryConvertor);

		// Goes through TryResolveHitTarget rather than repeating its checks, so this cannot drift from
		// what FromFOverlapResult accepts.
		mesh_component* HitMeshComponent = nullptr;
		TNonNullPtr<entity> TargetEntity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		if (!TryResolveHitTarget(HitComponent, HitMeshComponent, TargetEntity))
		{
			return nullptr;
		}
		return TargetEntity;
	}

	TArray<overlap_hit, TInlineAllocator<2>> FromFOverlapResult(const FOverlapResult& Hit, component* SourceComponent, mesh_part* SourceMeshPart, const FTransform SourceTransform, ICollisionQueryActorConvertor* QueryConvertor, TArray<mesh_hit_data, TInlineAllocator<2>>* OutTargetMeshHitData)
	{
		TArray<overlap_hit, TInlineAllocator<2>> OutHits;

		component* HitComponent = GetEntityComponentFromQueryResult(Hit.OverlapObjectHandle, Hit.GetComponent(), Hit.PhysicsObjectOwner, Hit.PhysicsObject, QueryConvertor);

		mesh_component* HitMeshComponent = nullptr;
		TNonNullPtr<entity> TargetEntity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		if (!TryResolveHitTarget(HitComponent, HitMeshComponent, TargetEntity))
		{
			return OutHits;
		}

		// Deprecated query-input values. Identical on every emitted hit, so computed once here.
		const FVTransform VerseSourceGlobalTransform = VerseSpatialMath::CreateFromFTransform(SourceTransform);

		// SourceComponent is null for queries originating from a bare collision_volume (OverlapShape),
		// which have no source object. The deprecated SourceComponent is produced alongside the
		// mesh_hit so the two always agree - see MakeSourceMeshHitData.
		TOptional<TNonNullPtr<component>> VerseSourceComponent;
		const mesh_hit_data SourceMeshHitData = MakeSourceMeshHitData(SourceComponent, SourceMeshPart, TargetEntity, VerseSourceComponent);

		// INDEX_NONE rather than Hit.GetItemIndex(): an item index is never a shape index, so passing
		// it would imply a meaning it does not have. It is INDEX_NONE here in any case - the accessor
		// returns the field only when the body owner reports IsMultiBodyOverlap, and
		// verse::rigid_body's is always false - but relying on that silently would break if the item
		// index ever started carrying something else. See the TODO on ResolveTargetMeshParts for what
		// to pass once overlaps report the shape they hit.
		const TSet<TNonNullPtr<mesh_part>> TargetMeshParts = ResolveTargetMeshParts(HitMeshComponent, Hit.PhysicsObject, INDEX_NONE);

		// One hit per target mesh_part, or a single part-less hit when the part is unknown.
		const int32 NumHits = FMath::Max(TargetMeshParts.Num(), 1);
		OutHits.Reserve(NumHits);

		auto EmitHit = [&OutHits, &SourceMeshHitData, &VerseSourceComponent, &VerseSourceGlobalTransform, HitComponent, OutTargetMeshHitData](mesh_part* TargetMeshPart)
		{
			// Built from HitComponent rather than the mesh, so a non-mesh target still reports its
			// entity with the mesh left unset.
			mesh_hit_data TargetMeshHitData = MakeMeshHitData(HitComponent, TargetMeshPart);

			overlap_hit& VerseHit = OutHits.AddDefaulted_GetRef();

			// Populates the new mesh_hit pair and the deprecated fields together, so both remain
			// valid. SourceVolume/TargetVolume are left as the placeholder volumes it supplies:
			// volume contents never shipped, and the mesh_parts a hit refers to now travel in the
			// mesh_hit pair.
			if (SceneGraph::MakeOverlapHit(FExecutionContext::GetActiveContext(), SourceMeshHitData, TargetMeshHitData, VerseSourceComponent, HitComponent, VerseSourceGlobalTransform, GetSharedDummyVolume(), GetSharedDummyVolume(), GetSharedMeshHitCache(), VerseHit) != EVerseNativeCallResult::Valid)
			{
				// The out param is left untouched on failure, so drop the half-built hit rather than
				// reporting one with null non-optional fields.
				OutHits.Pop();
				return;
			}

			if (OutTargetMeshHitData != nullptr)
			{
				OutTargetMeshHitData->Add(TargetMeshHitData);
			}
		};

		if (TargetMeshParts.IsEmpty())
		{
			EmitHit(nullptr);
		}
		else
		{
			for (const TNonNullPtr<mesh_part>& TargetMeshPart : TargetMeshParts)
			{
				EmitHit(TargetMeshPart);
			}
		}

		return OutHits;
	}

	TArray<sweep_hit, TInlineAllocator<2>> FromFHitResult(const FHitResult& Hit, component* SourceComponent, mesh_part* SourceMeshPart, const FTransform SourceStartTransform, ICollisionQueryActorConvertor* QueryConvertor)
	{
		TArray<sweep_hit, TInlineAllocator<2>> OutHits;

		component* HitComponent = GetEntityComponentFromQueryResult(Hit.HitObjectHandle, Hit.GetComponent(), Hit.PhysicsObjectOwner, Hit.PhysicsObject, QueryConvertor);

		mesh_component* HitMeshComponent = nullptr;
		TNonNullPtr<entity> TargetEntity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		if (!TryResolveHitTarget(HitComponent, HitMeshComponent, TargetEntity))
		{
			return OutHits;
		}

		// Deprecated query inputs and the still-supported hit results. Identical on every emitted
		// hit, so computed once here.
		const FVTransform VerseSourceStartGlobalTransform = VerseSpatialMath::CreateFromFTransform(SourceStartTransform);
		const FVVector3 VerseSourceHitTranslation = VerseSpatialMath::FromFVector(Hit.Location - SourceStartTransform.GetLocation());
		const FVVector3 VerseContactPosition = VerseSpatialMath::FromFVector(Hit.ImpactPoint);
		const FVVector3 VerseContactNormal = VerseSpatialMath::FromFVector(Hit.Normal);
		const FVVector3 VerseContactFaceNormal = VerseSpatialMath::FromFVector(Hit.ImpactNormal);

		// SourceComponent is null for queries originating from a bare collision_volume
		// (TraceShape/TraceLine), which have no source object. The deprecated SourceComponent is
		// produced alongside the mesh_hit so the two always agree - see MakeSourceMeshHitData.
		TOptional<TNonNullPtr<component>> VerseSourceComponent;
		const mesh_hit_data SourceMeshHitData = MakeSourceMeshHitData(SourceComponent, SourceMeshPart, TargetEntity, VerseSourceComponent);

		const TSet<TNonNullPtr<mesh_part>> TargetMeshParts = ResolveTargetMeshParts(HitMeshComponent, Hit.PhysicsObject, Hit.ElementIndex);

		// One hit per target mesh_part, or a single part-less hit when the part is unknown.
		OutHits.Reserve(FMath::Max(TargetMeshParts.Num(), 1));

		auto EmitHit = [&OutHits, &SourceMeshHitData, &VerseSourceComponent, &VerseSourceStartGlobalTransform, &VerseSourceHitTranslation, &VerseContactPosition, &VerseContactNormal, &VerseContactFaceNormal, HitComponent, HitDistance = Hit.Distance](mesh_part* TargetMeshPart)
		{
			// Built from HitComponent rather than the mesh, so a non-mesh target still reports its
			// entity with the mesh left unset.
			mesh_hit_data TargetMeshHitData = MakeMeshHitData(HitComponent, TargetMeshPart);

			sweep_hit& VerseHit = OutHits.AddDefaulted_GetRef();

			// Populates the new mesh_hit pair and the deprecated fields together, so both remain
			// valid. SourceVolume/TargetVolume are left as the placeholder volumes it supplies.
			if (SceneGraph::MakeSweepHit(FExecutionContext::GetActiveContext(), SourceMeshHitData, TargetMeshHitData, VerseSourceComponent, HitComponent, VerseSourceStartGlobalTransform, VerseSourceHitTranslation, HitDistance, VerseContactPosition, VerseContactNormal, VerseContactFaceNormal, GetSharedDummyVolume(), GetSharedDummyVolume(), GetSharedMeshHitCache(), VerseHit) != EVerseNativeCallResult::Valid)
			{
				OutHits.Pop();
			}
		};

		if (TargetMeshParts.IsEmpty())
		{
			EmitHit(nullptr);
		}
		else
		{
			for (const TNonNullPtr<mesh_part>& TargetMeshPart : TargetMeshParts)
			{
				EmitHit(TargetMeshPart);
			}
		}

		return OutHits;
	}

	TOptional<collision_hit> MakeCollisionExitHit(component* SourceComponent, component* TargetComponent, const mesh_hit_data& TargetMeshHitData, mesh_part* SourceMeshPart)
	{
		// Being destroyed is often *why* the contact ended, and everything an exit publishes is
		// non-optional on the Verse side, so a partially-destroyed target cannot be reported honestly -
		// the exit is dropped instead. That can leave an enter without an exit in out-of-order teardown;
		// ordinary teardown ends the contact while everything is still alive. Reporting it with the mesh
		// fields cleared is the symmetric alternative, deferred as more complex than the case warrants.
		//
		// Testing these pointers is only safe because AddReferencedObjects roots them, so a destroyed
		// object here is pending-kill rather than freed.
		if (!IsValid(SourceComponent) || !IsValid(TargetComponent))
		{
			return {};
		}

		if (!TargetMeshHitData.HitEntity.IsSet() || !IsValid(TargetMeshHitData.HitEntity.GetValue().Get())
			|| (TargetMeshHitData.HitMeshComponent.IsSet() && !IsValid(TargetMeshHitData.HitMeshComponent.GetValue().Get()))
			|| (TargetMeshHitData.HitMeshPart.IsSet() && !IsValid(TargetMeshHitData.HitMeshPart.GetValue().Get())))
		{
			UE_LOGF(LogVerseCollision, Verbose, "Dropping collision exit: the recorded target is gone");
			return {};
		}

		// Null SourceMeshPart for mesh_component-level exits, set for mesh_part ones, matching their enters.
		mesh_hit_data SourceMeshHitData = MakeMeshHitData(SourceComponent, SourceMeshPart);
		if (!SourceMeshHitData.HitEntity.IsSet())
		{
			// FromFCollidingData drops the enter for a source with no entity, so emitting the exit would
			// leave an exit with no matching enter.
			UE_LOGF(LogVerseCollision, Verbose, "Dropping collision exit: the source has no entity");
			return {};
		}

		collision_hit VerseHit;
		if (SceneGraph::MakeCollisionHit(FExecutionContext::GetActiveContext(), SourceMeshHitData, TargetMeshHitData, SourceComponent, TargetComponent, TArray<contact_point>{}, GetSharedMeshHitCache(), VerseHit) != EVerseNativeCallResult::Valid)
		{
			// The out param is left untouched on failure, so the hit would be all-null.
			return {};
		}
		return VerseHit;
	}

	TArray<collision_hit, TInlineAllocator<2>> FromFCollidingData(const Chaos::FCollidingData& Hit, const bool bSwapOrder, mesh_part* SourceMeshPart, TArray<mesh_hit_data, TInlineAllocator<2>>* OutTargetMeshHitData)
	{
		TArray<collision_hit, TInlineAllocator<2>> OutHits;

		component* SourceComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(Hit.Proxy1);
		component* TargetComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(Hit.Proxy2);
		int32 TargetShapeIndex = Hit.ShapeIndex2;
		if (bSwapOrder)
		{
			Swap(SourceComponent, TargetComponent);
			TargetShapeIndex = Hit.ShapeIndex1;
		}

		// Built before the hit itself so it can be handed to MakeCollisionHit.
		contact_point VerseContact;
		if (!bSwapOrder)
		{
			VerseContact.ContactPosition = VerseSpatialMath::FromFVector(Hit.Location);
			VerseContact.ContactNormal = VerseSpatialMath::FromFVector(Hit.Normal);
			VerseContact.ContactImpulse = VerseSpatialMath::FromFVector(Hit.AccumulatedImpulse);
		}
		else
		{
			VerseContact.ContactPosition = VerseSpatialMath::FromFVector(Hit.Location);
			VerseContact.ContactNormal = VerseSpatialMath::FromFVector(-Hit.Normal);
			VerseContact.ContactImpulse = VerseSpatialMath::FromFVector(-Hit.AccumulatedImpulse);
		}
		VerseContact.ContactDepth = Hit.PenetrationDepth;

		TArray<contact_point> ContactPoints;
		ContactPoints.Add(VerseContact);

		// Either end may be a non-mesh component - coronado_ball_component and
		// modular_vehicle_component both derive from component and dispatch collision events - so both
		// ends resolve to an entity and only name a mesh when they have one.
		mesh_component* TargetMeshComponent = nullptr;
		TNonNullPtr<entity> TargetEntity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		if (!TryResolveHitTarget(TargetComponent, TargetMeshComponent, TargetEntity))
		{
			return OutHits;
		}

		// SourceMeshPart is only supplied when this collision is being reported for a mesh_part
		// has_collision callback; mesh_component-level callbacks leave it null.
		mesh_hit_data SourceMeshHitData = MakeMeshHitData(SourceComponent, SourceMeshPart);
		if (!SourceMeshHitData.HitEntity.IsSet())
		{
			// GetComponentFromPhysicsProxy returns null for a body with no scenegraph component, and
			// MakeCollisionHit takes SourceComponent as a TNonNullPtr.
			return OutHits;
		}

		const TSet<TNonNullPtr<mesh_part>> TargetMeshParts = ResolveTargetMeshPartsForBody(TargetMeshComponent, TargetShapeIndex);

		// One hit per target mesh_part, or a single part-less hit when the part is unknown.
		OutHits.Reserve(FMath::Max(TargetMeshParts.Num(), 1));

		auto EmitHit = [&OutHits, &SourceMeshHitData, &ContactPoints, SourceComponent, TargetComponent, OutTargetMeshHitData](mesh_part* TargetMeshPart)
		{
			// Built from TargetComponent rather than the mesh, so a non-mesh end still reports its
			// entity with the mesh left unset.
			mesh_hit_data TargetMeshHitData = MakeMeshHitData(TargetComponent, TargetMeshPart);

			collision_hit& VerseHit = OutHits.AddDefaulted_GetRef();

			// The mesh_part a hit refers to travels in the mesh_hit pair; the hit carries no volumes.
			if (SceneGraph::MakeCollisionHit(FExecutionContext::GetActiveContext(), SourceMeshHitData, TargetMeshHitData, SourceComponent, TargetComponent, ContactPoints, GetSharedMeshHitCache(), VerseHit) != EVerseNativeCallResult::Valid)
			{
				OutHits.Pop();
				return;
			}

			if (OutTargetMeshHitData != nullptr)
			{
				OutTargetMeshHitData->Add(TargetMeshHitData);
			}
		};

		if (TargetMeshParts.IsEmpty())
		{
			EmitHit(nullptr);
		}
		else
		{
			for (const TNonNullPtr<mesh_part>& TargetMeshPart : TargetMeshParts)
			{
				EmitHit(TargetMeshPart);
			}
		}

		return OutHits;
	}
}

namespace verse
{
	mesh_hit_data::mesh_hit_data()
	{
	}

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

namespace verse::SceneGraph
{
	TOptional<TNonNullPtr<verse::entity>> GetHitEntity_Internal(TNonNullPtr<verse::entity> HitEntity)
	{
		// TODO: Determine accessibility
		return HitEntity;
	}

	TOptional<TNonNullPtr<verse::mesh_component>> GetHitMeshComponent_Internal(TNonNullPtr<verse::mesh_component> HitMeshComponent)
	{
		// TODO: Determine accessibility
		return HitMeshComponent;
	}

	TOptional<TNonNullPtr<verse::mesh_part>> GetHitMeshPart_Internal(TNonNullPtr<verse::mesh_part> HitMeshPart)
	{
		// TODO: Determine accessibility
		return HitMeshPart;
	}
}
