// Copyright Epic Games, Inc. All Rights Reserved.
#include "Physics/VerseRigidBody.h"

#include "Chaos/PhysicsObjectInterface.h"
#include "Containers/Array.h"
#include "Entity.h"
#include "ExecutionManager.h"
#include "MassEngineTypes.h"
#include "EntityMassHelper.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "Physics/PhysicsReplicationCache.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Physics/VersePhysicsScene.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TransformEntityComponent.h"

namespace verse
{
	namespace VerseRigidBody::Private
	{
		bool bEnableInitializationInMass = false;
		
		FAutoConsoleVariableRef CVarEnableBodyInstancesInitializationInMass(
			TEXT("SceneGraph.EnableBodyInstancesInitializationInMass"),
			bEnableInitializationInMass,
			TEXT("All body instances added to the scene will be initialized by Mass processors."
				" Set before bodies are created; toggling it at runtime leaves existing bodies with stale Mass physics fragments."));
	} // VerseRigidBody::Private

	constexpr double VerseRigidBodyTransformEqualityTolerance = UE_SMALL_NUMBER;

	// Remove any zero scales from the transform to be valid for physics
	FTransform3d GetValidRigidBodyTransform(UObject* InOwner, ECollisionEnabled::Type InCollisionEnabled, const FTransform3d& InTransform)
	{
		const FVector& Scale = InTransform.GetScale3D();
		if ((InCollisionEnabled != ECollisionEnabled::NoCollision) && (FMath::IsNearlyZero(Scale.X) || FMath::IsNearlyZero(Scale.Y) || FMath::IsNearlyZero(Scale.Z)))
		{
			const FVector NewScale = FVector(
				FMath::IsNearlyZero(Scale.X) ? UE_KINDA_SMALL_NUMBER : Scale.X,
				FMath::IsNearlyZero(Scale.Y) ? UE_KINDA_SMALL_NUMBER : Scale.Y,
				FMath::IsNearlyZero(Scale.Z) ? UE_KINDA_SMALL_NUMBER : Scale.Z);

			UE_LOGF(LogPhysics, Warning, "`%ls` scale contains zeroes which is not supported when collision is enabled. Adjusting Scale: %ls -> %ls", *GetNameSafe(InOwner), *Scale.ToString(), *NewScale.ToString());

			return FTransform3d(InTransform.GetRotation(), InTransform.GetLocation(), NewScale);
		}

		return InTransform;
	}

	bool ExtractIsCollidable(ECollisionEnabled::Type CollisionEnabled)
	{
		// TODO: Probe support
		switch (CollisionEnabled)
		{
		case ECollisionEnabled::PhysicsOnly:
			return true;
		case ECollisionEnabled::QueryAndPhysics:
			return true;
		}
		return false;
	}

	bool ExtractIsQueryable(ECollisionEnabled::Type CollisionEnabled)
	{
		switch (CollisionEnabled)
		{
		case ECollisionEnabled::QueryOnly:
			return true;
		case ECollisionEnabled::QueryAndPhysics:
			return true;
		case ECollisionEnabled::QueryAndProbe:
			return true;
		}
		return false;
	}

	// TODO: Probe support
	ECollisionEnabled::Type MakeCollisionEnabled(bool bIsCollidable, bool bIsQueryable)
	{
		if (bIsCollidable && bIsQueryable)
		{
			return ECollisionEnabled::QueryAndPhysics;
		}
		if (bIsCollidable && !bIsQueryable)
		{
			return ECollisionEnabled::PhysicsOnly;
		}
		if (!bIsCollidable && bIsQueryable)
		{
			return ECollisionEnabled::QueryOnly;
		}
		return ECollisionEnabled::NoCollision;
	}

	void ApplyInteractableCollisionChannelHack(FBodyInstance& BodyInstance)
	{
		// Add interaction trace collision
		// TODO: Remove this when we have figured out how we want collision channels to
		// work, and specifically how interactable_component traces should detect
		// interactable objects, whilst also allowing interactable objects to not
		// block movement, weapons, etc.
		BodyInstance.SetResponseToChannel(ECC_GameTraceChannel1 /*FCC_Trace_Interaction*/, ECR_Block);
	}

