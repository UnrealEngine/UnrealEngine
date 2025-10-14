// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"

#include "ChaosRigidPhysicsAsync/RigidBodyContainerAsync.h"
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
#include "RigidPhysics/RigidAccessor.h"
#include "RigidPhysics/RigidBody.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	FRigidBodyAsyncGT::FRigidBodyAsyncGT(
		FRigidBodyContainerAsyncGT* InContainer, 
		FSingleParticlePhysicsProxy* InProxy, 
		const FRigidBodyIdAsync& InBodyId)
		: Container(InContainer)
		, Proxy(InProxy)
		, BodyId(InBodyId)
	{
	}

	FRigidBodyAsyncGT::~FRigidBodyAsyncGT()
	{
	}

	const char* FRigidBodyAsyncGT::GetTypeName() const
	{
		return "RigidBodyAsyncGT";
	}

	UE::Physics::FRigidBodyId FRigidBodyAsyncGT::GetBodyId() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		// NOTE: Cannot use Proxy UniqueIdx - not assigned until RegisterObject
		// so we must create yet another ID!
		return GetBodyIdAsync().AsRigidBodyId();
	}

	UE::Physics::FRigidBodyHandle FRigidBodyAsyncGT::GetBodyHandle() const
	{
		check(IsValid());
		return UE::Physics::FRigidBodyHandle(Container->GetContainerHandle(), GetBodyId());
	}

	FRigidSceneAsyncGT* FRigidBodyAsyncGT::GetSceneAsync() const
	{
		return Container->GetSceneAsync();
	}

	bool FRigidBodyAsyncGT::IsValid() const
	{
		return (Proxy != nullptr) && (Proxy->GetParticle_LowLevel() != nullptr);
	}

	bool FRigidBodyAsyncGT::IsInScene() const
	{
		// TODO_CHAOSAPI: need a better way to know if we're in the scene
		// This works for now because UniqueIdx is set in FPBDRigidsSolver::RegisterObject 
		// and GetMarkDeleted() is true after FPBDRigidsSolver::UnregisterObject.
		return (Proxy != nullptr) && !Proxy->GetMarkedDeleted() && (Proxy->GetParticle_LowLevel() != nullptr) && Proxy->GetParticle_LowLevel()->UniqueIdx().IsValid();
	}

	bool FRigidBodyAsyncGT::IsStatic() const
	{
		return (GetProxyAPI().ObjectState() == EObjectStateType::Static);
	}

	bool FRigidBodyAsyncGT::IsKinematic() const
	{
		return (GetProxyAPI().ObjectState() == EObjectStateType::Kinematic);
	}

	bool FRigidBodyAsyncGT::IsDynamic() const
	{
		return (GetProxyAPI().ObjectState() == EObjectStateType::Dynamic) || (GetProxyAPI().ObjectState() == EObjectStateType::Sleeping);
	}

	bool FRigidBodyAsyncGT::IsSleeping() const
	{
		return (GetProxyAPI().ObjectState() == EObjectStateType::Sleeping);
	}

	void FRigidBodyAsyncGT::InitTransform(const FTransform& InTransform)
	{
		// TODO_CHAOSAPI: This is not supported by the Proxy on the GT. 
		// For now equivalent to UpdateTransform.
		UpdateTransform(InTransform);
	}

	void FRigidBodyAsyncGT::UpdateTransform(const FTransform& InTransform)
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());

		FRigidBodyHandle_External& ProxyAPI = GetProxyAPI();
		if (!IsKinematic() && !IsSleeping() && FVec3::IsNearlyEqual(InTransform.GetLocation(), ProxyAPI.X(), SMALL_NUMBER) && FRotation3::IsNearlyEqual(InTransform.GetRotation(), ProxyAPI.R(), SMALL_NUMBER))
		{
			// if simulating, don't update X/R if they haven't changed. this allows scale to be set on simulating body without overriding async position/rotation.
			return;
		}

		if (IsKinematic())
		{
			// NOTE: SetGlobalPose is a teleport for kinematics. Use SetKinematicTarget_AssumesLocked
			// if the kinematic should calculate its velocity from the transform delta.
			ProxyAPI.SetKinematicTarget(InTransform);
			ProxyAPI.SetV(FVector::Zero());
			ProxyAPI.SetW(FVector::Zero());
		}

		ProxyAPI.SetX(InTransform.GetTranslation());
		ProxyAPI.SetR(InTransform.GetRotation());
		ProxyAPI.UpdateShapeBounds();

		// Notify container (e.g., update the spatial acceleration or other dependents)
		if (Container != nullptr)
		{
			Container->OnRigidBodyTransformUpdated(this);
		}
	}

	void FRigidBodyAsyncGT::SetKinematicTarget(const FTransform& InTransform)
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		GetProxyAPI().SetKinematicTarget(FKinematicTarget::MakePositionTarget(InTransform.GetTranslation(), InTransform.GetRotation()));
	}

	FTransform FRigidBodyAsyncGT::GetTransform() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		return FTransform(GetProxyAPI().R(), GetProxyAPI().X());
	}

	FBounds3d FRigidBodyAsyncGT::GetBounds() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		FConstGenericParticleHandle ParticleHandle = Proxy->GetHandle_LowLevel();
		FAABB3 Bounds;
		if (GetProxyAPI().GetGeometry()->HasBoundingBox())
		{
			Bounds = GetProxyAPI().GetGeometry()->CalculateTransformedBounds(GetTransform());
		}
		else
		{
			Bounds = FAABB3::FullAABB();
		}
		return FBounds3d(Bounds.Min(), Bounds.Max());
	}

	double FRigidBodyAsyncGT::GetMass() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		return GetProxyAPI().M();
	}

	void FRigidBodyAsyncGT::SetMass(double InMass)
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		GetProxyAPI().SetM(InMass);
	}

	//void SetCCDEnabled(bool bInEnabled) {  }
	//void SetMACDEnabled(bool bInEnabled) {  }
	//void SetSmoothEdgeCollisionsEnabled(bool bInEnabled) {  }
	//void SetMaxLinearVelocity(float InMax) {  }
	//void SetMaxAngularVelocity(float InMax) {  }
	//void SetInertiaConditioningEnabled(bool bInEnabled) {  }
	//void SetGyroscopicTorqueEnabled(bool bInEnabled) {  }
	//void SetGravityGroup(int32 InId) {  }

	void FRigidBodyAsyncGT::SetGravityScale(float InScale)
	{ 
		GetProxyAPI().SetGravityEnabled(InScale > 0.0f);
	}

	//void SetWakeEventsEnabled(bool bInEnabled) {  }
	//void SetNumPositionIterations(int32 InNum) {  }
	//void SetNumVelocityIterations(int32 InNum) {  }
	//void SetNumProjectionIterations(int32 InNum) {  }
	//void SetIsSleeping(bool bInSleeping) {  }
}

