// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsReplicationEntityComponent.h"

#include "Component.h"
#include "MeshEntityComponent.h"
#include "ReplicationEntityComponent.h"
#include "TransformEntityComponent.h"

#include "Entity.h"
#include "EntityReplicationUtil.h"
#include "EntityVerseEngineSubsystem.h"

#include "Chaos/PhysicsObject.h"
#include "Engine/World.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/PhysicsReplicationQuantization.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsReplication.h"
#include "Physics/VerseRigidBody.h"

#include "SceneGraph.physics_replication_component.gen.ipp"
#include "SceneGraph.vector_quantization.gen.ipp"
#include "SceneGraph.rotator_quantization.gen.ipp"
#include "SceneGraph.VerseRepMovement.gen.ipp"

// ************************************** BEGIN NET PHYSICS IMPL **************************************

/**
* This component is designed to handle physics replication for Entities.
* 
* Lifecycle:
* When a user calls SetDynamic() via the HasDynamics interface the HasDynamics interface will notify mesh_component via mesh_component::UpdateIsDynamic.
* mesh_component will then create and add a physics_replication_component to its parent entity.
* When physics_replication_component is added it will go through its lifecycle steps until it reaches BeginSimulationInternal
* From BeginSimulationInternal we call physics_replication_component::UpdateIsDynamic with the current value of IsDynamic from the underlying FVerseRigidBody on the mesh_component.
* (Most if not all the time this will be true immediately after adding the component)
* At this point the physics_replication_component begins replicating data to the client to enable Resim (and we also disable TransformComponent replication).
* 
* Whenever a user calls SetDynamic() after this point we will go through HasDynamics->mesh_component->physics_replication_component to either enable/disable replication.
* We currently do not cull this component if a rigid body transitions from IsDynamic = true to IsDynamic = false but that is a future optimization we can investigate.
*/


FOnEntityPhysicsSimulationEvent GOnEntityPhysicsSimulationStarted;
FOnEntityPhysicsSimulationEvent GOnEntityPhysicsSimulationStopped;

namespace PhysicsReplicationEntityComponentCVars
{
	static int32 GatherPhysicsAtPreTickFlush = 1;
	static FAutoConsoleVariableRef CVarGatherPhysicsAtPreTickFlush(
		TEXT("np2.Verse.GatherPhysicsAtPreTickFlush"),
		GatherPhysicsAtPreTickFlush,
		TEXT("Server: gather physics_replication_component replicated movement in UWorld::OnPreTickFlush, right before the net send (1), instead of in its world-less Tick, which runs after the send so the state goes out one server frame late (0)."));
}

namespace verse
{

	PHYSICS_REPLICATION_COMPONENT_IMPL()

	namespace
	{
		FQuantizationProfile MakeEntityQuantizationProfile()
		{
			// Note that VerseRepMovementNetSerializer routes through Iris's FVectorNetQuantize100NetSerializer, which uses Scale = 1 << 7 = 128 (not the decimal 100 in the name)
			FQuantizationProfile Profile;
			Profile.Location = FQuantizationAxisGrid{ /*Scale*/128, /*Bits*/30, false };
			Profile.LinearVelocity = FQuantizationAxisGrid{ /*Scale*/128, /*Bits*/30, false };
			Profile.AngularVelocity = FQuantizationAxisGrid{ /*Scale*/128, /*Bits*/30, false };
			Profile.RotationMode = FQuantizationProfile::ERotationMode::Euler16Bit;
			return Profile;
		}