	void UpdateCollisionSettingsFragment(FVerseRigidBody& VerseRigidBody)
	{
		// Both conditions match the gate in InitBodyInstance, which is what decides whether this entity has Mass physics fragments at all.
		// Other paths in this file are not gated the same way, so this is not a file-wide invariant.
		// Assumes the switch is set before bodies are created and not toggled afterwards:
		// nothing re-authors this fragment for bodies that already exist, so a mid-session flip would leave their Mass values stale.
		if (!VerseRigidBody::Private::bEnableInitializationInMass || !UE::SceneGraphAPI::Mass::IsMassEnabled())
		{
			return;
		}

		verse::entity* Entity = VerseRigidBody.GetOwner()->GetEntity();

		FMassPhysicsCollisionSettingsFragment CollisionSettingsFragment;
		CollisionSettingsFragment.CollisionResponse = VerseRigidBody.GetCollisionResponseToChannels();
		CollisionSettingsFragment.CollisionType = VerseRigidBody.GetCollisionEnabled();
		CollisionSettingsFragment.bCanAffectNavigation = VerseRigidBody.GetCanAffectNavigation();

		UE_LOGF(LogMassEngine, Verbose, "Updating collision settings for '%ls' with collision type '%ls', can affect navigation '%s'"
			, *GetNameSafe(VerseRigidBody.GetOwner()->GetEntity())
			, *UEnum::GetValueAsString(CollisionSettingsFragment.CollisionType)
			, CollisionSettingsFragment.bCanAffectNavigation ? "true" : "false");

		UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(Entity, FInstancedStruct::Make(MoveTemp(CollisionSettingsFragment)));
	}

	void FVerseRigidBody::AddReferencedObjects(UObject* InOwner, FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(BodySetup, InOwner);
		if (FBodyInstance* BodyInstance = SharedBodyInstance.Get())
		{
			Collector.AddPropertyReferences(FBodyInstance::StaticStruct(), BodyInstance, InOwner);
		}
	}