namespace Chaos::Rigids::Async
{
	FRigidBodyAsyncPT::FRigidBodyAsyncPT(
		FRigidBodyContainerAsyncPT* InContainer, 
		FSingleParticlePhysicsProxy* InProxy, 
		const FRigidBodyIdAsync& InBodyId)
		: Container(InContainer)
		, Proxy(InProxy)
		, BodyId(InBodyId)
	{
	}

	FRigidBodyAsyncPT::~FRigidBodyAsyncPT()
	{
	}

	const char* FRigidBodyAsyncPT::GetTypeName() const
	{
		return "RigidBodyAsyncPT";
	}

	UE::Physics::FRigidBodyId FRigidBodyAsyncPT::GetBodyId() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		return GetBodyIdAsync().AsRigidBodyId();
	}

	UE::Physics::FRigidBodyHandle FRigidBodyAsyncPT::GetBodyHandle() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		return UE::Physics::FRigidBodyHandle(Container->GetContainerHandle(), GetBodyId());
	}

	bool FRigidBodyAsyncPT::IsValid() const
	{
		return (Proxy != nullptr) && (Proxy->GetHandle_LowLevel() != nullptr);
	}

	bool FRigidBodyAsyncPT::IsInScene() const
	{
		// TODO_CHAOSAPI: Asymmetry - proxies are destroyed on remove from scene
		// so once we are in the scene we will always be in the scene until destroyed
		// TODO_CHAOSAPI: need a better way to know if we're in the scene
		return (Proxy != nullptr) && (Proxy->GetHandle_LowLevel() != nullptr) && (Proxy->GetHandle_LowLevel()->PhysicsProxy() != nullptr);
	}

	bool FRigidBodyAsyncPT::IsStatic() const
	{
		return (GetProxyAPI()->ObjectState() == EObjectStateType::Static);
	}

	bool FRigidBodyAsyncPT::IsKinematic() const
	{
		return (GetProxyAPI()->ObjectState() == EObjectStateType::Kinematic);
	}

	bool FRigidBodyAsyncPT::IsDynamic() const
	{
		return (GetProxyAPI()->ObjectState() == EObjectStateType::Dynamic) || (GetProxyAPI()->ObjectState() == EObjectStateType::Sleeping);
	}

	bool FRigidBodyAsyncPT::IsSleeping() const
	{
		return (GetProxyAPI()->ObjectState() == EObjectStateType::Sleeping);
	}

	void FRigidBodyAsyncPT::InitTransform(const FTransform& InTransform)
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		if (FPBDRigidsSolver* Solver = Proxy->GetSolver<FPBDRigidsSolver>())
		{
			// NOTE: The Chaos Proxy API does not do everything required when changing
			// properties on the particle. E.g., marking dirty, etc.
			// Here'what should be in GetProxyAPI()->SetX()/SetR()
			FGeometryParticleHandle* ParticleHandle = Proxy->GetHandle_LowLevel();
			Solver->GetEvolution()->SetParticleTransform(ParticleHandle, InTransform.GetTranslation(), InTransform.GetRotation(), /*bIsTeleport*/true);
			Solver->GetEvolution()->DirtyParticle(*ParticleHandle);
		}
	}

	void FRigidBodyAsyncPT::UpdateTransform(const FTransform& InTransform)
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		if (FPBDRigidsSolver* Solver = Proxy->GetSolver<FPBDRigidsSolver>())
		{
			// NOTE: The Chaos Proxy API does not do everything required when changing
			// properties on the particle. E.g., marking dirty, etc.
			// Here'what should be in GetProxyAPI()->SetX()/SetR()
			FGeometryParticleHandle* ParticleHandle = Proxy->GetHandle_LowLevel();
			Solver->GetEvolution()->SetParticleTransform(ParticleHandle, InTransform.GetTranslation(), InTransform.GetRotation(), /*bIsTeleport*/false);
			Solver->GetEvolution()->DirtyParticle(*ParticleHandle);
		}
	}

	void FRigidBodyAsyncPT::SetKinematicTarget(const FTransform& InTransform)
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		if (FPBDRigidsSolver* Solver = Proxy->GetSolver<FPBDRigidsSolver>())
		{
			FGeometryParticleHandle* ParticleHandle = Proxy->GetHandle_LowLevel();
			Solver->GetEvolution()->SetParticleKinematicTarget(ParticleHandle, FKinematicTarget::MakePositionTarget(InTransform.GetTranslation(), InTransform.GetRotation()));
			Solver->GetEvolution()->DirtyParticle(*ParticleHandle);
		}
	}

	FTransform FRigidBodyAsyncPT::GetTransform() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		FConstGenericParticleHandle ParticleHandle = Proxy->GetHandle_LowLevel();
		return FTransform(ParticleHandle->Q(), ParticleHandle->P());
	}

	FBounds3d FRigidBodyAsyncPT::GetBounds() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		FConstGenericParticleHandle ParticleHandle = Proxy->GetHandle_LowLevel();
		return FBounds3d(ParticleHandle->WorldSpaceInflatedBounds().Min(), ParticleHandle->WorldSpaceInflatedBounds().Max());
	}

	double FRigidBodyAsyncPT::GetMass() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		FConstGenericParticleHandle ParticleHandle = Proxy->GetHandle_LowLevel();
		return ParticleHandle->M();
	}

	void FRigidBodyAsyncPT::SetMass(double InMass)
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsValid());
		ensure(false);
		// TODO_CHAOSAPI: Not yet supported on the PT because the mass will not make it back to GT.
		//FGenericParticleHandle ParticleHandle = Proxy->GetHandle_LowLevel();
		//return ParticleHandle->SetM(InMass);
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED