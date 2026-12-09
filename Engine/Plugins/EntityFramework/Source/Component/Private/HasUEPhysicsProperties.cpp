// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HasUEPhysicsProperties.h"

#include "SceneGraph.has_ue_physics_properties.gen.ipp"
#include "SceneGraph.has_ue_physics_properties_impl.gen.ipp"
#include "SceneGraph.ue_phys_sleep_type.gen.ipp"

#include "AutoRTFM.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "EntityReplicationUtil.h"
#include "HasCollisionInterface.h"
#include "MeshEntityComponent.h"
#include "MeshPart.h"
#include "MeshPartPhysicsAssociation.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/PhysicsReplicationCache.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Physics/VerseRigidBody.h"
#include "SceneGraphNetAPI.h"
#include "VerseSpatialMath.h"
#include "VerseString.h"
#include <limits>

static TAutoConsoleVariable<bool> CVarClientGravityDesyncFix(
	TEXT("Physics.ClientGravityDesyncFix"),
	true, // default value (1 = on, 0 = off)
	TEXT("Enables/disables fix for gravity desync between client and server. 0=off, 1=on"),
	ECVF_Default
);

namespace verse
{
	HAS_UE_PHYSICS_PROPERTIES_IMPL_IMPL();

	void has_ue_physics_properties_impl::OnInitializedInternal(TNonNullPtr<mesh_part> InOwner)
	{
		Owner = InOwner;

		// Replicate ourselves
		if (TObjectPtr<mesh_component> MeshComponent = Owner->GetOwner())
		{
			UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(MeshComponent, this);
		}

		if (bPendingCollisionProfileNameRep)
		{
			bPendingCollisionProfileNameRep = false;
			OnRep_CollisionProfileNameInternal();
		}

		if (bPendingGravityEnabledRep)
		{
			bPendingGravityEnabledRep = false;
			OnRep_GravityEnabledInternal();
		}

		if (bPendingGravityGroupIndexRep)
		{
			bPendingGravityGroupIndexRep = false;
			OnRep_GravityGroupIndexInternal();
		}

		if (bPendingLinearEtherDragRep)
		{
			bPendingLinearEtherDragRep = false;
			OnRep_LinearEtherDragInternal();
		}

		if (bPendingMassOverrideRep)
		{
			bPendingMassOverrideRep = false;
			OnRep_MassOverrideInternal();
		}

		if (bPendingMaxAngularVelocityDegsRep)
		{
			bPendingMaxAngularVelocityDegsRep = false;
			OnRep_MaxAngularVelocityDegsInternal();
		}

		if (bPendingOverridesMaxAngularVelocityRep)
		{
			bPendingOverridesMaxAngularVelocityRep = false;
			OnRep_OverridesMaxAngularVelocityInternal();
		}

		if (bPendingSleepTypeRep)
		{
			bPendingSleepTypeRep = false;
			OnRep_SleepTypeInternal();
		}

		if (bPendingStartAwakeRep)
		{
			bPendingStartAwakeRep = false;
			OnRep_StartAwakeInternal();
		}

		if (bPendingUECollisionMaterialRep)
		{
			bPendingUECollisionMaterialRep = false;
			OnRep_UE_CollisionMaterialInternal();
		}

		if (bPendingUseCCDRep)
		{
			bPendingUseCCDRep = false;
			OnRep_UseCCDInternal();
		}

		if (bPendingUpdateMassProperties)
		{
			bPendingUpdateMassProperties = false;
			UpdateMassPropertiesImpl();
		}
	}

