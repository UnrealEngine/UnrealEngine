// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once 

#include "ChaosRigidPhysicsAsync/RigidFwdAsync.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Logging/StructuredLog.h"
#include "Math/Bounds.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "RigidPhysics/RigidAccessor.h"
#include "RigidPhysics/RigidBody.h"

namespace Chaos::Rigids::Async
{
	// Utility class to standardize conversion from FRigidBodyID (uint64) to 
	// ints for BodyIndex and Epoch, as used by the Async Body Container.
	class UE_INTERNAL FRigidBodyIdAsync
	{
	public:
		FRigidBodyIdAsync(int32 InBodyIndex, int32 InEpoch)
			: BodyIndex(InBodyIndex)
			, Epoch(InEpoch)
		{
		}

		explicit FRigidBodyIdAsync(const UE::Physics::FRigidBodyId& BodyId)
			: BodyIndex(INDEX_NONE)
			, Epoch(INDEX_NONE)
		{
			uint64 Id = Private::FRigidAccessor::GetRigidBodyIdInt(BodyId);
			BodyIndex = (int32)(Id & 0xFFFFFFFF);
			Epoch = (int32)((Id >> 32) & 0xFFFFFFFF);
		}

		UE::Physics::FRigidBodyId AsRigidBodyId() const
		{
			uint64 Id = ((uint64)BodyIndex | ((uint64)Epoch << 32));
			return UE::Physics::FRigidBodyId(Id);
		}

		int32 GetBodyIndex() const
		{
			return BodyIndex;
		}

		int32 GetEpoch() const
		{
			return Epoch;
		}

	private:
		int32 BodyIndex;
		int32 Epoch;
	};

	//
	//
	// RIGID BODY GT/PT
	//
	// Implemented in terms of the existing FSingleParticlePhysicsProxy.
	// GT and PT bodies implement the IRigidBody API and forward the functions
	// to the appropriate Proxy function. 
	//
	// NOTE: The current Proxy implementation does not sync back changes made in 
	// simulation callbacks if those changes are to data that is not part of the 
	// simulation output (e.g., SetGravityGroup, and most things that are not
	// position, velocity, etc)
	//
	//

	class UE_INTERNAL FRigidBodyAsyncGT : public UE::Physics::IRigidBody
	{
	private:
		inline FRigidBodyHandle_External& GetProxyAPI()
		{ 
			return Proxy->GetGameThreadAPI();
		}
		
		inline const FRigidBodyHandle_External& GetProxyAPI() const
		{
			return Proxy->GetGameThreadAPI();
		}

	public:

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidBodyAsyncGT(
			FRigidBodyContainerAsyncGT* InContainer, 
			FSingleParticlePhysicsProxy* InProxy, 
			const FRigidBodyIdAsync& InBodyId);

		virtual ~FRigidBodyAsyncGT();

		//
		// IRIGIDBODY BEGIN
		//

