// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidBodyComponent.h"
#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "EventsData.h"
#include "ExecutionManager.h"
#include "Materials/MaterialInterface.h"
#include "MeshEntityComponent.h"
#include "Misc/Optional.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsSceneComponent.h"
#include "Collision/CollisionQuery.h"
#include "Physics/VerseRigidBody.h"
#include "Physics/VersePhysicsScene.h"
#include "TransformEntityComponent.h"
#include "VerseValue.h"

#include "SceneGraph.rigid_body_component.gen.ipp"
#include "SceneGraph.rigid_body.gen.ipp"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

namespace verse
{
	//
	//
	// rigid_body
	//
	//

	RIGID_BODY_IMPL();

	void rigid_body::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		rigid_body* This = static_cast<rigid_body*>(InThis);
		check(This);

		if (This != nullptr)
		{
			Collector.AddReferencedObject(This->Entity, This);
			Collector.AddReferencedObject(This->OwnerComponent, This);
			Collector.AddReferencedObject(This->PhysicsSceneComponent, This);
			Collector.AddReferencedObject(This->MeshComponent, This);
			if (This->RigidBody.IsValid())
			{
				This->RigidBody->AddReferencedObjects(This, Collector);
			}

			for (verse::overlap_hit& Overlap : This->OldOverlaps)
			{
				Collector.AddPropertyReferences(StaticStruct<verse::overlap_hit>(), &Overlap, This);
			}
		}
	}

	rigid_body::rigid_body()
		: PhysicsScene(nullptr)
	{ }

	bool rigid_body::IsStaticPhysics() const
	{
		// TODO: Once component mobility exists in Scenegraph we should revisit this and do something like the commented out below (similar implementation to PrimitiveComponent)
		// return !IsPhysicsOwnerMovable();
		return false;
	}

	bool rigid_body::IsMultiBodyOverlap() const
	{
		// TODO: What should be default behavior while we wait for a SG equivalent?
		return false;
	}

	FTransform rigid_body::GetPhysicsOwnerTransform() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetBodyInstance().GetUnrealWorldTransform();
		}

		return FTransform::Identity;
	}

	ECollisionChannel rigid_body::GetCollisionObjectType() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetBodyInstance().GetObjectType();
		}

		return ECollisionChannel::ECC_WorldStatic;
	}

	ECollisionResponse rigid_body::GetCollisionResponseToChannel(ECollisionChannel Channel) const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetBodyInstance().GetResponseToChannel(Channel);
		}

		return ECR_Ignore;
	}

	Chaos::FPhysicsObject* rigid_body::GetPhysicsObjectById(Chaos::FPhysicsObjectId Id) const
	{
		if (RigidBody.IsValid())
		{
			if (const FPhysicsActorHandle PhysicsActorHandle = RigidBody->GetBodyInstance().GetPhysicsActor())
			{
				return PhysicsActorHandle->GetPhysicsObject();
			}
		}

		return nullptr;
	}

	TArray<Chaos::FPhysicsObject*> rigid_body::GetAllPhysicsObjects() const
	{
		TArray<Chaos::FPhysicsObject*> Bodies;
		if (Chaos::FPhysicsObject* PhysicsObject = GetPhysicsObjectById(INDEX_NONE))
		{
			Bodies.Add(PhysicsObject);
		}
		
		return Bodies;
	}

	FBodyInstance* rigid_body::GetBodyInstance(FName BoneName, bool bGetWelded, int32 Index) const
	{
		if (RigidBody.IsValid())
		{
			FBodyInstance& BodyInstance = RigidBody->GetBodyInstance();
			return (bGetWelded && BodyInstance.WeldParent) ? BodyInstance.WeldParent : &BodyInstance;
		}

		return nullptr;
	}

	UPhysicalMaterial* rigid_body::GetPhysicsMaterialOverride() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetBodyInstance().GetPhysMaterialOverride();
		}

		return nullptr;
	}

	UMaterialInterface* rigid_body::GetPhysicsMaterialBase() const
	{
		if (MeshComponent)
		{
			return MeshComponent->GetUEMaterial(0);
		}

		return nullptr;
	}

	int32 rigid_body::GetNumMaterials() const
	{
		if (MeshComponent)
		{
			return MeshComponent->GetUENumMaterials();
		}

		return 0;
	}

	UMaterialInterface* rigid_body::GetMaterial(int32 Index) const
	{
		if (MeshComponent)
		{
			return MeshComponent->GetUEMaterial(Index);
		}

		return nullptr;
	}

	FTransform rigid_body::GetPhysicsOwnerSocketTransform(FName InSocketName) const
	{
		// TODO: Revisit this once socket support is in scenegraph
		return FTransform::Identity;
	}

	bool rigid_body::IsPhysicsOwnerMovable() const
	{
		// TODO: Eventually return something better once SG has a concept of component mobility
		// Since Scenegraph doesn't have a concept of component mobility yet just return true
		return true;
	}

	bool rigid_body::IsPhysicsOwnerSimulatingPhysics() const
	{
		bool bSimulatingPhysics = false;
		
		if (RigidBody.IsValid())
		{
			bSimulatingPhysics = RigidBody->GetBodyInstance().IsInstanceSimulatingPhysics();
		}
		
		entity* LoopEntity = Entity ? Entity->GetRootEntity() : nullptr;
		while (!bSimulatingPhysics && LoopEntity)
		{
			if (rigid_body_component* LoopRigidBody = LoopEntity->GetComponentByType<rigid_body_component>())
			{
				if (FVerseRigidBody* VerseRigidBody = LoopRigidBody->GetVerseRigidBody())
				{
					bSimulatingPhysics = VerseRigidBody->GetBodyInstance().IsInstanceSimulatingPhysics();
				}
			}
			
			entity* NextLoopEntity = LoopEntity->GetRootEntity();
			if (NextLoopEntity == LoopEntity)
			{
				break;
			}
			
			LoopEntity = NextLoopEntity;
		}

		return bSimulatingPhysics;
	}

	FVector rigid_body::GetPhysicsOwnerVelocity() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetLinearVelocity();
		}

		return FVector::ZeroVector;
	}

	UObject* rigid_body::GetPhysicsOwnerAttachmentRoot() const
	{
		return Entity;
	}

	bool rigid_body::IsPhysicsObjectWorldGeometry() const
	{
		if (RigidBody.IsValid())
		{
			return !IsPhysicsOwnerMovable() && RigidBody->GetBodyInstance().GetObjectType()==ECC_WorldStatic;;
		}

		return false;
	}

	bool rigid_body::DoesSocketExistOnPhysicsOwner(FName InSocketName) const
	{
		// TODO: Revisit this once socket support is in scenegraph
		return false;
	}

	UBodySetup* rigid_body::GetPhysicsBodySetup() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetBodyInstance().GetBodySetup();
		}

		return nullptr;
	}

	const FWalkableSlopeOverride& rigid_body::GetWalkableSlopeOverride() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetBodyInstance().GetWalkableSlopeOverride();
		}

		static const FWalkableSlopeOverride DefaultWalkableSlopeOverride;
		return DefaultWalkableSlopeOverride;
	}

	UObject* rigid_body::GetSourceObject() const
	{
		return const_cast<UObject*>(Cast<UObject>(this));
	}

	UObject* rigid_body::GetSourceObjectOwner() const
	{
		return MeshComponent ? MeshComponent->GetEntity() : nullptr;
	}

	void rigid_body::InitPhysics(verse::component* InComponent)
	{
		DestroyPhysics();

		Entity = nullptr;
		OwnerComponent = nullptr;

		if (IsValid(InComponent))
		{
			Entity = InComponent->GetEntity();
			OwnerComponent = InComponent;

			CreatePhysics();
		}
	}

	bool rigid_body::GetIsDynamic() const
	{
		return ensure(RigidBody.IsValid())
			? RigidBody->GetIsDynamic()
			: false;
	}

	void rigid_body::SetIsDynamic(bool bInEnabled)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetIsDynamic(bInEnabled);
		}
	}

	void rigid_body::SetIsCollidable(bool bInEnabled)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetIsCollidable(bInEnabled);
		}
	}

	void rigid_body::SetIsQueryable(bool bInEnabled)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetIsQueryable(bInEnabled);
		}
	}

	void rigid_body::SetCanAffectNavigation(bool bInCanAffectNavigation)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetCanAffectNavigation(bInCanAffectNavigation);
		}
	}

	void rigid_body::SetIsStrictlyStatic(bool bInEnabled)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetIsStrictlyStatic(bInEnabled);
		}
	}

	double rigid_body::GetMassInKg(Eaccessor) const
	{
		return ensure(RigidBody.IsValid())
			?  RigidBody->GetMassInKg()
			: 0.0;
	}

	void rigid_body::SetMassInKg(Eaccessor, const double NewValue)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetMassInKg(NewValue);
		}
	}

	void rigid_body::GetInertia(Eaccessor, FVVector3& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = VerseSpatialMath::FromFVector(RigidBody->GetInertia());
		}
	}

	void rigid_body::SetInertia(Eaccessor, const FVVector3& Value)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetInertia(VerseSpatialMath::ToFVector(Value));
		}
	}

	void rigid_body::GetLocalMassTranslation(Eaccessor, FVVector3& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = VerseSpatialMath::FromFVector(RigidBody->GetLocalMassTranslation());
		}
	}

	void rigid_body::SetLocalMassTranslation(Eaccessor, const FVVector3& NewValue)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetLocalMassTranslation(VerseSpatialMath::ToFVector(NewValue));
		}
	}

	void rigid_body::GetLocalMassRotation(Eaccessor, FVRotation& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = FVRotation { .Quaternion = RigidBody->GetRotationOfMass() };
		}
	}

	void rigid_body::SetLocalMassRotation(Eaccessor, const FVRotation& Value)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetRotationOfMass(Value.Quaternion);
		}
	}

	void rigid_body::GetGlobalMassTranslation(Eaccessor, FVVector3& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = VerseSpatialMath::FromFVector(RigidBody->GetGlobalMassTranslation());
		}
	}

	void rigid_body::SetGlobalMassTranslation(Eaccessor, const FVVector3& NewValue)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetGlobalMassTranslation(VerseSpatialMath::ToFVector(NewValue));
		}
	}

	void rigid_body::GetGlobalRotation(Eaccessor, FVRotation& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = FVRotation { .Quaternion = RigidBody->GetGlobalRotation() };
		}
	}

	void rigid_body::SetGlobalRotation(Eaccessor, const FVRotation& Value)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetGlobalRotation(Value.Quaternion);
		}
	}

	void rigid_body::GetGlobalTranslation(Eaccessor, FVVector3& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = VerseSpatialMath::FromFVector(RigidBody->GetGlobalTranslation());
		}
	}

	void rigid_body::SetGlobalTranslation(Eaccessor, const FVVector3& NewValue)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetGlobalTranslation(VerseSpatialMath::ToFVector(NewValue));
		}
	}

	void rigid_body::GetLinearVelocity(Eaccessor, FVVector3& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = VerseSpatialMath::FromFVector(RigidBody->GetLinearVelocity());
		}
	}

	void rigid_body::SetLinearVelocity(Eaccessor, const FVVector3& NewValue)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetLinearVelocity(VerseSpatialMath::ToFVector(NewValue));
		}
	}

	void rigid_body::GetAngularVelocity(Eaccessor, FVVector3& Value) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			Value = VerseSpatialMath::FromFVector(RigidBody->GetAngularVelocity());
		}
	}

	void rigid_body::SetAngularVelocity(Eaccessor, const FVVector3& NewValue)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->SetAngularVelocity(VerseSpatialMath::ToFVector(NewValue));
		}
	}

	bool rigid_body::GetIsDynamic(Eaccessor) const
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			return RigidBody->GetIsDynamic();
		}
		return false;
	}

	void rigid_body::SetIsDynamic(Eaccessor, bool bIsDynamic)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			return RigidBody->SetIsDynamic(bIsDynamic);
		}
	}

	void rigid_body::AddLinearImpulse(const FVVector3& LinearImpulseVector)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->AddLinearImpulse(VerseSpatialMath::ToFVector(LinearImpulseVector));
		}
	}

	void rigid_body::AddAngularImpulse(const FVVector3& AngularImpulseVector)
	{
		if (ensureMsgf(RigidBody.IsValid(), TEXT("Trying to access invalid rigid body")))
		{
			RigidBody->AddAngularImpulse(VerseSpatialMath::ToFVector(AngularImpulseVector));
		}
	}

	void rigid_body::SetGravityGroupIndex(const int64 NewValue)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetGravityGroupIndex(NewValue);
		}
	}

	void rigid_body::SetMaxAngularVelocityInRadians(const double NewValue)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetMaxAngularVelocityInRadians(NewValue);
		}
	}

	ECollisionEnabled::Type rigid_body::GetCollisionEnabled() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetCollisionEnabled();
		}
		return ECollisionEnabled::NoCollision;
	}

	ECollisionChannel rigid_body::GetCollisionChannel() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetCollisionChannel();
		}
		return ECC_WorldStatic;
	}

	FCollisionResponseContainer rigid_body::GetCollisionResponseToChannels() const
	{
		if (RigidBody.IsValid())
		{
			return RigidBody->GetCollisionResponseToChannels();
		}
		return {};
	}

	void rigid_body::BeginDestroy()
	{
		// Make sure we were removed from the scene before destruction
		check(!IsInScene());

		DestroyPhysics();

		Super::BeginDestroy();
	}

	void rigid_body::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
	{
		// TODO update if this is no longer a UObject
		Super::GetResourceSizeEx(CumulativeResourceSize);
		if (RigidBody.IsValid())
		{
			RigidBody->GetResourceSizeEx(CumulativeResourceSize);
		}

		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(OldEntityOverlaps.GetAllocatedSize() + OldOverlaps.GetAllocatedSize());
	}

	void rigid_body::CreatePhysics()
	{
		if (!IsValid(Entity))
		{
			return;
		}

		if (!IsValid(OwnerComponent))
		{
			return;
		}

		MeshComponent = Entity->GetComponentByType<verse::mesh_component>();
		if (!IsValid(MeshComponent) || (MeshComponent->GetBodySetup() == nullptr))
		{
			PhysicsScene = nullptr;
			PhysicsSceneComponent = nullptr;
			return;
		}

		RigidBody = verse::FVerseRigidBody::Make(OwnerComponent, MeshComponent->GetBodySetup(), this);
	}

	void rigid_body::DestroyPhysics()
	{
		check(!IsInScene());
		RigidBody.Reset();
	}

	void rigid_body::AddToPhysicsScene(const FTransform& Transform)
	{
		PhysicsSceneComponent = verse::physics_scene_component::GetForEntity(Entity);
		if (!IsValid(PhysicsSceneComponent))
		{
			return;
		}

		PhysicsScene = PhysicsSceneComponent->GetPhysicsScene();
		if (PhysicsScene == nullptr)
		{
			PhysicsSceneComponent = nullptr;
			return;
		}

		if ((PhysicsScene != nullptr) && RigidBody.IsValid() && !RigidBody->IsInScene())
		{
			PhysicsScene->AddRigidBody(RigidBody, Transform);

			OldEntityOverlaps.Reset();
			OldOverlaps.Reset();
		}
	}

	void rigid_body::RemoveFromPhysicsScene()
	{
		if ((PhysicsScene != nullptr) && RigidBody.IsValid() && RigidBody->IsInScene())
		{
			PhysicsScene->RemoveRigidBody(RigidBody);
		}

		OldEntityOverlaps.Reset();
		OldOverlaps.Reset();
	}

	bool rigid_body::IsInScene() const
	{
		return RigidBody.IsValid() && RigidBody->IsInScene();
	}

	void rigid_body::SetTransform(const FTransform& InTransform)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->SetTransform(InTransform);
		}
	}

	void rigid_body::UpdateTransform(const FTransform& InTransform)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->UpdateTransform(InTransform);
		}
	}

	void rigid_body::VisitOverlaps(const FTransform& InTransform, const verse::FOverlapHitFunctorRef& OverlapVisitor)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->VisitOverlaps(InTransform, OverlapVisitor);
		}
	}

	void rigid_body::GenerateOverlapEvents(
		const FTransform& InTransform,
		const verse::FEntityHitFunctor& EntityEnterFunc,
		const verse::FEntityHitFunctor& EntityExitFunc,
		const verse::FOverlapHitFunctor& BeginOverlapFunc,
		const verse::FOverlapHitFunctor& EndOverlapFunc)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(rigid_body::GenerateOverlapEvents);

		if (!RigidBody.IsValid())
		{
			return;
		}

		// Hits are only needed for the overlap functors - this flag gates the creation of the
		// overlap objects when there are no overlap functors provided.
		const bool bNeedsOverlapHits = static_cast<bool>(BeginOverlapFunc) || static_cast<bool>(EndOverlapFunc);

		// Capture all the current overlaps, as well as the set of entities
		// (we may have multiple overlaps per entity)
		//
		// WARNING: this TSet identifies hits by overlap_hit::operator==, which compares only the
		// deprecated component and volume fields. FromFOverlapResult emits one hit per target mesh_part
		// differing ONLY in mesh_hit data, so the set silently keeps one. Nothing is lost today:
		// CurrentEntityOverlaps is filled before the dedup, so entity enter/exit is unaffected, and the
		// sole caller (mesh_component::FindOverlaps) supplies no overlap functors. Anyone using those
		// functors must key these sets on the target identity instead - see TMeshHitDataIdentityKeyFuncs
		// and has_collision_impl::FindOverlaps - which also means threading mesh_hit_data out of
		// VisitOverlaps.

		TSet<verse::overlap_hit> CurrentOverlaps;
		TSet<TWeakObjectPtr<verse::entity>> CurrentEntityOverlaps;
		if (bNeedsOverlapHits)
		{
			RigidBody->VisitOverlaps(InTransform,
				[&CurrentOverlaps, &CurrentEntityOverlaps](const verse::overlap_hit& Overlap)
				{
					CurrentOverlaps.Add(Overlap);
					CurrentEntityOverlaps.Add(Overlap.TargetComponent->GetEntity());
				});
		}
		else
		{
			RigidBody->VisitEntityOverlaps(InTransform,
				[&CurrentEntityOverlaps](verse::entity* OverlappingEntity)
				{
					CurrentEntityOverlaps.Add(OverlappingEntity);
				});
		}

		if (EntityExitFunc)
		{
			// Dispatch EntityExited
			TSet<TWeakObjectPtr<verse::entity>> ExitedEntities = OldEntityOverlaps.Difference(CurrentEntityOverlaps);
			for (TWeakObjectPtr<verse::entity>& ExitedEntity : ExitedEntities)
			{
				if (ExitedEntity.IsValid())
				{
					EntityExitFunc(ExitedEntity.Get());
				}
			}
		}

		if (EntityEnterFunc)
		{
			// Dispatch EntityEntered
			TSet<TWeakObjectPtr<verse::entity>> EnteredEntities = CurrentEntityOverlaps.Difference(OldEntityOverlaps);
			for (TWeakObjectPtr<verse::entity>& EnteredEntity : EnteredEntities)
			{
				if (EnteredEntity.IsValid())
				{
					EntityEnterFunc(EnteredEntity.Get());
				}
			}
		}

		if (EndOverlapFunc)
		{
			// Dispatch EndOverlap
			TSet<verse::overlap_hit> EndedOverlaps = OldOverlaps.Difference(CurrentOverlaps);
			for (verse::overlap_hit& EndedOverlap : EndedOverlaps)
			{
				EndOverlapFunc(EndedOverlap);
			}
		}

		if (BeginOverlapFunc)
		{
			// Dispatch BeginOverlap
			TSet<verse::overlap_hit> StartedOverlaps = CurrentOverlaps.Difference(OldOverlaps);
			for (verse::overlap_hit& StartedOverlap : StartedOverlaps)
			{
				BeginOverlapFunc(StartedOverlap);
			}
		}

		// Remember the current set of overlaps
		OldEntityOverlaps = MoveTemp(CurrentEntityOverlaps);
		OldOverlaps = MoveTemp(CurrentOverlaps);
	}

	void rigid_body::SetOnCollisionCallback(const TFunction<void(verse::FVerseRigidBody* InRigidBody, const Chaos::FCollisionEventData&)>& InOnCollisionCallback)
	{
		if (RigidBody.IsValid())
		{
			RigidBody->AddOnCollisionCallback(InOnCollisionCallback);
		}
	}

	//
	//
	// rigid_body_component
	//
	//

	RIGID_BODY_COMPONENT_IMPL();

	void rigid_body_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		rigid_body_component* Component = (rigid_body_component*)InThis;
		check(Component);

		Collector.AddReferencedObject(Component->TransformComponent, Component);
		Collector.AddReferencedObject(Component->MeshComponent, Component);

		if (Component->RigidBody)
		{
			Component->RigidBody->AddReferencedObjects(Component, Collector);
		}
	}

	rigid_body_component::rigid_body_component()
	{
	}

	bool rigid_body_component::IsDynamic() const
	{
		return DynamicInternal.Get();
	}

	void rigid_body_component::SetDynamic(Eaccessor, bool bInDynamic)
	{
		if (bInDynamic != DynamicInternal.Get())
		{
			DynamicInternal.Set(bInDynamic, this);
	
			if (RigidBody)
			{
				RigidBody->SetIsDynamic(bInDynamic);
			}
		}
	}

	void rigid_body_component::SetMassInKg(Eaccessor Accessor, const double NewValue)
	{
		if (NewValue != MassInKgInternal.Get())
		{
			MassInKgInternal.Set(NewValue, this);

			if (RigidBody)
			{
				RigidBody->SetMassInKg(NewValue);
			}
		}
	}

	void rigid_body_component::SetGravityGroupIndex(Eaccessor Accessor, const int64 NewValue)
	{
		if (NewValue != GravityGroupIndexInternal.Get())
		{
			GravityGroupIndexInternal.Set(NewValue, this);

			if (RigidBody)
			{
				RigidBody->SetGravityGroupIndex(NewValue);
			}
		}
	}

	void rigid_body_component::SetMaxAngularVelocityInRadians(Eaccessor Accessor, const double NewValue)
	{
		if (NewValue != MaxAngularVelocityInRadiansInternal.Get())
		{
			MaxAngularVelocityInRadiansInternal.Set(NewValue, this);

			if (RigidBody)
			{
				RigidBody->SetMaxAngularVelocityInRadians(NewValue);
			}
		}
	}

	void rigid_body_component::OnRep_DynamicInternal()
	{
		if (RigidBody)
		{
			RigidBody->SetIsDynamic(DynamicInternal.Get());
		}
	}

	void rigid_body_component::OnRep_MassInKgInternal()
	{
		if (RigidBody)
		{
			RigidBody->SetMassInKg(MassInKgInternal.Get());
		}
	}

	void rigid_body_component::OnRep_GravityGroupIndexInternal()
	{
		if (RigidBody)
		{
			RigidBody->SetGravityGroupIndex(GravityGroupIndexInternal.Get());
		}
	}

	void rigid_body_component::OnRep_MaxAngularVelocityInRadiansInternal()
	{
		if (RigidBody)
		{
			RigidBody->SetMaxAngularVelocityInRadians(MaxAngularVelocityInRadiansInternal.Get());
		}
	}

	void rigid_body_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
		if (!IsValid(TransformComponent))
		{
			return;
		}

		MeshComponent = Entity->GetComponentByType<mesh_component>();
		if ((MeshComponent == nullptr) || (MeshComponent->GetVerseRigidBody() == nullptr))
		{
			TransformComponent = nullptr;
			return;
		}

		// rigid_body_component is just an accessor for settings on the rigid body
		// owned by the mesh_component on the same entity
		RigidBody = MeshComponent->GetVerseRigidBody()->AsShared();
		RigidBody->SetIsDynamic(DynamicInternal.Get());
	}

	void rigid_body_component::OnUninitializingInternal()
	{
		if (RigidBody && RigidBody->IsInScene())
		{
			RigidBody->GetPhysicsScene()->RemoveRigidBody(RigidBody);
			check(!RigidBody->IsInScene());
		}

		RigidBody = nullptr;
		TransformComponent = nullptr;
		MeshComponent = nullptr;

		Super::OnUninitializingInternal();
	}

	void rigid_body_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();
	}

	void rigid_body_component::OnRemovingFromSceneInternal()
	{
		Super::OnRemovingFromSceneInternal();
	}

	void rigid_body_component::OnBeginSimulationInternal()
	{
		Super::OnBeginSimulationInternal();
	}

	void rigid_body_component::OnEndSimulationInternal()
	{
		Super::OnEndSimulationInternal();
	}

	FVerseRigidBody* rigid_body_component::GetVerseRigidBody()
	{
		return RigidBody.Get();
	}

	FTransform rigid_body_component::GetTransform() const
	{
		return TransformComponent ? TransformComponent->GetGlobalFTransform() : FTransform();
	}

} // verse