	void has_ue_physics_properties_impl::OnBeginSimulationInternal()
	{
		// The physics actor should be valid by now, so we need to set some values before the gets.
		// Safe in closed: physics scene lock is FPhysSceneLockTransactionallySafe (Engine/Source/Runtime/Experimental/Chaos/Public/Framework/Threading.h)
		if (bPendingCollisionProfileNamePhysicsActor)
		{
			bPendingCollisionProfileNamePhysicsActor = false;
			OnRep_CollisionProfileNameInternal();
		}

		if (bPendingGravityEnabledPhysicsActor)
		{
			bPendingGravityEnabledPhysicsActor = false;
			OnRep_GravityEnabledInternal();
		}

		if (bPendingGravityGroupIndexPhysicsActor)
		{
			bPendingGravityGroupIndexPhysicsActor = false;
			OnRep_GravityGroupIndexInternal();
		}

		if (bPendingLinearEtherDragPhysicsActor)
		{
			bPendingLinearEtherDragPhysicsActor = false;
			OnRep_LinearEtherDragInternal();
		}

		if (bPendingMaxAngularVelocityDegsPhysicsActor)
		{
			bPendingMaxAngularVelocityDegsPhysicsActor = false;
			OnRep_MaxAngularVelocityDegsInternal();
		}

		if (bPendingUECollisionMaterialPhysicsActor)
		{
			bPendingUECollisionMaterialPhysicsActor = false;
			OnRep_UE_CollisionMaterialInternal();
		}

		if (CVarClientGravityDesyncFix.GetValueOnGameThread() == true)
		{
			// Ensure gravity setting is in sync for clients
			// TODO: Remove this during refactor. Ensure both server and client data between Internal and physics data are always in-sync.
			const bool bIsClient = Owner->GetOwner()->GetWorld()->GetNetMode() == NM_Client;
			if (bIsClient)
			{
				OnRep_GravityEnabledInternal();
			}
		}

		// Set default values for our replicated properties from the "real" underlying values
		GravityEnabledInternal.Set(GetGravityEnabledImpl(), this);
		GravityGroupIndexInternal.Set(GetGravityGroupIndexImpl(), this);
		CollisionProfileNameInternal.Set(GetCollisionProfileNameImpl(), this);
		// Server only, and never over a creator's value. A client body may carry its own default by now
		// (FVerseRigidBody::ApplySleepType), and a local write would shadow the server's value, which
		// replication does not resend while it is unchanged.
		if (!SleepTypeSetInternal.Get() && UE::Net::EntityReplicationUtil::IsServerWorld(Owner->GetOwner()->GetWorld()))
		{
			SleepTypeInternal.Set(GetSleepTypeImpl(), this);
		}
		LinearEtherDragInternal.Set(GetLinearEtherDragImpl(), this);
		StartAwakeInternal.Set(GetStartAwakeImpl(), this);
		MassOverrideInternal.Set(GetMassOverrideImpl(), this);
		MaxAngularVelocityDegsInternal.Set(GetMaxAngularVelocityDegsImpl(), this);
		OverridesMaxAngularVelocityInternal.Set(GetOverridesMaxAngularVelocityImpl(), this);
		UseCCDInternal.Set(GetUseCCDImpl(), this);
		ue_collision_material UE_CollisionMaterial;
		GetUE_CollisionMaterialImpl(UE_CollisionMaterial);
		UE_CollisionMaterialInternal.Set(UE_CollisionMaterial, this);

		// Do this after we've set mass properties.
		if (bPendingUpdateMassPropertiesPhysicsActor)
		{
			bPendingUpdateMassPropertiesPhysicsActor = false;
			UpdateMassPropertiesImpl();
		}
	}

	// Boilerplate to have in order to make replication work
	bool has_ue_physics_properties_impl::IsSupportedForNetworking() const
	{
		return true;
	}

	bool has_ue_physics_properties_impl::GetGravityEnabledImpl() const
	{
		if (IsValid(Owner) == false)
		{
			return GravityEnabledInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return BodyInstance.bEnableGravity;
			}
		}