		virtual const char* GetTypeName() const override final;
		virtual UE::Physics::FRigidBodyId GetBodyId() const override final;
		virtual UE::Physics::FRigidBodyHandle GetBodyHandle() const override final;
		virtual bool IsValid() const override final;
		virtual bool IsInScene() const override final;
		virtual bool IsStatic() const override final;
		virtual bool IsKinematic() const override final;
		virtual bool IsDynamic() const override final;
		virtual bool IsSleeping() const override final;
		virtual void InitTransform(const FTransform& InTransform) override final;
		virtual void UpdateTransform(const FTransform& InTransform) override final;
		virtual void SetKinematicTarget(const FTransform& InTransform) override final;
		virtual FTransform GetTransform() const override final;
		virtual FBounds3d GetBounds() const override final;
		virtual double GetMass() const override final;
		virtual void SetMass(double InMass) override final;
		//virtual void SetCCDEnabled(bool bInEnabled) override final {  }
		//virtual void SetMACDEnabled(bool bInEnabled) override final {  }
		//virtual void SetSmoothEdgeCollisionsEnabled(bool bInEnabled) override final {  }
		//virtual void SetMaxLinearVelocity(float InMax) override final {  }
		//virtual void SetMaxAngularVelocity(float InMax) override final {  }
		//virtual void SetInertiaConditioningEnabled(bool bInEnabled) override final {  }
		//virtual void SetGyroscopicTorqueEnabled(bool bInEnabled) override final {  }
		//virtual void SetGravityGroup(int32 InId) override final {  }
		virtual void SetGravityScale(float InScale) override final;
		//virtual void SetWakeEventsEnabled(bool bInEnabled) override final {  }
		//virtual void SetNumPositionIterations(int32 InNum) override final {  }
		//virtual void SetNumVelocityIterations(int32 InNum) override final {  }
		//virtual void SetNumProjectionIterations(int32 InNum) override final {  }
		//virtual void SetIsSleeping(bool bInSleeping) override final {  }

		//
		// IRIGIDBODY END
		//

		UE_INTERNAL FRigidBodyIdAsync GetBodyIdAsync() const
		{
			return BodyId;
		}

		UE_INTERNAL const FSingleParticlePhysicsProxy* GetProxy() const
		{
			return Proxy;
		}
		
		UE_INTERNAL FSingleParticlePhysicsProxy* GetProxy()
		{
			return Proxy;
		}

	private:
		friend class FRigidSceneAsyncGT;
		friend class FRigidBodyContainerAsyncGT;

		FRigidSceneAsyncGT* GetSceneAsync() const;

		FRigidBodyContainerAsyncGT* Container;
		FSingleParticlePhysicsProxy* Proxy;
		
		FRigidBodyIdAsync BodyId;
	};


	class UE_INTERNAL FRigidBodyAsyncPT : public UE::Physics::IRigidBody
	{
	private:
		inline FRigidBodyHandle_Internal* GetProxyAPI()
		{
			return Proxy->GetPhysicsThreadAPI();
		}
		
		inline const FRigidBodyHandle_Internal* GetProxyAPI() const
		{
			return Proxy->GetPhysicsThreadAPI();
		}

	public:
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidBodyAsyncPT(
			FRigidBodyContainerAsyncPT* InContainer, 
			FSingleParticlePhysicsProxy* InProxy, 
			const FRigidBodyIdAsync& InBodyId);

		virtual ~FRigidBodyAsyncPT();

		//
		// IRIGIDBODY BEGIN
		//

		virtual const char* GetTypeName() const override final;
		virtual UE::Physics::FRigidBodyId GetBodyId() const override final;
		virtual UE::Physics::FRigidBodyHandle GetBodyHandle() const override final;
		virtual bool IsValid() const override final;
		virtual bool IsInScene() const override final;
		virtual bool IsStatic() const override final;
		virtual bool IsKinematic() const override final;
		virtual bool IsDynamic() const override final;
		virtual bool IsSleeping() const override final;
		virtual void InitTransform(const FTransform& InTransform) override final;
		virtual void UpdateTransform(const FTransform& InTransform) override final;
		virtual void SetKinematicTarget(const FTransform& InTransform) override final;
		virtual FTransform GetTransform() const override final;
		virtual FBounds3d GetBounds() const override final;
		virtual double GetMass() const override final;
		virtual void SetMass(double InMass) override final;

		//
		// IRIGIDBODY END
		//

		UE_INTERNAL FRigidBodyIdAsync GetBodyIdAsync() const
		{
			return BodyId;
		}

	private:
		friend class FRigidBodyContainerAsyncPT;

		FRigidBodyContainerAsyncPT* Container;
		FSingleParticlePhysicsProxy* Proxy;

		FRigidBodyIdAsync BodyId;
	};

}

#endif // UE_RIGIDPHYSICS_API_ENABLED