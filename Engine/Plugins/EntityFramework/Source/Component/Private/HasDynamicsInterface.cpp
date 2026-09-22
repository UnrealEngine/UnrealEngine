// Copyright Epic Games, Inc. All Rights Reserved.

#include "HasDynamicsInterface.h"

#include "Component.gen.h"
#include "SceneGraph.has_dynamics.gen.ipp"
#include "SceneGraph.has_dynamics_impl.gen.ipp"

#include "Engine/EngineTypes.h"
#include "Math/UnitConversion.h"
#include "MeshEntityComponent.h"
#include "MeshPart.h"
#include "MeshPartPhysicsAssociation.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/BodySetup.h"
#include "SceneGraphNetAPI.h"
#include "Physics/VerseRigidBody.h"
#include "PhysicsReplicationEntityComponent.h"

namespace verse
{
	HAS_DYNAMICS_IMPL_IMPL();

	void has_dynamics_impl::OnInitializedInternal(TNonNullPtr<mesh_part> InOwner)
	{
		Owner = InOwner;

		// Replicate ourselves
		if (TObjectPtr<verse::mesh_component> MeshComponent = Owner->GetOwner())
		{
			UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(MeshComponent, this);
		}

		// A value arrived from replication before we were initialized,
		// OR was manually set by a verse user. Apply the value we received
		if (bIsDynamic_ValueSet)
		{
			ApplyIsDynamicToBodies();
		}
	}

	void has_dynamics_impl::OnBeginSimulationInternal()
	{
		// A replicated value always wins on clients.
		// A manually set value always wins on servers.
		if (bIsDynamic_ValueSet)
		{
			ApplyIsDynamicToBodies();
			return;
		}

		// Nothing has written to the value yet, so initialize internal state to whatever the
		// bodies were authored with.
		IsDynamicInternal.Set(GetDynamicImpl(), this);
	}

	bool has_dynamics_impl::IsSupportedForNetworking() const
	{
		return true;
	}

	bool has_dynamics_impl::GetDynamicImpl() const
	{
		if (IsValid(Owner) == false)
		{
			return IsDynamicInternal.Get();
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (Body->GetIsDynamic())
				{
					return true;
				}
			}
		}