		void UpdatePhysicsReplicationQuantizationRegistration(physics_replication_component* Comp, bool bShouldBeRegistered)
		{
			if (!Comp || !IsValid(Comp->Entity.Get()))
			{
				return;
			}

			UWorld* World = Comp->GetWorld();
			if (!World)
			{
				return;
			}

			FPhysScene_Chaos* Scene = static_cast<FPhysScene_Chaos*>(World->GetPhysicsScene());
			if (!Scene)
			{
				return;
			}

			FPhysicsReplicationQuantization* Quant = Scene->GetPhysicsReplicationQuantization();
			if (!Quant)
			{
				return;
			}

			mesh_component* MeshComponent = Comp->Entity->GetComponentByType<mesh_component>();
			if (!MeshComponent)
			{
				return;
			}

			FVerseRigidBody* Body = MeshComponent->GetVerseRigidBody();
			if (!Body)
			{
				return;
			}

			// TODO: handle multiple physics objects per mesh_component
			TArray<Chaos::FPhysicsObjectHandle> Objs = Body->GetAllPhysicsObjects();
			const Chaos::FConstPhysicsObjectHandle Handle = Objs.IsEmpty() ? nullptr : static_cast<Chaos::FConstPhysicsObjectHandle>(Objs[0]);
			if (!Handle)
			{
				return;
			}

			if (bShouldBeRegistered)
			{
				// Entity name is stable across server and client for replicated entities, used for debugging
				Quant->RegisterCustomProfile(Handle, MakeEntityQuantizationProfile(), Comp->Entity->GetName());
			}
			else
			{
				Quant->UnregisterHandle(Handle);
			}
		}
	}

	physics_replication_component::physics_replication_component():
		FTickableGameObject(ETickableTickType::Never)
	{

	}

	// The following lifecycle function overrides are a safety mechanism to make sure we don't tick before or after we should.
	void physics_replication_component::OnUninitializingInternal()
	{
		// Notify listeners before uninitializing so they can clean up PT user data
		BroadcastPhysicsSimulationStopped();
		UnbindRigidBodyCallbacks();

		SetTickableTickType(ETickableTickType::Never);
		UpdatePreTickFlushRegistration(/*bShouldBeRegistered*/false);
		Super::OnUninitializingInternal();
	}

	void physics_replication_component::OnRemovingFromSceneInternal()
	{
		SetTickableTickType(ETickableTickType::Never);
		UpdatePreTickFlushRegistration(/*bShouldBeRegistered*/false);
		Super::OnRemovingFromSceneInternal();
	}

	void physics_replication_component::OnBeginSimulationInternal()
	{
		Super::OnBeginSimulationInternal();

#if WITH_SERVER_CODE
		bool IsDynamicStart = false;

		verse::mesh_component* MeshComponent = nullptr;
		if (IsValid(Entity.Get()))
		{
			MeshComponent = Entity->GetComponentByType<verse::mesh_component>();
		}

		if (!MeshComponent)
		{
			return;
		}

		if (FVerseRigidBody* Body = MeshComponent->GetVerseRigidBody())
		{
			IsDynamicStart = Body->GetIsDynamic();
		}

		if (ensure(IsValid(this) && IsValid(Entity.Get()) && Entity->IsInitialized()))
		{
			UpdateIsDynamic(IsDynamicStart);
		}
#endif

		// Notify listeners that an entity physics body has started simulation.
		// FortniteGame uses this to conditionally add PT user data for impulse device interactions.
		BindRigidBodyCallbacks();
		UpdatePublishedPhysicsObject();

		if (IsValid(Entity.Get()))
		{
			const bool bIsServerWorld = UE::Net::EntityReplicationUtil::IsServerWorld(Entity.Get());

			if (verse::mesh_component* MC = Entity->GetComponentByType<verse::mesh_component>())
			{
				if (FVerseRigidBody* Body = MC->GetVerseRigidBody())
				{
					// Earliest point where World and the rigid body are both valid, and the only client
					// chance to register: PostNetReceive runs before the entity is in the scene, so
					// GetWorld() is null there. The condition is a per-world role question, not a
					// build-time one: the server tracks IsDynamic (set above), the client bRepPhysics.
					const bool bShouldRegisterForQuantization = bIsServerWorld ? static_cast<bool>(bSavedDynamic) : bSavedbRepPhysics;
					UpdatePhysicsReplicationQuantizationRegistration(this, bShouldRegisterForQuantization);
				}
			}

			// OnRep_ReplicatedScale may have run before the entity was initialized, so apply it now.
			if (bIsServerWorld == false)
			{
				ApplyReplicatedScale();
			}
		}
	}