	void FVerseRigidBody::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(FVerseRigidBody));
		if (SharedBodyInstance.IsValid())
		{
			// This appears to never be shared with other instances, modify if that changes
			CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(FBodyInstance) + sizeof(SharedPointerInternals::TReferenceControllerBase<ESPMode::ThreadSafe>));
			SharedBodyInstance->GetBodyInstanceResourceSizeEx(CumulativeResourceSize);
		}
		if (ChaosUserData.IsValid())
		{
			// This appears to never be shared with other instances
			CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(FEntityComponentChaosData) + sizeof(SharedPointerInternals::TReferenceControllerBase<ESPMode::ThreadSafe>));
		}
	}

	FVerseRigidBodySharedPtr FVerseRigidBody::Make(TNotNull<component*> InOwner, UBodySetup* BodySetup, IPhysicsBodyInstanceOwner* BodyInstanceOwner)
	{
		FVerseRigidBody* Body = nullptr;
		if (ensure(BodySetup != nullptr) && ensure(BodyInstanceOwner != nullptr))
		{
			Body = new FVerseRigidBody(InOwner, BodySetup, BodyInstanceOwner);
		}
		return FVerseRigidBodySharedPtr(Body);
	}

	FVerseRigidBody::FVerseRigidBody(TNotNull<component*> InOwner, UBodySetup* InBodySetup, IPhysicsBodyInstanceOwner* InBodyInstanceOwner)
		: Owner(InOwner)
		, PhysicsScene()
		, SharedBodyInstance(MakeShared<FBodyInstance>())
		, BodySetup(InBodySetup)
		, BodyInstanceOwner(InBodyInstanceOwner)
		, ChaosUserData(MakeShared<FEntityComponentChaosData>(InOwner))
	{
		FBodyInstance& BodyInstance = GetBodyInstance();

		// The initial collision profile comes from the settings in the mesh editor, stored on DefaultInstance
		if (BodySetup != nullptr)
		{
			if (BodySetup->DefaultInstance.GetCollisionProfileName() != UCollisionProfile::CustomCollisionProfileName)
			{
				BodyInstance.SetCollisionProfileName(BodySetup->DefaultInstance.GetCollisionProfileName());
			}
			else
			{
				BodyInstance.SetResponseToChannels(BodySetup->DefaultInstance.GetResponseToChannels());
				BodyInstance.SetObjectType(BodySetup->DefaultInstance.GetObjectType());
			}
		}

		BodyInstance.SetInstanceNotifyRBCollision(true);
	}

	FVerseRigidBody::~FVerseRigidBody()
	{
		// We should have been removed from the scene prior to deletion
		check(!IsInScene());
		check(!GetBodyInstance().IsValidBodyInstance());
	}

	bool FVerseRigidBody::IsInScene() const
	{
		return (PhysicsScene != nullptr);
	}

	FVersePhysicsScene* FVerseRigidBody::GetPhysicsScene() const
	{
		return PhysicsScene;
	}

	void FVerseRigidBody::AddToScene(FVersePhysicsScene* InPhysicsScene, const FTransform3d& InTransform)
	{
		// TODO: Allow adding to multiple scenes
		if (IsInScene() && (PhysicsScene != InPhysicsScene))
		{
			RemoveFromScene();
		}

		if (!IsInScene() && (InPhysicsScene != nullptr))
		{
			PhysicsScene = InPhysicsScene;
			BodyTransform = InTransform;
			UpdateBodyInstance();
		}
	}

	void FVerseRigidBody::RemoveFromScene()
	{
		if (IsInScene())
		{
			TermBodyInstance();
			PhysicsScene = nullptr;
		}
	}

	ECollisionEnabled::Type FVerseRigidBody::GetCollisionEnabled() const
	{
		return GetBodyInstance().GetCollisionEnabled();
	}

	ECollisionChannel FVerseRigidBody::GetCollisionChannel() const
	{
		return GetBodyInstance().GetObjectType();
	}

	const FCollisionResponseContainer& FVerseRigidBody::GetCollisionResponseToChannels() const
	{
		return GetBodyInstance().GetResponseToChannels();
	}

	TArray<Chaos::FPhysicsObject*> FVerseRigidBody::GetAllPhysicsObjects() const
	{
		const FBodyInstance& BodyInstance = GetBodyInstance();
		if (BodyInstance.IsValidBodyInstance())
		{
			return { BodyInstance.GetPhysicsActor()->GetPhysicsObject() };
		}
		return {};
	}

	Chaos::FPhysicsObject* FVerseRigidBody::GetPhysicsObject() const
	{
		const FBodyInstance& BodyInstance = GetBodyInstance();
		return BodyInstance.IsValidBodyInstance() ? BodyInstance.GetPhysicsActor()->GetPhysicsObject() : nullptr;
	}

	bool FVerseRigidBody::OwnsPhysicsObject(const Chaos::FPhysicsObject* InPhysicsObject) const
	{
		if (InPhysicsObject == nullptr)
		{
			return false;
		}

		const FBodyInstance& BodyInstance = GetBodyInstance();
		return BodyInstance.IsValidBodyInstance() && (BodyInstance.GetPhysicsActor()->GetPhysicsObject() == InPhysicsObject);
	}

	IPhysicsProxyBase* FVerseRigidBody::GetPhysicsProxy() const
	{
		return GetBodyInstance().GetPhysicsActor();
	}

	void FVerseRigidBody::UpdateBodyInstance()
	{
		// BodyInstance should handle registration/unregistration of the physics body
		// when settings are changed to require it, but there are a couple problems:
		//	-	it only works for components
		//	-	some state/settings (e.g., transform, velocity) are stored on the 
		//		physics body and cannot be determined without asking the owning object.
		//		In addition, Chaos proxies are destroyed when unregistered.
		//
		// For now we just keep a copy of the transform, but a more general
		// solution would be better. E.g., the system should keep the physics
		// body around so it can store updated state, but can be unregistered
		// and re-registered.
		
		// Init or Term the body instance based on whether we should be in the simulation
		bool bWantBody = IsInScene() && (GetCollisionEnabled() != ECollisionEnabled::NoCollision);
		bool bHaveBody = GetBodyInstance().IsValidBodyInstance();
		if (bWantBody && !bHaveBody)
		{
			InitBodyInstance();
		}
		else if (!bWantBody && bHaveBody)
		{
			TermBodyInstance();
		}

		if (bWantBody)
		{
			UpdateCollisionSettingsFragment(*this);
		}
	}

	void FVerseRigidBody::InitBodyInstance()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVerseRigidBody::InitBodyInstance);

		check(PhysicsScene != nullptr);

		FBodyInstance& BodyInstance = GetBodyInstance();

		if (BodyInstance.IsValidBodyInstance())
		{
			return;
		}

		//
		// TODO: This just reuses as much code as possible for now, but could be 
		// greatly simplified if we move away from BodySetup
		//

		if ((PhysicsScene == nullptr) || (PhysicsScene->GetFPhysScene() == nullptr))
		{
			return;
		}

		if (!IsValid(BodySetup))
		{
			return;
		}

		// Initialization may be deferred to Mass so assigning the values now since
		// external calls must be able to access the BodySetup (e.g., GetCollidable from has_collision interface)
		BodyInstance.BodySetup = BodySetup;

		ApplyInteractableCollisionChannelHack(BodyInstance);

		if (VerseRigidBody::Private::bEnableInitializationInMass && UE::SceneGraphAPI::Mass::IsMassEnabled())
		{
			verse::entity* Entity = GetOwner()->GetEntity();

			FMassPhysicsBodyInstanceFragment BodyFragment(SharedBodyInstance.ToSharedRef());
			BodyFragment.BodyInstanceOwnerObject = GetOwner();
			BodyFragment.ChaosUserDefinedEntity = ChaosUserData;

			UE::SceneGraphAPI::Mass::AddFragmentInstance(Entity, FInstancedStruct::Make(MoveTemp(BodyFragment)));
			if (BodyInstance.bSimulatePhysics)
			{
				ensureMsgf(!bStrictlyStatic, TEXT("Inconsistent values: body can't be simulated if set as strictly static"));
				UE::SceneGraphAPI::Mass::AddTag<FMassPhysicsSimulatedBodyTag>(Entity);
			}
			if (!bStrictlyStatic)
			{
				UE::SceneGraphAPI::Mass::AddTag<FMassPhysicsDynamicBodyTag>(Entity);
			}
			return;
		}

		// Here we make sure we don't have zero scale. This still results in a body being made and placed in
		// world (very small) but is consistent with a body scaled to zero.
		const FTransform3d ValidatedBodyTransform = GetValidRigidBodyTransform(Owner, BodyInstance.GetCollisionEnabled(), BodyTransform);

		// Create the body.
		// @Todo figure out if we want to expose similar concept as mobility
		const FInitBodySpawnParams SpawnParams(
			false,		// bStaticPhysics
			false);		// bPhysicsTypeDeterminesSimulation

		BodyInstance.InitBody(BodySetup, ValidatedBodyTransform,
			nullptr,	// PrimitiveComponent 
			Owner,		// SourceObject
			PhysicsScene->GetFPhysScene(),
			SpawnParams,
			BodyInstanceOwner);

		if (Chaos::FSingleParticlePhysicsProxy* ProxyHandle = BodyInstance.GetPhysicsActor())
		{
			TArray<Chaos::FPhysicsObjectHandle> PhysicsObjects{ ProxyHandle->GetPhysicsObject() };
			FLockedWritePhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockWrite(PhysicsObjects);
			Interface->SetUserDefinedEntity(PhysicsObjects, ChaosUserData.Get());

			PhysicsScene->RegisterProxy(ProxyHandle, this);
		}
	}

	void FVerseRigidBody::TermBodyInstance()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVerseRigidBody::TermBodyInstance);

		// Remove Mass fragments/tags unconditionally - they may have been added by InitBodyInstance's early-return path (deferred to Mass)
		// before InitBody was called, so they can exist even when IsValidBodyInstance() is false.
		verse::entity* Entity = GetOwner()->GetEntity();
		UE::SceneGraphAPI::Mass::RemoveElements<FMassPhysicsCollisionSettingsFragment, FMassPhysicsBodyInstanceFragment, FMassPhysicsSimulatedBodyTag, FMassPhysicsDynamicBodyTag>(Entity);

		FBodyInstance& BodyInstance = GetBodyInstance();

		// Always unregister the proxy from ValidProxies regardless of body instance validity.
		// If IsValidBodyInstance() is false when TermBodyInstance is called, the proxy would
		// remain in ValidProxies after its memory is freed, causing IsValidProxy() to crash
		// when collision events are dispatched on the game thread.
		if (Chaos::FSingleParticlePhysicsProxy* ProxyHandle = BodyInstance.GetPhysicsActor())
		{
			PhysicsScene->UnregisterProxy(ProxyHandle);

			TArray<Chaos::FPhysicsObjectHandle> PhysicsObjects{ ProxyHandle->GetPhysicsObject() };
			FLockedWritePhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockWrite(PhysicsObjects);
			Interface->SetUserDefinedEntity(PhysicsObjects, nullptr);
		}

		if (BodyInstance.IsValidBodyInstance())
		{
			// We tell the BodyInstance to shut down the physics-engine data.
			BodyInstance.TermBody();
		}
	}

	void FVerseRigidBody::SetTransform(const FTransform3d& InTransform)
	{
		if (!bInPostPhysicsTick)
		{
			if (!BodyTransform.Equals(InTransform, VerseRigidBodyTransformEqualityTolerance))
			{
				FBodyInstance& BodyInstance = GetBodyInstance();
				BodyTransform = InTransform;
				BodyInstance.SetBodyTransform(BodyTransform, ETeleportType::ResetPhysics);
				BodyInstance.UpdateBodyScale(BodyTransform.GetScale3D());
			}
		}
	}

	void FVerseRigidBody::UpdateTransform(const FTransform3d& InTransform)
	{
		if (!bInPostPhysicsTick)
		{
			if (!BodyTransform.Equals(InTransform, VerseRigidBodyTransformEqualityTolerance))
			{
				FBodyInstance& BodyInstance = GetBodyInstance();
				BodyTransform = InTransform;
				BodyInstance.SetBodyTransform(BodyTransform, ETeleportType::TeleportPhysics);
				BodyInstance.UpdateBodyScale(BodyTransform.GetScale3D());
			}
		}
	}

	bool FVerseRigidBody::IsSleeping() const
	{
		const FBodyInstance& BodyInstance = GetBodyInstance();
		return IsInScene() && BodyInstance.IsInstanceSimulatingPhysics() && !BodyInstance.IsInstanceAwake();
	}

	bool FVerseRigidBody::GetIsDynamic() const
	{
		// Note that we don't return IsInstanceSimulatingPhysics since it will not return a consistent
		// value after calling SetIsDynamic if the initialization was not completed yet.
		return GetBodyInstance().bSimulatePhysics;
	}

	void FVerseRigidBody::SetIsDynamic(const bool bInIsDynamic)
	{
		FBodyInstance& BodyInstance = GetBodyInstance();
		BodyInstance.bStartAwake = true;
		BodyInstance.SetInstanceSimulatePhysics(bInIsDynamic);

		UE_CLOGF(bInIsDynamic && bStrictlyStatic, LogPhysics, Log
			, "Unexpected request: body can't be simulated if set as strictly static (no mesh parts in the mesh_component; might be due to an obsolete rigid_body_component)."
			" The current implementation doesn't support that scenario so if this is needed we need to re-initialize the body instance");

		if (PhysicsScene)
		{
			verse::entity* Entity = GetOwner()->GetEntity();
			if (bInIsDynamic)
			{
				PhysicsScene->AddDynamicRigidBody(AsShared());
				UE::SceneGraphAPI::Mass::AddTag<FMassPhysicsSimulatedBodyTag>(Entity);
			}
			else
			{
				PhysicsScene->RemoveDynamicRigidBody(AsShared());
				UE::SceneGraphAPI::Mass::RemoveTag<FMassPhysicsSimulatedBodyTag>(Entity);
			}
		}
	}

	void FVerseRigidBody::SetIsCollidable(bool bInEnabled)
	{
		FBodyInstance& BodyInstance = GetBodyInstance();
		const ECollisionEnabled::Type CollisionEnabled = BodyInstance.GetCollisionEnabled();
		const ECollisionEnabled::Type NewCollisionEnabled = MakeCollisionEnabled(bInEnabled, ExtractIsQueryable(CollisionEnabled));
		if (CollisionEnabled != NewCollisionEnabled)
		{
			BodyInstance.SetCollisionEnabled(NewCollisionEnabled);
			UpdateBodyInstance();
		}
	}

	void FVerseRigidBody::SetIsQueryable(bool bInEnabled)
	{
		FBodyInstance& BodyInstance = GetBodyInstance();
		const ECollisionEnabled::Type CollisionEnabled = BodyInstance.GetCollisionEnabled();
		const ECollisionEnabled::Type NewCollisionEnabled = MakeCollisionEnabled(ExtractIsCollidable(CollisionEnabled), bInEnabled);
		if (CollisionEnabled != NewCollisionEnabled)
		{
			BodyInstance.SetCollisionEnabled(NewCollisionEnabled);
			UpdateBodyInstance();
		}
	}

	void FVerseRigidBody::SetIsStrictlyStatic(bool bInStrictlyStatic)
	{
		bStrictlyStatic = bInStrictlyStatic;
	}

	void FVerseRigidBody::SetCollisionProfile(ECollisionChannel InChannel, const FCollisionResponseContainer& InResponses)
	{
		FBodyInstance& BodyInstance = GetBodyInstance();
		BodyInstance.SetObjectType(InChannel);
		BodyInstance.SetResponseToChannels(InResponses);

		ApplyInteractableCollisionChannelHack(BodyInstance);

		// UpdateBodyInstance doesn't need to be called, but we need to update our collision settings fragment
		UpdateCollisionSettingsFragment(*this);
	}

	void FVerseRigidBody::SetCanAffectNavigation(bool bInCanAffectNavigation)
	{
		if (bCanAffectNavigation == bInCanAffectNavigation)
		{
			return;
		}

		bCanAffectNavigation = bInCanAffectNavigation;

		// Re-author the collision settings fragment where Mass physics initialization is on; the call is a no-op otherwise.
		// When it does run, the const-shared swap also re-triggers navigation evaluation:
		// the deinitializer unregisters the entity and clears its evaluated tag, so it is re-registered with the new value.
		UpdateCollisionSettingsFragment(*this);
	}

	double FVerseRigidBody::GetMassInKg() const
	{
		return GetBodyInstance().GetBodyMass();
	}

	void FVerseRigidBody::SetMassInKg(const double NewValue)
	{
		GetBodyInstance().SetMassOverride(NewValue, true);
	}

	FVector FVerseRigidBody::GetGlobalMassTranslation() const
	{
		return GetBodyInstance().GetCOMPosition();
	}

	void FVerseRigidBody::SetGlobalMassTranslation(const FVector NewValue)
	{
		FPhysicsCommand::ExecuteWrite(GetBodyInstance().GetPhysicsActor(), [&](const FPhysicsActorHandle& Actor)
		{
			if (FPhysicsInterface::IsRigidBody(Actor))
			{
				FTransform ComTransform = FPhysicsInterface::GetComTransform_AssumesLocked(Actor);
				const FTransform ComTransformLocal = FPhysicsInterface::GetComTransformLocal_AssumesLocked(Actor);
				ComTransform.SetTranslation(NewValue);
				const FTransform GlobalPose = ComTransformLocal.Inverse() * ComTransform;
				FPhysicsInterface::SetGlobalPose_AssumesLocked(Actor, GlobalPose);
			}
		});

		// Notify physics replication that we have forced a transform change. No-op on clients.
		if (FPhysScene* Scene = GetBodyInstance().GetPhysicsScene())
		{
			FPhysicsReplicationCache::RegisterTeleport(GetBodyInstance().GetPhysicsActor(), Scene);
		}
	}

	FVector FVerseRigidBody::GetLocalMassTranslation() const
	{
		FTransform ComTransformLocal;
		FPhysicsCommand::ExecuteRead(GetBodyInstance().GetPhysicsActor(), [&](const FPhysicsActorHandle& Actor)
		{
			if (FPhysicsInterface::IsRigidBody(Actor))
			{
				ComTransformLocal = FPhysicsInterface::GetComTransformLocal_AssumesLocked(Actor);
			}
		});
		return ComTransformLocal.GetTranslation();
	}

	void FVerseRigidBody::SetLocalMassTranslation(const FVector NewValue)
	{
		FPhysicsCommand::ExecuteWrite(GetBodyInstance().GetPhysicsActor(), [&](const FPhysicsActorHandle& Actor)
		{
			if (FPhysicsInterface::IsRigidBody(Actor))
			{
				FTransform ComTransformLocal = FPhysicsInterface::GetComTransformLocal_AssumesLocked(Actor);
				ComTransformLocal.SetTranslation(NewValue);
				FPhysicsInterface::SetComTransformLocal_AssumesLocked(Actor, ComTransformLocal);
			}
		});
	}

	FVector FVerseRigidBody::GetInertia() const
	{
		return GetBodyInstance().GetBodyInertiaTensor();
	}

	void FVerseRigidBody::SetInertia(const FVector NewValue)
	{
		FPhysicsCommand::ExecuteWrite(GetBodyInstance().GetPhysicsActor(), [&](const FPhysicsActorHandle& Actor)
		{
			if (FPhysicsInterface::IsRigidBody(Actor))
			{
				FPhysicsInterface::SetLocalInertiaTensor_AssumesLocked(Actor, NewValue);
			}
		});
	}

	FQuat FVerseRigidBody::GetRotationOfMass() const
	{
		return GetBodyInstance().GetMassSpaceLocal().GetRotation();
	}

	void FVerseRigidBody::SetRotationOfMass(const FQuat NewValue)
	{
		// TODO
		ensureMsgf(false, TEXT("Unimplemented"));
	}

	FVector FVerseRigidBody::GetGlobalTranslation() const
	{
		return GetBodyInstance().GetUnrealWorldTransform().GetTranslation();
	}

	void FVerseRigidBody::SetGlobalTranslation(const FVector NewValue)
	{
		FBodyInstance& BodyInstance = GetBodyInstance();
		FTransform Transform = BodyInstance.GetUnrealWorldTransform();
		Transform.SetTranslation(NewValue);
		BodyInstance.SetBodyTransform(Transform, ETeleportType::TeleportPhysics);
	}

	FQuat FVerseRigidBody::GetGlobalRotation() const
	{
		return GetBodyInstance().GetUnrealWorldTransform().GetRotation();
	}

	void FVerseRigidBody::SetGlobalRotation(const FQuat NewValue)
	{
		FBodyInstance& BodyInstance = GetBodyInstance();
		FTransform Transform = BodyInstance.GetUnrealWorldTransform();
		Transform.SetRotation(NewValue);
		BodyInstance.SetBodyTransform(Transform, ETeleportType::TeleportPhysics);
	}

	FVector FVerseRigidBody::GetLinearVelocity() const
	{
		return GetBodyInstance().GetUnrealWorldVelocity();
	}

	void FVerseRigidBody::SetLinearVelocity(const FVector NewValue)
	{
		GetBodyInstance().SetLinearVelocity(NewValue, false);
	}

	FVector FVerseRigidBody::GetAngularVelocity() const
	{
		return GetBodyInstance().GetUnrealWorldAngularVelocityInRadians();
	}

	void FVerseRigidBody::SetAngularVelocity(const FVector NewValue)
	{
		GetBodyInstance().SetAngularVelocityInRadians(NewValue, false);
	}

	void FVerseRigidBody::SetGravityGroupIndex(const int64 NewValue)
	{
		GetBodyInstance().SetGravityGroupIndex(NewValue);
	}

	void FVerseRigidBody::SetMaxAngularVelocityInRadians(const double NewValue)
	{
		GetBodyInstance().SetMaxAngularVelocityInRadians(NewValue, false, true);
	}

	void FVerseRigidBody::AddLinearImpulse(const FVector& LinearImpulseVector)
	{
		GetBodyInstance().AddImpulse(LinearImpulseVector, false);
	}

	void FVerseRigidBody::AddAngularImpulse(const FVector& AngularImpulseVector)
	{
		GetBodyInstance().AddAngularImpulseInRadians(AngularImpulseVector, false);
	}

	FPhysicsActorHandle FVerseRigidBody::GetPhysicsActor()
	{
		return GetBodyInstance().GetPhysicsActor();
	}

	TObjectPtr<const UBodySetup> FVerseRigidBody::GetBodySetup() const
	{
		return BodySetup;
	}

	void FVerseRigidBody::VisitOverlaps(const FTransform3d& InTransform, const FOverlapHitFunctorRef& OverlapVisitor)
	{
		if (!GetBodyInstance().IsValidBodyInstance())
		{
			return;
		}

		PhysicsScene->OverlapRigidBody(this, InTransform, InTransform,
			[&OverlapVisitor](const overlap_hit& Hit)
			{
				OverlapVisitor(Hit);
			});
	}

	void FVerseRigidBody::OnPostPhysicsTick()
	{
		const FBodyInstance& BodyInstance = GetBodyInstance();
		if (BodyInstance.IsValidBodyInstance()
			&& IsValid(Owner)
			&& ensureMsgf(BodyInstance.bSimulatePhysics, TEXT("[%hs] should only be called on dynamic body instances"), __FUNCTION__))
		{
			if (transform_component* TransformComponent = Owner->GetEntity()->GetComponentByType<transform_component>())
			{
				TGuardValue Guard(bInPostPhysicsTick, true);

				BodyTransform = BodyInstance.GetUnrealWorldTransform();
				BodyTransform.SetScale3D(TransformComponent->GetGlobalFTransform().GetScale3D());

				TransformComponent->SetGlobalFTransform(BodyTransform);
			}
		}
	}

	FDelegateHandle FVerseRigidBody::AddOnCollisionCallback(const TFunction<void(FVerseRigidBody* RigidBody, const Chaos::FCollisionEventData&)>& InOnCollisionCallback)
	{
		return OnCollisionCallback.AddLambda(InOnCollisionCallback);
	}

	void FVerseRigidBody::SetPhysicalMaterialOverride(UPhysicalMaterial* InPhysicalMaterialOverride)
	{
		GetBodyInstance().SetPhysMaterialOverride(InPhysicalMaterialOverride);
	}

	void FVerseRigidBody::OnCollision(const Chaos::FCollisionEventData& CollisionEventData)
	{
		OnCollisionCallback.Broadcast(this, CollisionEventData);
	}

	void FVerseRigidBody::NotifyHadContactThisFrame()
	{
		if (PhysicsScene != nullptr)
		{
			PhysicsScene->NotifyBodyHadContactThisFrame(this);
		}
	}
}
