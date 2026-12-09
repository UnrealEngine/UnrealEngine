// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Collision/CollisionQuery.h"

#include "Chaos/ExternalCollisionData.h"
#include "Components/PrimitiveComponent.h"
#include "Component.h"
#include "Engine/ActorInstanceHandle.h"
#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "Entity.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Collision/CollisionChannel.h"
#include "Collision/CollisionVolume.h"
#include "Physics/EntityComponentChaosData.h"
#include "Physics/VersePhysicsScene.h"
#include "Physics/VerseRigidBody.h"
#include "MeshPart.h"
#include "MeshEntityComponent.h"
#include "MeshPartPhysicsAssociation.h"
#include "RigidBodyComponent.h"
#include "SimulationEntity.h"

// Declares the generated verse::SceneGraph functions called below (MakeOverlapHit and friends).
#include "Component.gen.h"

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

	bool bGenerateMeshHits = true;
	FAutoConsoleVariableRef CVarGenerateMeshHits(
		TEXT("SceneGraph.GenerateMeshHits"),
		bGenerateMeshHits,
		TEXT("When false, hits share one dummy mesh_part_handle instead of allocating a pair per hit. mesh_part_handle "
			 "is a UObject today and the converters run per query result and per contact, so the pair "
			 "is measurable on collision-heavy content that never reads the fields. Interim escape "
			 "hatch until Verse classes are VCells and instantiation is cheap."));

	// Set only when hit generation is off. A null cache makes each hit build its own handles, which is
	// slower but still correct.
	static TOptional<TNonNullPtr<mesh_part_cache>> GetMeshPartCache(const FHitPlaceholders& Placeholders)
	{
		if (bGenerateMeshHits || Placeholders.MeshPartCache == nullptr)
		{
			return {};
		}
		return TNonNullPtr<mesh_part_cache>(Placeholders.MeshPartCache);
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

	// Builds the data for one end of a hit. Mesh fields are unset for a non-mesh end; everything is unset
	// when the entity doesn't resolve.
	static mesh_part_handle_data MakeMeshPartHandleData(component* Component, mesh_part* MeshPart)
	{
		mesh_part_handle_data OutMeshPartHandleData;

		entity* HitEntity = Component ? Component->GetEntity() : nullptr;
		if (HitEntity == nullptr)
		{
			// Everything stays unset: the mesh fields would name a component whose entity did not
			// resolve, which callers substituting an entity would then carry alongside a different one.
			return OutMeshPartHandleData;
		}

		mesh_component* MeshComponent = Cast<mesh_component>(Component);
		OutMeshPartHandleData.Entity = TNonNullPtr<entity>(HitEntity);
		OutMeshPartHandleData.MeshComponent = (MeshComponent != nullptr) ? TOptional<TNonNullPtr<mesh_component>>(MeshComponent) : TOptional<TNonNullPtr<mesh_component>>();
		// A mesh_part only means anything alongside its mesh_component.
		OutMeshPartHandleData.MeshPart = ((MeshComponent != nullptr) && (MeshPart != nullptr)) ? TOptional<TNonNullPtr<mesh_part>>(MeshPart) : TOptional<TNonNullPtr<mesh_part>>();
		return OutMeshPartHandleData;
	}

	// Builds the source data and the deprecated SourceComponent together so they always agree.
	static mesh_part_handle_data MakeSourceMeshPartHandleData(component* SourceComponent, mesh_part* SourceMeshPart, TNonNullPtr<entity> TargetEntity, TOptional<TNonNullPtr<component>>& OutVerseSourceComponent)
	{
		mesh_part_handle_data OutMeshPartHandleData = MakeMeshPartHandleData(SourceComponent, SourceMeshPart);

		if (OutMeshPartHandleData.Entity.IsSet())
		{
			OutVerseSourceComponent = SourceComponent;
			return OutMeshPartHandleData;
		}

		OutVerseSourceComponent.Reset();

		OutMeshPartHandleData.Entity = TargetEntity;
		if (simulation_entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(TargetEntity.Get()))
		{
			OutMeshPartHandleData.Entity = SimulationEntity;
		}
		return OutMeshPartHandleData;
	}

	// Resolves a hit target to its entity and, if it is a mesh, its mesh_component. False when there is no target.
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

	TArray<overlap_hit, TInlineAllocator<2>> FromFOverlapResult(
		const FOverlapResult& Hit,
		component* SourceComponent,
		mesh_part* SourceMeshPart,
		const FTransform SourceTransform,
		ICollisionQueryActorConvertor* QueryConvertor,
		const FHitPlaceholders& Placeholders,
		TArray<mesh_part_handle_data, TInlineAllocator<2>>* OutTargetMeshPartHandleData)
	{
		check(Placeholders.DummyVolume != nullptr);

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

		// SourceComponent is null for bare collision_volume queries (OverlapShape).
		TOptional<TNonNullPtr<component>> VerseSourceComponent;
		const mesh_part_handle_data SourceMeshPartHandleData = MakeSourceMeshPartHandleData(SourceComponent, SourceMeshPart, TargetEntity, VerseSourceComponent);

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

		auto EmitHit = [&OutHits, &SourceMeshPartHandleData, &VerseSourceComponent, &VerseSourceGlobalTransform, &Placeholders, HitComponent, OutTargetMeshPartHandleData](mesh_part* TargetMeshPart)
		{
			// Built from HitComponent rather than the mesh, so a non-mesh target still reports its
			// entity with the mesh left unset.
			mesh_part_handle_data TargetMeshPartHandleData = MakeMeshPartHandleData(HitComponent, TargetMeshPart);

			overlap_hit& VerseHit = OutHits.AddDefaulted_GetRef();

			// Fills the handles and the deprecated fields together; volumes stay placeholders.
			if (SceneGraph::MakeOverlapHit(FExecutionContext::GetActiveContext(), SourceMeshPartHandleData, TargetMeshPartHandleData, VerseSourceComponent, HitComponent, VerseSourceGlobalTransform, Placeholders.DummyVolume, Placeholders.DummyVolume, GetMeshPartCache(Placeholders), VerseHit) != EVerseNativeCallResult::Valid)
			{
				// The out param is left untouched on failure, so drop the half-built hit rather than
				// reporting one with null non-optional fields.
				OutHits.Pop();
				return;
			}

			if (OutTargetMeshPartHandleData != nullptr)
			{
				OutTargetMeshPartHandleData->Add(TargetMeshPartHandleData);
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

	TArray<sweep_hit, TInlineAllocator<2>> FromFHitResult(
		const FHitResult& Hit,
		component* SourceComponent,
		mesh_part* SourceMeshPart,
		const FTransform SourceStartTransform,
		ICollisionQueryActorConvertor* QueryConvertor,
		const FHitPlaceholders& Placeholders)
	{
		check(Placeholders.DummyVolume != nullptr);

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

		// SourceComponent is null for bare collision_volume queries (TraceShape/TraceLine).
		TOptional<TNonNullPtr<component>> VerseSourceComponent;
		const mesh_part_handle_data SourceMeshPartHandleData = MakeSourceMeshPartHandleData(SourceComponent, SourceMeshPart, TargetEntity, VerseSourceComponent);

		const TSet<TNonNullPtr<mesh_part>> TargetMeshParts = ResolveTargetMeshParts(HitMeshComponent, Hit.PhysicsObject, Hit.ElementIndex);

		// One hit per target mesh_part, or a single part-less hit when the part is unknown.
		OutHits.Reserve(FMath::Max(TargetMeshParts.Num(), 1));

		auto EmitHit = [&OutHits, &SourceMeshPartHandleData, &VerseSourceComponent, &VerseSourceStartGlobalTransform, &VerseSourceHitTranslation, &VerseContactPosition, &VerseContactNormal, &VerseContactFaceNormal, &Placeholders, HitComponent, HitDistance = Hit.Distance](mesh_part* TargetMeshPart)
		{
			// Built from HitComponent rather than the mesh, so a non-mesh target still reports its
			// entity with the mesh left unset.
			mesh_part_handle_data TargetMeshPartHandleData = MakeMeshPartHandleData(HitComponent, TargetMeshPart);

			sweep_hit& VerseHit = OutHits.AddDefaulted_GetRef();

			// Fills the handles and the deprecated fields together; volumes stay placeholders.
			if (SceneGraph::MakeSweepHit(FExecutionContext::GetActiveContext(), SourceMeshPartHandleData, TargetMeshPartHandleData, VerseSourceComponent, HitComponent, VerseSourceStartGlobalTransform, VerseSourceHitTranslation, HitDistance, VerseContactPosition, VerseContactNormal, VerseContactFaceNormal, Placeholders.DummyVolume, Placeholders.DummyVolume, GetMeshPartCache(Placeholders), VerseHit) != EVerseNativeCallResult::Valid)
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

	UObject* FCollisionTarget::GetReportedObject() const
	{
		return (Component != nullptr) ? static_cast<UObject*>(Component) : PrimitiveComponent;
	}

	FCollisionTargetId FCollisionTarget::GetId() const
	{
		return FCollisionTargetId{ TObjectKey<UObject>(GetReportedObject()), TObjectKey<UObject>(GetBodyOwner()), BodyProxy };
	}

	UObject* FCollisionTarget::GetBodyOwner() const
	{
		return (PrimitiveComponent != nullptr) ? static_cast<UObject*>(PrimitiveComponent) : Component;
	}

	// The body instance behind a proxy that is not a Verse body, or null once the body is gone. The engine
	// scene maps every live actor body's proxy to its component, which is also what its own collision
	// notifies take as liveness, so a proxy is only read after that lookup succeeds. The shape picks the
	// welded child or the instance that was hit; INDEX_NONE gives the proxy's own body.
	static const FBodyInstance* FindEngineBodyInstance(const FVersePhysicsScene& PhysicsScene, const IPhysicsProxyBase* TargetProxy, int32 TargetShapeIndex, UPrimitiveComponent*& OutProxyOwner)
	{
		UWorld* World = PhysicsScene.GetWorld();
		FPhysScene* EnginePhysicsScene = (World != nullptr) ? World->GetPhysicsScene() : nullptr;
		OutProxyOwner = (EnginePhysicsScene != nullptr) ? EnginePhysicsScene->GetOwningComponent<UPrimitiveComponent>(TargetProxy) : nullptr;
		if (OutProxyOwner == nullptr)
		{
			return nullptr;
		}

		// The engine accessor only reads, but is not declared const-correct. Like the engine's own collision
		// notifies, it reads the shape index against the current shape array.
		return EnginePhysicsScene->GetBodyInstanceFromProxyAndShape(const_cast<IPhysicsProxyBase*>(TargetProxy), TargetShapeIndex);
	}

	FCollisionTarget ResolveCollisionTarget(const FVersePhysicsScene& PhysicsScene, const IPhysicsProxyBase* TargetProxy, const int32 TargetShapeIndex)
	{
		FCollisionTarget Target;
		if (PhysicsScene.IsValidProxy(TargetProxy))
		{
			Target.Component = FEntityComponentChaosData::GetComponentFromPhysicsProxy(TargetProxy);
			return Target;
		}

		// A body with no instance (a geometry collection, a cluster union) stays with the proxy's owner.
		UPrimitiveComponent* ProxyOwner = nullptr;
		const FBodyInstance* BodyInstance = FindEngineBodyInstance(PhysicsScene, TargetProxy, TargetShapeIndex, ProxyOwner);
		Target.PrimitiveComponent = ProxyOwner;
		if (BodyInstance != nullptr)
		{
			if (UPrimitiveComponent* BodyOwner = BodyInstance->OwnerComponent.Get())
			{
				Target.PrimitiveComponent = BodyOwner;
			}
		}
		if (Target.PrimitiveComponent == nullptr)
		{
			return Target;
		}
		Target.BodyProxy = TargetProxy;

		// An actor fronted by an entity reports that entity, as it does for queries.
		if (ICollisionQueryActorConvertor* QueryConvertor = PhysicsScene.GetQueryConvertor())
		{
			Target.Component = QueryConvertor->GetEntityComponent(FActorInstanceHandle(Target.PrimitiveComponent->GetOwner()), Target.PrimitiveComponent);
		}
		return Target;
	}

	// A body that was disabled or destroyed must not count as asleep, or its contact would never exit.
	static bool IsVerseRigidBodySleeping(const FVerseRigidBody* Body)
	{
		return (Body != nullptr) && Body->IsInScene() && Body->IsSleeping();
	}

	bool IsComponentBodySleeping(component* Component)
	{
		if (mesh_component* MeshComponent = Cast<mesh_component>(Component))
		{
			return IsVerseRigidBodySleeping(MeshComponent->GetVerseRigidBody());
		}
		if (rigid_body_component* RigidBodyComponent = Cast<rigid_body_component>(Component))
		{
			return IsVerseRigidBodySleeping(RigidBodyComponent->GetVerseRigidBody());
		}

		// TODO: If we have more component types owning bodies this will need to be handled. Might need an interface...
		return false;
	}

	bool IsCollisionTargetBodySleeping(const FVersePhysicsScene& PhysicsScene, const IPhysicsProxyBase* TargetProxy)
	{
		if (PhysicsScene.IsValidProxy(TargetProxy))
		{
			return IsComponentBodySleeping(FEntityComponentChaosData::GetComponentFromPhysicsProxy(TargetProxy));
		}

		// The proxy's own body: a welded child has no physics actor of its own to ask. A body with no
		// instance (a geometry collection, a cluster union) exposes no sleep state and counts as awake;
		// counting it asleep kept its contact forever.
		// TODO: Cluster unions are not supported yet. Ask the owner's physics objects (AreAllSleeping) instead.
		UPrimitiveComponent* ProxyOwner = nullptr;
		const FBodyInstance* BodyInstance = FindEngineBodyInstance(PhysicsScene, TargetProxy, INDEX_NONE, ProxyOwner);
		return (BodyInstance != nullptr) && BodyInstance->IsInstanceSimulatingPhysics() && !BodyInstance->IsInstanceAwake();
	}

	bool IsCollisionTargetUnchanged(const FVersePhysicsScene& PhysicsScene, const IPhysicsProxyBase* TargetProxy, const FCollisionTargetId& RecordedTarget)
	{
		// A Verse body is its component; a reused proxy address resolves to a different one or to none.
		if (PhysicsScene.IsValidProxy(TargetProxy))
		{
			FCollisionTarget Target;
			Target.Component = FEntityComponentChaosData::GetComponentFromPhysicsProxy(TargetProxy);
			return Target.IsSet() && (Target.GetId() == RecordedTarget);
		}

		// The entry was tracked under the owner's identity, so the key alone does not say which shape
		// was hit, and shape indices shift when a sibling is unwelded. The owner is checked instead: it
		// must still be alive, must still own the proxy's body or be welded into it, and must still map
		// to what the hit reported.
		UPrimitiveComponent* BodyOwner = Cast<UPrimitiveComponent>(RecordedTarget.BodyOwner.ResolveObjectPtr());
		if (!IsValid(BodyOwner) || (RecordedTarget.Object.ResolveObjectPtr() == nullptr))
		{
			return false;
		}

		UWorld* World = PhysicsScene.GetWorld();
		FPhysScene* EnginePhysicsScene = (World != nullptr) ? World->GetPhysicsScene() : nullptr;
		UPrimitiveComponent* ProxyOwner = (EnginePhysicsScene != nullptr) ? EnginePhysicsScene->GetOwningComponent<UPrimitiveComponent>(TargetProxy) : nullptr;
		if (ProxyOwner == nullptr)
		{
			return false;
		}
		if (ProxyOwner != BodyOwner)
		{
			// A welded child: its own body instance names the root actor it is welded into.
			const FBodyInstance* BodyInstance = BodyOwner->GetBodyInstance(NAME_None, /*bGetWelded*/ false);
			if ((BodyInstance == nullptr) || (static_cast<const IPhysicsProxyBase*>(BodyInstance->GetPhysicsActorWeldRoot()) != TargetProxy))
			{
				return false;
			}
		}

		// The actor's entity mapping can change while the contact sleeps. A hit built now would report
		// something else, so the recorded contact ends.
		UObject* ReportedObject = BodyOwner;
		if (ICollisionQueryActorConvertor* QueryConvertor = PhysicsScene.GetQueryConvertor())
		{
			if (component* MappedComponent = QueryConvertor->GetEntityComponent(FActorInstanceHandle(BodyOwner->GetOwner()), BodyOwner))
			{
				ReportedObject = MappedComponent;
			}
		}
		return TObjectKey<UObject>(ReportedObject) == RecordedTarget.Object;
	}

	TOptional<collision_hit> MakeCollisionExitHit(
		component* SourceComponent,
		const FCollisionTargetKey& Target,
		const FHitPlaceholders& Placeholders,
		mesh_part* SourceMeshPart)
	{
		if (!IsValid(SourceComponent))
		{
			return {};
		}

		// An actor target with no entity skips this: the hit names nothing of it, so nothing has to be alive.
		const mesh_part_handle_data& TargetMeshPartHandleData = Target.TargetMeshPartHandleData;
		if (TargetMeshPartHandleData.Entity.IsSet())
		{
			// Being destroyed is often *why* the contact ended, and everything an exit publishes is
			// non-optional on the Verse side, so a partially-destroyed entity target cannot be reported
			// honestly - the exit is dropped instead. That can leave an enter without an exit in
			// out-of-order teardown; ordinary teardown ends the contact while everything is still alive.
			//
			// Testing the handle's pointers is only safe because AddReferencedObjects roots them, so a
			// destroyed object here is pending-kill rather than freed. The resolved object is a weak key.
			if ((Target.Target.Object.ResolveObjectPtr() == nullptr) || !IsValid(TargetMeshPartHandleData.Entity.GetValue().Get())
				|| (TargetMeshPartHandleData.MeshComponent.IsSet() && !IsValid(TargetMeshPartHandleData.MeshComponent.GetValue().Get()))
				|| (TargetMeshPartHandleData.MeshPart.IsSet() && !IsValid(TargetMeshPartHandleData.MeshPart.GetValue().Get())))
			{
				UE_LOGF(LogVerseCollision, Verbose, "Dropping collision exit: the recorded target is gone");
				return {};
			}
		}

		// Null SourceMeshPart for mesh_component-level exits, set for mesh_part ones, matching their enters.
		mesh_part_handle_data SourceMeshPartHandleData = MakeMeshPartHandleData(SourceComponent, SourceMeshPart);
		if (!SourceMeshPartHandleData.Entity.IsSet())
		{
			// FromFCollidingData drops the enter for a source with no entity, so emitting the exit would
			// leave an exit with no matching enter.
			UE_LOGF(LogVerseCollision, Verbose, "Dropping collision exit: the source has no entity");
			return {};
		}

		collision_hit VerseHit;
		if (SceneGraph::MakeCollisionHit(FExecutionContext::GetActiveContext(), SourceMeshPartHandleData, TargetMeshPartHandleData, TArray<contact_point>{}, GetMeshPartCache(Placeholders), VerseHit) != EVerseNativeCallResult::Valid)
		{
			// The out param is left untouched on failure, so the hit would be all-null.
			return {};
		}
		return VerseHit;
	}

	TArray<collision_hit, TInlineAllocator<2>> FromFCollidingData(
		const Chaos::FCollidingData& Hit,
		const bool bSwapOrder,
		const FCollisionTarget& Target,
		const FHitPlaceholders& Placeholders,
		mesh_part* SourceMeshPart,
		TArray<mesh_part_handle_data, TInlineAllocator<2>>* OutTargetMeshPartHandleData)
	{
		TArray<collision_hit, TInlineAllocator<2>> OutHits;

		if (!Target.IsSet())
		{
			return OutHits;
		}

		component* SourceComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(bSwapOrder ? Hit.Proxy2 : Hit.Proxy1);
		const int32 TargetShapeIndex = bSwapOrder ? Hit.ShapeIndex1 : Hit.ShapeIndex2;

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

		// SourceMeshPart is only supplied when this collision is being reported for a mesh_part
		// has_collision callback; mesh_component-level callbacks leave it null.
		mesh_part_handle_data SourceMeshPartHandleData = MakeMeshPartHandleData(SourceComponent, SourceMeshPart);
		if (!SourceMeshPartHandleData.Entity.IsSet())
		{
			// GetComponentFromPhysicsProxy returns null for a body with no scenegraph component. The
			// source is the dispatching body, so this only happens while its component has no entity yet.
			return OutHits;
		}

		auto EmitHit = [&OutHits, &SourceMeshPartHandleData, &ContactPoints, &Placeholders, OutTargetMeshPartHandleData](const mesh_part_handle_data& TargetMeshPartHandleData)
		{
			collision_hit& VerseHit = OutHits.AddDefaulted_GetRef();

			if (SceneGraph::MakeCollisionHit(FExecutionContext::GetActiveContext(), SourceMeshPartHandleData, TargetMeshPartHandleData, ContactPoints, GetMeshPartCache(Placeholders), VerseHit) != EVerseNativeCallResult::Valid)
			{
				OutHits.Pop();
				return;
			}

			if (OutTargetMeshPartHandleData != nullptr)
			{
				OutTargetMeshPartHandleData->Add(TargetMeshPartHandleData);
			}
		};

		if (Target.Component == nullptr)
		{
			// An actor with no entity. The hit carries the contact; its target handle names nothing.
			EmitHit(mesh_part_handle_data{});
			return OutHits;
		}

		// Either end may be a non-mesh component - coronado_ball_component and
		// modular_vehicle_component both derive from component and dispatch collision events - so both
		// ends resolve to an entity and only name a mesh when they have one.
		mesh_component* TargetMeshComponent = nullptr;
		TNonNullPtr<entity> TargetEntity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		if (!TryResolveHitTarget(Target.Component, TargetMeshComponent, TargetEntity))
		{
			return OutHits;
		}

		// An actor body's shape index says nothing about a Verse body the mesh_component may also own, so
		// no mesh_part is named for one.
		const TSet<TNonNullPtr<mesh_part>> TargetMeshParts = (Target.PrimitiveComponent == nullptr) ? ResolveTargetMeshPartsForBody(TargetMeshComponent, TargetShapeIndex) : TSet<TNonNullPtr<mesh_part>>{};

		// One hit per target mesh_part, or a single part-less hit when the part is unknown. Built from
		// the component rather than the mesh, so a non-mesh end still reports its entity with the mesh
		// left unset.
		OutHits.Reserve(FMath::Max(TargetMeshParts.Num(), 1));
		if (TargetMeshParts.IsEmpty())
		{
			EmitHit(MakeMeshPartHandleData(Target.Component, nullptr));
		}
		else
		{
			for (const TNonNullPtr<mesh_part>& TargetMeshPart : TargetMeshParts)
			{
				EmitHit(MakeMeshPartHandleData(Target.Component, TargetMeshPart));
			}
		}

		return OutHits;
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