	void physics_replication_component::OnEndSimulationInternal()
	{
		// Notify listeners before ending simulation so they can clean up PT user data
		BroadcastPhysicsSimulationStopped();
		UnbindRigidBodyCallbacks();

		SetTickableTickType(ETickableTickType::Never);
		UpdatePreTickFlushRegistration(/*bShouldBeRegistered*/false);

		// Unregister from per-frame physics quantization
		UpdatePhysicsReplicationQuantizationRegistration(this, /*bShouldBeRegistered*/false);

		// Forget the dynamic setup so the next BeginSimulation redoes it: the gather registration,
		// the tickable state and the transform replication switch are all torn down above.
		bSavedDynamic = false;
		bPendingDisableTransformReplication = false;

		Super::OnEndSimulationInternal();
	}

	FVerseRigidBody* physics_replication_component::FindVerseRigidBody() const
	{
		if (IsValid(Entity.Get()))
		{
			if (verse::mesh_component* MeshComponent = Entity->GetComponentByType<verse::mesh_component>())
			{
				return MeshComponent->GetVerseRigidBody();
			}
		}
		return nullptr;
	}

	void physics_replication_component::BindRigidBodyCallbacks()
	{
		UnbindRigidBodyCallbacks();

		if (FVerseRigidBody* Body = FindVerseRigidBody())
		{
			RigidBodyEventHandle = Body->AddOnBodyEventCallback(
				FOnVerseRigidBodyEvent::FDelegate::CreateUObject(this, &physics_replication_component::OnRigidBodyEvent));
			BoundRigidBody = Body->AsWeak();
		}
	}

	void physics_replication_component::UnbindRigidBodyCallbacks()
	{
		if (TSharedPtr<FVerseRigidBody> Body = BoundRigidBody.Pin())
		{
			Body->RemoveOnBodyEventCallback(RigidBodyEventHandle);
		}
		BoundRigidBody.Reset();
		RigidBodyEventHandle.Reset();
	}

	void physics_replication_component::OnRigidBodyEvent(FVerseRigidBody& /*RigidBody*/, EVerseRigidBodyEvent Event, Chaos::FPhysicsObjectHandle PhysicsObject)
	{
		if (Event == EVerseRigidBodyEvent::BodyInstanceDestroying)
		{
			// The body still reports this handle, so a refresh would keep it; retract it before it is freed
			if (PhysicsObject && PhysicsObject == CachedPhysicsObject)
			{
				BroadcastPhysicsSimulationStopped();
			}
			return;
		}

		UpdatePublishedPhysicsObject();
	}

	void physics_replication_component::UpdatePublishedPhysicsObject()
	{
		FVerseRigidBody* Body = FindVerseRigidBody();

		// A cached handle the body no longer owns was freed without a BodyInstanceDestroying event. Never broadcast it.
		if (CachedPhysicsObject && !(Body && Body->OwnsPhysicsObject(CachedPhysicsObject)))
		{
			ensureMsgf(false, TEXT("physics_replication_component: cached physics object was freed without a BodyInstanceDestroying event"));
			CachedPhysicsObject = nullptr;
		}

		const bool bShouldPublish = IsSimulating().IsSet() && Body && Body->GetIsDynamic();
		const Chaos::FPhysicsObjectHandle DesiredHandle = bShouldPublish ? Body->GetPhysicsObject() : nullptr;
		if (DesiredHandle != CachedPhysicsObject)
		{
			BroadcastPhysicsSimulationStopped();
			BroadcastPhysicsSimulationStarted(DesiredHandle);
		}
	}

	void physics_replication_component::BroadcastPhysicsSimulationStarted(Chaos::FPhysicsObjectHandle PhysicsObject)
	{
		if (!PhysicsObject || PhysicsObject == CachedPhysicsObject)
		{
			return;
		}

		CachedPhysicsObject = PhysicsObject;
		GOnEntityPhysicsSimulationStarted.Broadcast(GetWorld(), CachedPhysicsObject);
	}