		return false;
	}

	static void EnqueuePhysicsCommand(
		Chaos::FSingleParticlePhysicsProxy* Proxy,
		UWorld* World,
		TFunction<void(Chaos::FPBDRigidParticleHandle*)> Command);

	void has_ue_physics_properties_impl::SetGravityEnabledImpl(bool In)
	{
		// Always keep the replicated value current: it is what late joiners, OnRep and the pending replays below read.
		GravityEnabledInternal.Set(In, this);

		if (IsValid(Owner) == false || Owner->GetOwner() == nullptr)
		{
			// Not initialized yet. Applied in OnInitializedInternal.
			OnRep_GravityEnabledInternal();
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				FBodyInstance& BodyInstance = Body->GetBodyInstance();
				if (Chaos::FSingleParticlePhysicsProxy* Proxy = BodyInstance.GetPhysicsActor())
				{
					// Keep GetGravityEnabledImpl consistent.
					const bool bWasGravityEnabled = BodyInstance.bEnableGravity;
					BodyInstance.bEnableGravity = In;

					// Gravity is a control flag in the proxy's game-thread dynamic-misc data, and nothing syncs it back from the solver.
					// Without this write, a later dynamic-misc push (linear ether drag, for example) copies the stale flag over the command below.
					Proxy->GetGameThreadAPI().SetGravityEnabled(In);

					// A sleeping body is not integrated, so gravity turned on while it sleeps would never move it.
					// Same as FBodyInstance::SetEnableGravity, and like it only on the change, so a repeated call
					// does not keep a resting body awake.
					if (In && !bWasGravityEnabled)
					{
						BodyInstance.WakeInstance();
					}

					//Someone triggered a verse mechanic that needs synchronization on a predicts callstack on a client
					EnqueuePhysicsCommand(Proxy, Owner->GetOwner()->GetWorld(),
						[In](Chaos::FPBDRigidParticleHandle* Rigid)
						{
							Rigid->SetGravityEnabled(In);
						});
				}
				else
				{
					// No physics actor yet, so there is nothing to record. Applied from GravityEnabledInternal in OnBeginSimulationInternal.
					bPendingGravityEnabledPhysicsActor = true;
				}
			}
		}
	}

	void has_ue_physics_properties_impl::OnRep_GravityEnabledInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingGravityEnabledRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Body->GetPhysicsActor())
				{
					FBodyInstance& BodyInstance = Body->GetBodyInstance();
					BodyInstance.SetEnableGravity(GravityEnabledInternal.Get());
				}
				else
				{
					bPendingGravityEnabledPhysicsActor = true;
				}
			}
		}
	}

	int64 has_ue_physics_properties_impl::GetGravityGroupIndexImpl()  const
	{
		if (IsValid(Owner) == false)
		{
			return GravityGroupIndexInternal.Get();
		}
		
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return static_cast<int64>(BodyInstance.GravityGroupIndex);
			}
		}

		return INDEX_NONE;
	}

	void has_ue_physics_properties_impl::SetGravityGroupIndexImpl(int64 In)
	{
		if (In > static_cast<int64>(std::numeric_limits<uint8>::max()) || In < 0)
		{
			return;
		}

		GravityGroupIndexInternal.Set(In, this);
		OnRep_GravityGroupIndexInternal();
	}

	void has_ue_physics_properties_impl::OnRep_GravityGroupIndexInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingGravityGroupIndexRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Body->GetPhysicsActor())
				{
					Body->SetGravityGroupIndex(static_cast<uint8>(GravityGroupIndexInternal.Get()));
				}
				else
				{
					bPendingGravityGroupIndexPhysicsActor = true;
				}
			}
		}
	}


	string has_ue_physics_properties_impl::GetCollisionProfileNameImpl()  const
	{
		if (IsValid(Owner) == false)
		{
			return CollisionProfileNameInternal.Get();
		}
		
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return FStringToVerseString(BodyInstance.GetCollisionProfileName().ToString());
			}
		}

		return "";
	}

	void has_ue_physics_properties_impl::SetCollisionProfileNameImpl(string const& In)
	{
		CollisionProfileNameInternal.Set(In, this);
		OnRep_CollisionProfileNameInternal();
	}

	void has_ue_physics_properties_impl::OnRep_CollisionProfileNameInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingCollisionProfileNameRep = true;
			return;
		}
		
		const FName ProfileName(*VerseStringToFString(CollisionProfileNameInternal.Get()));
		bool bChangedBodyProfile = false;
		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Body->GetPhysicsActor())
				{
					FBodyInstance& BodyInstance = Body->GetBodyInstance();
					bChangedBodyProfile |= BodyInstance.GetCollisionProfileName() != ProfileName;
					BodyInstance.SetCollisionProfileName(ProfileName);
				}
				else
				{
					bPendingCollisionProfileNamePhysicsActor = true;
				}
			}
		}

		// The new profile changes what collision queries hit
		if (bChangedBodyProfile)
		{
			if (mesh_component* MeshComponent = Owner->GetOwner())
			{
				MeshComponent->SignalMeshChanged();
			}
		}
	}

	Eue_phys_sleep_type has_ue_physics_properties_impl::GetSleepTypeImpl() const
	{
		if (IsValid(Owner) == false)
		{
			return SleepTypeInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				if (const Chaos::FSingleParticlePhysicsProxy* Proxy = BodyInstance.GetPhysicsActor())
				{
					const Chaos::ESleepType SleepType = Proxy->GetGameThreadAPI().SleepType();
					switch (SleepType)
					{
					case Chaos::ESleepType::MaterialSleep:
						return Eue_phys_sleep_type::MaterialSleep;
					case Chaos::ESleepType::NeverSleep:
						return Eue_phys_sleep_type::NeverSleep;
					}
				}
			}
		}

		return Eue_phys_sleep_type::MaterialSleep;
	}

	void has_ue_physics_properties_impl::SetSleepTypeImpl(Eue_phys_sleep_type In)
	{
		SleepTypeSetInternal.Set(true, this);
		SleepTypeInternal.Set(In, this);
		OnRep_SleepTypeInternal();
	}

	void has_ue_physics_properties_impl::OnRep_SleepTypeSetInternal()
	{
		// An explicit value equal to the default produces no OnRep_SleepTypeInternal of its own.
		if (SleepTypeSetInternal.Get())
		{
			OnRep_SleepTypeInternal();
		}
	}

	void has_ue_physics_properties_impl::OnRep_SleepTypeInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingSleepTypeRep = true;
			return;
		}

		// Only a value a creator set becomes the body's override. The server's begin-simulation snapshot of its
		// own default replicates too, and a client that stored it would keep it past a later dynamic transition
		// instead of taking its own default then. Both machines derive the same default from the CVar.
		if (!SleepTypeSetInternal.Get())
		{
			return;
		}

		// The body keeps the value and writes it whenever its physics particle is created or becomes dynamic,
		// after its own default. Sleep type is a per-body value, so the last part to set it wins, as it does
		// for a direct write.
		const Chaos::ESleepType SleepType = (SleepTypeInternal.Get() == Eue_phys_sleep_type::NeverSleep) ? Chaos::ESleepType::NeverSleep : Chaos::ESleepType::MaterialSleep;
		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Body->SetSleepTypeOverride(SleepType);
			}
		}
	}

	double has_ue_physics_properties_impl::GetLinearEtherDragImpl() const
	{
		if (IsValid(Owner) == false)
		{
			return LinearEtherDragInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				if (const Chaos::FSingleParticlePhysicsProxy* Proxy = BodyInstance.GetPhysicsActor())
				{
					return Proxy->GetGameThreadAPI().LinearEtherDrag();
				}
			}
		}

		return 0.0;
	}

	void has_ue_physics_properties_impl::SetLinearEtherDragImpl(double In)
	{
		LinearEtherDragInternal.Set(In, this);
		OnRep_LinearEtherDragInternal();
	}

	void has_ue_physics_properties_impl::OnRep_LinearEtherDragInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingLinearEtherDragRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Chaos::FSingleParticlePhysicsProxy* Proxy = Body->GetPhysicsActor())
				{
					Proxy->GetGameThreadAPI().SetLinearEtherDrag(static_cast<Chaos::FReal>(LinearEtherDragInternal.Get()));
				}
				else
				{
					bPendingLinearEtherDragPhysicsActor = true;
				}
			}
		}
	}

	bool has_ue_physics_properties_impl::GetStartAwakeImpl()  const
	{
		if (IsValid(Owner) == false)
		{
			return StartAwakeInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return BodyInstance.bStartAwake;
			}
		}

		return true;
	}

	void has_ue_physics_properties_impl::SetStartAwakeImpl(bool In)
	{
		StartAwakeInternal.Set(In, this);
		OnRep_StartAwakeInternal();
	}

	void has_ue_physics_properties_impl::OnRep_StartAwakeInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingStartAwakeRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				FBodyInstance& BodyInstance = Body->GetBodyInstance();
				BodyInstance.bStartAwake = StartAwakeInternal.Get();
			}
		}
	}

	double has_ue_physics_properties_impl::GetMassOverrideImpl()  const
	{
		if (IsValid(Owner) == false)
		{
			return MassOverrideInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return BodyInstance.GetMassOverride();
			}
		}

		return 1.0;
	}

	void has_ue_physics_properties_impl::SetMassOverrideImpl(double In)
	{
		MassOverrideInternal.Set(In, this);
		OnRep_MassOverrideInternal();
	}

	void has_ue_physics_properties_impl::OnRep_MassOverrideInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingMassOverrideRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				FBodyInstance& BodyInstance = Body->GetBodyInstance();
				BodyInstance.SetMassOverride(MassOverrideInternal.Get());
			}
		}
		UpdateMassPropertiesImpl();
	}

	double has_ue_physics_properties_impl::GetMaxAngularVelocityDegsImpl()  const
	{
		if (IsValid(Owner) == false)
		{
			return MaxAngularVelocityDegsInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return FMath::RadiansToDegrees(BodyInstance.GetMaxAngularVelocityInRadians());
			}
		}

		return 0.0;
	}

	void has_ue_physics_properties_impl::SetMaxAngularVelocityDegsImpl(double In)
	{
		MaxAngularVelocityDegsInternal.Set(In, this);
		OnRep_MaxAngularVelocityDegsInternal();
	}

	void has_ue_physics_properties_impl::OnRep_MaxAngularVelocityDegsInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingMaxAngularVelocityDegsRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Body->GetPhysicsActor())
				{
					Body->SetMaxAngularVelocityInRadians(FMath::DegreesToRadians(MaxAngularVelocityDegsInternal.Get()));
				}
				else
				{
					bPendingMaxAngularVelocityDegsPhysicsActor = true;
				}
			}
		}
	}

	bool has_ue_physics_properties_impl::GetOverridesMaxAngularVelocityImpl()  const
	{
		if (IsValid(Owner) == false)
		{
			return OverridesMaxAngularVelocityInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return static_cast<bool>(BodyInstance.bOverrideMaxAngularVelocity);
			}
		}

		return false;
	}

	void has_ue_physics_properties_impl::SetOverridesMaxAngularVelocityImpl(bool In)
	{
		OverridesMaxAngularVelocityInternal.Set(In, this);
		OnRep_OverridesMaxAngularVelocityInternal();
	}

	void has_ue_physics_properties_impl::OnRep_OverridesMaxAngularVelocityInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingOverridesMaxAngularVelocityRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				FBodyInstance& BodyInstance = Body->GetBodyInstance();
				BodyInstance.bOverrideMaxAngularVelocity = OverridesMaxAngularVelocityInternal.Get() ? 1 : 0;
			}
		}
	}

	bool has_ue_physics_properties_impl::GetUseCCDImpl()  const
	{
		if (IsValid(Owner) == false)
		{
			return UseCCDInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				const FBodyInstance& BodyInstance = Body->GetBodyInstance();
				return static_cast<bool>(BodyInstance.bUseCCD);
			}
		}

		return false;
	}

	void has_ue_physics_properties_impl::SetUseCCDImpl(bool In)
	{
		UseCCDInternal.Set(In, this);
		OnRep_UseCCDInternal();
	}

	void has_ue_physics_properties_impl::OnRep_UseCCDInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingUseCCDRep = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				FBodyInstance& BodyInstance = Body->GetBodyInstance();
				BodyInstance.SetUseCCD(UseCCDInternal.Get());
			}
		}
	}

	void has_ue_physics_properties_impl::GetUE_CollisionMaterialImpl(ue_collision_material& Out) const
	{
		static const Chaos::FChaosPhysicsMaterial DefaultPhysicalMaterial;
		Out.InitFromChaosMaterial(DefaultPhysicalMaterial);

		has_collision_impl::InitCollisionMaterialFromChaosMaterial(Owner, Out);
	}

	void has_ue_physics_properties_impl::SetUE_CollisionMaterialImpl(ue_collision_material const& In)
	{
		UE_CollisionMaterialInternal.Set(In, this);
		OnRep_UE_CollisionMaterialInternal();
	}

	void has_ue_physics_properties_impl::OnRep_UE_CollisionMaterialInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingUECollisionMaterialRep = true;
			return;
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Chaos::FSingleParticlePhysicsProxy* Proxy = Body->GetBodyInstance().GetPhysicsActor();
				if (Proxy == nullptr)
				{
					bPendingUECollisionMaterialPhysicsActor = true;
					return;
				}
			}
		}

		has_collision_impl::ApplyChaosMaterialHandleToShapes(Owner, ChaosMaterialHandle, UE_CollisionMaterialInternal.Get());
	}

	void has_ue_physics_properties_impl::UpdateMassPropertiesImpl()
	{
		if (IsValid(Owner) == false)
		{
			bPendingUpdateMassProperties = true;
			return;
		}

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Chaos::FSingleParticlePhysicsProxy* Proxy = Body->GetPhysicsActor())
				{
					FBodyInstance& BodyInstance = Body->GetBodyInstance();
					BodyInstance.UpdateMassProperties();
				}
				else
				{
					bPendingUpdateMassPropertiesPhysicsActor = true;
				}
			}
		}
	}

	static uint32 HACK_SERVER_FRAME_TARGET = INDEX_NONE;

	static void EnqueuePhysicsCommand(
		Chaos::FSingleParticlePhysicsProxy* Proxy,
		UWorld* World,
		TFunction<void(Chaos::FPBDRigidParticleHandle*)> Command)
	{
		if (Proxy == nullptr || World == nullptr || World->GetPhysicsScene() == nullptr)
		{
			return;
		}

		const Chaos::FConstPhysicsObjectHandle PhysicsObject = Proxy->GetPhysicsObject();
		const int32 TargetFrame = (HACK_SERVER_FRAME_TARGET != INDEX_NONE && World->GetNetMode() != NM_Client)
			? static_cast<int32>(HACK_SERVER_FRAME_TARGET) : -1;

		if (Chaos::FPhysicsSolver* Solver = World->GetPhysicsScene()->GetSolver())
		{
			Solver->EnqueueCommandScheduled_External(TargetFrame,
				[PhysicsObject, Command = MoveTemp(Command)]
				{
					Chaos::FWritePhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetWrite();
					if (Chaos::FGeometryParticleHandle* Handle = Interface.GetParticle(PhysicsObject))
					{
						if (Chaos::FPBDRigidParticleHandle* Rigid = Handle->CastToRigidParticle())
						{
							Command(Rigid);
						}
					}
				});
		}
	}

	has_ue_physics_properties_impl::FOverridePhysicsTransformWrite& has_ue_physics_properties_impl::OnOverridePhysicsTransformWrite()
	{
		static FOverridePhysicsTransformWrite Delegate;
		return Delegate;
	}

	void has_ue_physics_properties_impl::SetPhysicsTransformImpl(const FVVector3& InTranslation, const FVRotation& InRotation)
	{
		if (IsValid(Owner) == false || Owner->GetOwner() == nullptr)
		{
			return;
		}

		const FVector Translation = VerseSpatialMath::ToFVector(InTranslation);
		const FQuat Rotation = InRotation.Quaternion;

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Chaos::FSingleParticlePhysicsProxy* Proxy = Body->GetBodyInstance().GetPhysicsActor())
				{
					UWorld* World = Owner->GetOwner()->GetWorld();
					FOverridePhysicsTransformWrite& OverrideWrite = OnOverridePhysicsTransformWrite();
					if (World != nullptr && OverrideWrite.IsBound() && OverrideWrite.Execute(*World, *Proxy, Translation, Rotation))
					{
						continue;
					}

					//Someone triggered a verse mechanic that needs synchronization on a predicts callstack on a client
					EnqueuePhysicsCommand(Proxy, World,
						[Translation, Rotation](Chaos::FPBDRigidParticleHandle* Rigid)
						{
							Rigid->SetV(FVector::Zero());
							Rigid->SetW(FVector::Zero());
							Rigid->SetX(Translation);
							Rigid->SetR(Rotation);
						});
				}
			}
		}
	}

	void has_ue_physics_properties_impl::SetLinearVelocityImpl(const FVVector3& InVelocity)
	{
		if (IsValid(Owner) == false || Owner->GetOwner() == nullptr)
		{
			return;
		}

		const FVector Velocity = VerseSpatialMath::ToFVector(InVelocity);

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Chaos::FSingleParticlePhysicsProxy* Proxy = Body->GetBodyInstance().GetPhysicsActor())
				{
					EnqueuePhysicsCommand(Proxy, Owner->GetOwner()->GetWorld(),
						[Velocity](Chaos::FPBDRigidParticleHandle* Rigid)
						{
							Rigid->SetV(Velocity);
						});
				}
			}
		}
	}

	void has_ue_physics_properties_impl::SetAngularVelocityImpl(const FVVector3& InVelocity)
	{
		if (IsValid(Owner) == false || Owner->GetOwner() == nullptr)
		{
			return;
		}

		const FVector AngularVelocity = VerseSpatialMath::ToFVector(InVelocity);

		for (FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Chaos::FSingleParticlePhysicsProxy* Proxy = Body->GetBodyInstance().GetPhysicsActor())
				{
					EnqueuePhysicsCommand(Proxy, Owner->GetOwner()->GetWorld(),
						[AngularVelocity](Chaos::FPBDRigidParticleHandle* Rigid)
						{
							Rigid->SetW(AngularVelocity);
						});
				}
			}
		}
	}

	FScopedServerFrameTarget::FScopedServerFrameTarget(int32 InFrameTarget)
	{
		HACK_SERVER_FRAME_TARGET = static_cast<uint32>(InFrameTarget);
	}

	FScopedServerFrameTarget::~FScopedServerFrameTarget()
	{
		HACK_SERVER_FRAME_TARGET = INDEX_NONE;
	}

	int32 FScopedServerFrameTarget::GetFrameTarget() const
	{
		return static_cast<int32>(HACK_SERVER_FRAME_TARGET);
	}

} // namespace verse