		return false;
	}

	void has_dynamics_impl::SetDynamicImpl(bool In)
	{
#if WITH_SERVER_CODE
		// We're on the server, if we've manually set the value we should know to take
		// this value when initializing.
		bIsDynamic_ValueSet = true;
#endif
	
		// Set the replicated value for is dynamic
		IsDynamicInternal.Set(In, this);

		ApplyIsDynamicToBodies();

		if (IsValid(Owner) == false)
		{
			return;
		}

		if (TObjectPtr<verse::mesh_component> MeshComponent = Owner->GetOwner())
		{
			// Notify the mesh_component of potential dynamicness change to allow ticking to start/stop.
			MeshComponent->UpdateIsDynamic(In);
			// UE-393176: Force this entity's transform updates to be pushed now instead of at the end of the frame
			// 8/25/2026: Maxime Mercier is looking into a way to manually invoke flushing dirty transforms in FExecutionManager. 
			// Once that's done, we may want to use whatever system is implemented. For now, this works: 
			MeshComponent->UpdateMeshTransform(0.0);
		}

		// Gather the first frame of replicated movement. Otherwise, it'll be deferred one frame when physics_replication_component::Tick next runs
		// By this point, we should have a physics_replication_component from UpdateIsDynamic
		if (const mesh_component* MeshComponent = Owner->GetOwner())
		{
			if (IsValid(MeshComponent->Entity))
			{
				if (TObjectPtr<verse::physics_replication_component> RepComp = MeshComponent->Entity->GetComponentByType<physics_replication_component>())
				{
					RepComp->GatherCurrentMovement();
				}
			}
		}
	}

	void has_dynamics_impl::OnRep_IsDynamicInternal()
	{
#if WITH_CLIENT_CODE
		// Only the replication system reaches this, so reaching it at all means the server's value is
		// now authoritative for us.
		bIsDynamic_ValueSet = true;
		ApplyIsDynamicToBodies();
#endif
	}

	void has_dynamics_impl::ApplyIsDynamicToBodies()
	{
		if (IsValid(Owner) == false)
		{
			return;
		}

		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Body->SetIsDynamic(IsDynamicInternal.Get());
			}
		}
	}

	void has_dynamics_impl::ApplyLinearImpulseImpl(::FVVector3 const& LinearImpulse)
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				// There's no FUnitConversion for N*s to kg*cm/s, but m to cm is equivalent (*100)
				// N*s = (kg*m/s^2)*s = kg*m/s. *100 to become kg*cm/s
				Body->AddLinearImpulse(VerseSpatialMath::ToFVector(LinearImpulse) * FUnitConversion::Convert(1.0f, EUnit::Meters, EUnit::Centimeters));
			}
		}
	}

	void has_dynamics_impl::ApplyAngularImpulseImpl(::FVVector3 const& AngularImpulse)
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				// There's no FUnitConversion for N*m*s to kg*cm^2/s, but N*m to kg*cm^2/s^2 is equivalent (*10000)
				// N*m*s = (kg*m/s^2) * m * s = kg*m^2/s. *10000 to become kg*cm^2/s
				Body->AddAngularImpulse(VerseSpatialMath::ToAxisFVector(AngularImpulse) * FUnitConversion::Convert(1.0f, EUnit::NewtonMeters, EUnit::KilogramCentimetersSquaredPerSecondSquared));
			}
		}
	}

	void has_dynamics_impl::GetLinearVelocityImpl(::FVVector3& Out) const
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				// TODO: Multibody? How would this work?
				Out = VerseSpatialMath::FromFVector(Body->GetLinearVelocity() * FUnitConversion::Convert(1.0f, EUnit::CentimetersPerSecond, EUnit::MetersPerSecond));
				return;
			}
		}
		Out = FVVector3{ 0.0, 0.0, 0.0 };
	}

	void has_dynamics_impl::SetLinearVelocityImpl(::FVVector3 const& LinearVelocity)
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Body->SetLinearVelocity(VerseSpatialMath::ToFVector(LinearVelocity) * FUnitConversion::Convert(1.0f, EUnit::MetersPerSecond, EUnit::CentimetersPerSecond));
			}
		}
	}

	void has_dynamics_impl::GetAngularVelocityImpl(::FVVector3& Out) const
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				// TODO: Multibody? How would this work?
				Out = VerseSpatialMath::FromAxisFVector(Body->GetAngularVelocity());
				return;
			}
		}
		Out = FVVector3{ 0.0, 0.0, 0.0 };
	}

	void has_dynamics_impl::SetAngularVelocityImpl(::FVVector3 const& AngularVelocity)
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Body->SetAngularVelocity(VerseSpatialMath::ToAxisFVector(AngularVelocity));
			}
		}
	}

	void has_dynamics_impl::ApplyForceImpl(::FVVector3 const& Force)
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Body->GetBodyInstance().AddForce(VerseSpatialMath::ToFVector(Force) * FUnitConversion::Convert(1.0f, EUnit::Newtons, EUnit::KilogramCentimetersPerSecondSquared));
			}
		}
	}

	void has_dynamics_impl::ApplyTorqueImpl(::FVVector3 const& Torque)
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Body->GetBodyInstance().AddTorqueInRadians(VerseSpatialMath::ToAxisFVector(Torque) * FUnitConversion::Convert(1.0f, EUnit::NewtonMeters, EUnit::KilogramCentimetersSquaredPerSecondSquared));
			}
		}
	}

	double has_dynamics_impl::GetMassImpl() const
	{
		double TotalMass = 0.0;
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(GetOwner()))
		{
			if (!PerRigidBody.bBodyAssociated)
			{
				continue;
			}

			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				TotalMass += Body->GetMassInKg();
			}
		}
		return TotalMass;
	}
	
	TObjectPtr<mesh_part> has_dynamics_impl::GetOwner()
	{
		return Owner;
	}

	const TObjectPtr<mesh_part> has_dynamics_impl::GetOwner() const
	{
		return Owner;
	}
}