	void physics_replication_component::BroadcastPhysicsSimulationStopped()
	{
		if (CachedPhysicsObject)
		{
			GOnEntityPhysicsSimulationStopped.Broadcast(GetWorld(), CachedPhysicsObject);
			CachedPhysicsObject = nullptr;
		}
	}

	void physics_replication_component::UpdateIsDynamic(bool IsDynamic)
	{
#if WITH_SERVER_CODE
		// TransformComponent Replication is based on the "dynamicness" of the entity. Dynamic = No TransformComponent Replication.
		if (bSavedDynamic != IsDynamic)
		{
			bSavedDynamic = IsDynamic;

			// Server-side registration for per-frame physics quantization
			UpdatePhysicsReplicationQuantizationRegistration(this, /*bShouldBeRegistered*/IsDynamic);
			if (bSavedDynamic)
			{
				if (Entity)
				{
					// Force a net update on the entity so the current transform is
					// replicated to clients before we disable transform replication.
					if (verse::replication_component* RepComp = Entity->GetComponentByType<verse::replication_component>())
					{
						using namespace UE::Net;
						if (UReplicationSystem* RepSystem = FReplicationSystemUtil::GetReplicationSystem(Entity->GetWorld()))
						{
							if (const UObjectReplicationBridge* Bridge = RepSystem->GetReplicationBridge())
							{
								const FNetRefHandle NetRefHandle = Bridge->GetReplicatedRefHandle(FReplicationSystemUtil::GetNetHandle(Entity));
								if (NetRefHandle.IsValid())
								{
									RepSystem->ForceNetUpdate(NetRefHandle);
								}
							}
						}
					}

					// Defer disabling transform replication to the next Tick
					// so the ForceNetUpdate has a chance to send the current state.
					bPendingDisableTransformReplication = true;
				}
				SetTickableTickType(ETickableTickType::Always);
				UpdatePreTickFlushRegistration(/*bShouldBeRegistered*/true);
			}
			else
			{
				if (Entity)
				{
					if (verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
					{
						TransformComponent->EnableTransformReplication();
					}
				}
				// transform_component is the source of truth for scale again, so late joiners must not apply
				// the last dynamic scale over the replicated transform.
				bReplicatedScaleValid.Set(false, this);
				bPendingDisableTransformReplication = false;
				SetTickableTickType(ETickableTickType::Never);
				UpdatePreTickFlushRegistration(/*bShouldBeRegistered*/false);
			}
		}
#endif
	}

	void physics_replication_component::Tick(float dT)
	{
		if (!IsValid(this) || !IsValid(Entity.Get()) || !Entity->IsInitialized())
		{
			return;
		}

#if WITH_SERVER_CODE
		if (bPendingDisableTransformReplication)
		{
			if (verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
			{
				TransformComponent->DisableTransformReplication();
			}
			bPendingDisableTransformReplication = false;
		}

		if (bSavedDynamic && PhysicsReplicationEntityComponentCVars::GatherPhysicsAtPreTickFlush == 0)
		{
			// Only call if we're dynamic and only on the server
			GatherCurrentMovement();
		}
#endif
	}

	void physics_replication_component::OnPreTickFlush(float DeltaSeconds)
	{
#if WITH_SERVER_CODE
		if (IsValid(this) == false || IsValid(Entity.Get()) == false || Entity->IsInitialized() == false)
		{
			return;
		}

		if (bSavedDynamic && PhysicsReplicationEntityComponentCVars::GatherPhysicsAtPreTickFlush != 0)
		{
			GatherCurrentMovement();
		}
#endif // WITH_SERVER_CODE
	}

	void physics_replication_component::UpdatePreTickFlushRegistration(const bool bShouldBeRegistered)
	{
		if (UWorld* RegisteredWorld = PreTickFlushWorld.Get())
		{
			RegisteredWorld->OnPreTickFlush().Remove(PreTickFlushHandle);
		}
		PreTickFlushHandle.Reset();
		PreTickFlushWorld.Reset();

		if (bShouldBeRegistered == false || IsValid(Entity.Get()) == false)
		{
			return;
		}

		if (UWorld* World = Entity->GetWorld())
		{
			PreTickFlushHandle = World->OnPreTickFlush().AddUObject(this, &physics_replication_component::OnPreTickFlush);
			PreTickFlushWorld = World;
		}
	}

	bool physics_replication_component::GetRigidBodyState(FRigidBodyState& OutState, FName BoneName)
	{
		if (IsValid(Entity.Get()))
		{
			if (verse::mesh_component * MeshComponent = Entity->GetComponentByType<verse::mesh_component>())
			{
				if (FVerseRigidBody* Body = MeshComponent->GetVerseRigidBody())
				{
					FBodyInstance BI = Body->GetBodyInstance();
					return BI.GetRigidBodyState(OutState);
				}
			}
		}

		return false;
	}

	void physics_replication_component::UpdateReplicatePhysicsCondition()
	{
		using namespace UE::Net;

		const FNetHandle NetHandle = FReplicationSystemUtil::GetNetHandle(this);
		if (NetHandle.IsValid())
		{
			FReplicationSystemUtil::SetReplicationCondition(NetHandle, EReplicationCondition::ReplicatePhysics, VerseReplicatedMovement.Get().bRepPhysics);
		}
	}

	void physics_replication_component::PreNetReceive()
	{
		bSavedbRepPhysics = VerseReplicatedMovement.Get().bRepPhysics;
	}

	void physics_replication_component::PostNetReceive()
	{
		if (!bNetCheckedInitialPhysicsState)
		{
			// Initially we need to sync the state regardless of whether bRepPhysics has "changed" since it may not currently match IsSimulatingPhysics().
			SyncReplicatedPhysicsSimulation();
			bSavedbRepPhysics = VerseReplicatedMovement.Get().bRepPhysics;
			bNetCheckedInitialPhysicsState = true;

			// Register for quantization here for the initial state, OnRep_VerseReplicatedMovement
			// will not see a transition because we just set bSavedbRepPhysics to the new value above.
			// TODO: Verify if World is always null here and if this call is therefore superfluous
			UpdatePhysicsReplicationQuantizationRegistration(this, /*bShouldBeRegistered*/bSavedbRepPhysics);
		}
	}

	void physics_replication_component::SyncReplicatedPhysicsSimulation()
	{
		verse::mesh_component* MeshComponent = nullptr;
		if (IsValid(Entity.Get()))
		{
			MeshComponent = Entity->GetComponentByType<verse::mesh_component>();
		}

		if (!MeshComponent)
		{
			return;
		}

		if (IsReplicatingMovement() && !VerseReplicatedMovement.Get().bRepPhysics)
		{
			if (UWorld* World = GetWorld())
			{
				if (FPhysScene* PhysScene = World->GetPhysicsScene())
				{
					if (FPhysicsReplication* PhysicsReplication = static_cast<FPhysicsReplication*>(PhysScene->GetPhysicsReplication()))
					{
						if (FVerseRigidBody* Body = MeshComponent->GetVerseRigidBody())
						{
							TArray<Chaos::FPhysicsObjectHandle> PhysicsObjects = Body->GetAllPhysicsObjects();
							if (!PhysicsObjects.IsEmpty())
							{
								Chaos::FConstPhysicsObjectHandle ConstObj = PhysicsObjects[0];
								PhysicsReplication->RemoveReplicatedTarget(ConstObj);
							}
						}
					}
				}
			}
		}
	}

	void physics_replication_component::GatherCurrentMovement()
	{
		// TODO:
		// Do we need/want to support welding. I'd assume not- it's kinda intrinsic to entities/mesh parts.
		// Allow each mesh_part to specify if they're replicating physics or not. Might be useful in Ragdoll scenarios?
		// Check if this mesh_part is simulating before replicating (See RootPrimComp->IsSimulatingPhysics() in AActor::GatherCurrentMovement)

		bool bFoundInCache = false;
		bool bWasRepMovementModified = false;

		UWorld* World = GetWorld();
		int ServerFrame = 0;

		const bool bPrevRepPhysics = VerseReplicatedMovement.Get().bRepPhysics;

		verse::mesh_component* MeshComponent = nullptr;
		if (IsValid(Entity.Get()))
		{
			MeshComponent = Entity->GetComponentByType<verse::mesh_component>();
		}

		if (!MeshComponent)
		{
			return;
		}

		if (World)
		{
			if (FPhysScene_Chaos* Scene = static_cast<FPhysScene_Chaos*>(World->GetPhysicsScene()))
			{
				if (FVerseRigidBody* Body = MeshComponent->GetVerseRigidBody())
				{
					TArray<Chaos::FPhysicsObjectHandle> PhysObjArray = Body->GetAllPhysicsObjects();

					// TODO: Handle multiple PhysicsObjects inside a single Verse Rigid Body
					// Get the RigidBodyState from the replication cache and fill in our VerseReplicatedMovement struct with the data
					if (!PhysObjArray.IsEmpty())
					{
						if (const FRigidBodyState* FoundState = Scene->GetStateFromReplicationCache(PhysObjArray[0], /*OUT*/ServerFrame))
						{
							if (VerseReplicatedMovement.Get().ServerFrame != ServerFrame)
							{
								FillRepMovement(FoundState, ServerFrame);
								bWasRepMovementModified = true;
							}
							bFoundInCache = true;
						}
					}
				}
			}
		}

		if (!bFoundInCache)
		{
			// fallback to GT data
			FRigidBodyState RBState;
			GetRigidBodyState(RBState);
			FillRepMovement(&RBState, ServerFrame);
			bWasRepMovementModified = true;
		}

		// Transform replication is disabled while dynamic, so scale has to travel with the physics data.
		if (const verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
		{
			const FVector LocalScale = TransformComponent->GetLocalFTransform().GetScale3D();
			if (VerseSpatialMath::ToScalarFVector(ReplicatedScale.Get()).Equals(LocalScale, UE_KINDA_SMALL_NUMBER) == false)
			{
				ReplicatedScale.Set(VerseSpatialMath::FromScalarFVector(LocalScale), this);
			}
			if (bReplicatedScaleValid.Get() == false)
			{
				bReplicatedScaleValid.Set(true, this);
			}
		}

		//if (bPrevRepPhysics != VerseReplicatedMovement.Get().bRepPhysics)
		//{
		//	UpdateReplicatePhysicsCondition();
		//	bWasRepMovementModified = true;
		//}

		//// This is the PushModel. 
		//// Long Term we WANT to use the push model. It's more efficient. But for now it's disabled in SG so we need to use the ReplicationComponent method that Steven has investigated.
		//if (bWasRepMovementModified)
		//{
		//	// Replicate down to Client somehow (how do we do this in Iris)
		//	// Use the ReplicationComponent flow
		//	MARK_PROPERTY_DIRTY_FROM_NAME(verse::mesh_part, ReplicatedMovement, this);
		//}
	}

	void physics_replication_component::FillRepMovement(const FRigidBodyState* FoundState, int ServerFrame)
	{
		TempRepMovement.Location = VerseSpatialMath::FromFVector(static_cast<FVector>(FoundState->Position));
		TempRepMovement.Rotation = static_cast<FVRotation>(FoundState->Quaternion);
		TempRepMovement.LinearVelocity = VerseSpatialMath::FromFVector(static_cast<FVector>(FoundState->LinVel));
		TempRepMovement.AngularVelocity = VerseSpatialMath::FromFVector(static_cast<FVector>(FoundState->AngVel));
		TempRepMovement.bSimulatedPhysicSleep = (FoundState->Flags & ERigidBodyFlags::Sleeping) != 0;
		TempRepMovement.bRepPhysics = true;
		TempRepMovement.ServerFrame = ServerFrame;
		TempRepMovement.TeleportSeq = FoundState->TeleportSeq;

		VerseReplicatedMovement.Set(TempRepMovement, this);
	}

	void physics_replication_component::OnRep_VerseReplicatedMovement()
	{
		const FRepMovement& LocalRepMovement = GetReplicatedMovement();

		if (bSavedbRepPhysics != LocalRepMovement.bRepPhysics)
		{
			// Turn on/off physics sim to match server.
			SyncReplicatedPhysicsSimulation();

			// Client-side registration for per-frame physics quantization
			UpdatePhysicsReplicationQuantizationRegistration(this, /*bShouldBeRegistered*/LocalRepMovement.bRepPhysics);
		}

		if (LocalRepMovement.bRepPhysics)
		{
			// Meat and potatoes. After we get a state from the server send it to the Physics Replication system to determine if we need to resim.
			PostNetReceivePhysicsState();
		}
	}

	void physics_replication_component::OnRep_ReplicatedScale()
	{
		ApplyReplicatedScale();
	}

	void physics_replication_component::OnRep_bReplicatedScaleValid()
	{
		ApplyReplicatedScale();
	}

	void physics_replication_component::ApplyReplicatedScale()
	{
		// Initial replication arrives before the entity is in the scene; OnBeginSimulationInternal applies it then.
		if (bReplicatedScaleValid.Get() == false || IsValid(Entity.Get()) == false || Entity->IsInitialized() == false)
		{
			return;
		}

		const FVector Scale = VerseSpatialMath::ToScalarFVector(ReplicatedScale.Get());

		// The ETransformElements mask on SetLocalFTransform is only honored for editor authoring data;
		// at runtime the full transform is applied. Keep the current translation/rotation explicitly
		// (OnPostPhysicsTick keeps them in sync with the body).
		FTransform LocalTransform = UE::SceneGraphAPI::GetLocalFTransform(Entity.Get());
		if (LocalTransform.GetScale3D().Equals(Scale, UE_KINDA_SMALL_NUMBER) == false)
		{
			LocalTransform.SetScale3D(Scale);
			UE::SceneGraphAPI::SetLocalFTransform(Entity.Get(), LocalTransform);
		}
	}

	void physics_replication_component::PostNetReceivePhysicsState()
	{
		const FRepMovement& ThisReplicatedMovement = GetReplicatedMovement();
		FRigidBodyState NewState;
		ThisReplicatedMovement.CopyTo(NewState, this);
		SetRigidBodyReplicatedTarget(NewState, NAME_None, ThisReplicatedMovement.ServerFrame, ThisReplicatedMovement.ServerPhysicsHandle);
	}

	void physics_replication_component::SetRigidBodyReplicatedTarget(FRigidBodyState& UpdatedState, FName BoneName, int32 ServerFrame, int32 ServerHandle)
	{
		verse::mesh_component* MeshComponent = nullptr;
		if (IsValid(Entity.Get()))
		{
			MeshComponent = Entity->GetComponentByType<verse::mesh_component>();
		}

		if (!MeshComponent)
		{
			return;
		}

		if (UWorld* World = GetWorld())
		{
			if (FPhysScene* PhysScene = World->GetPhysicsScene())
			{
				if (FPhysicsReplication* PhysicsReplication = static_cast<FPhysicsReplication*>(PhysScene->GetPhysicsReplication()))
				{
					if (FVerseRigidBody* Body = MeshComponent->GetVerseRigidBody())
					{
						TArray<Chaos::FPhysicsObjectHandle> PhysObjArray = Body->GetAllPhysicsObjects();
						if (!PhysObjArray.IsEmpty())
						{
							// Hand the data off to replication and let it work its magic.
							PhysicsReplication->SetReplicatedTarget(PhysObjArray[0], UpdatedState, ServerFrame, EPhysicsReplicationMode::Resimulation);
						}
					}
				}
			}
		}
	}
}

// ************************************** END NET PHYSICS IMPL **************************************