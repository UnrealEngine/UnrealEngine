// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Math/Bounds.h"
#include "Math/Transform.h"
#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidCollider.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"
#include "RigidPhysics/RigidScene.h"
#include "RigidPhysics/RigidTyped.h"
#include "Templates/SharedPointer.h"

namespace UE::Physics
{
	// The full rigid body API. There will be several implementations of this API. E.g., synchronous
	// physics, asynchronous physics, immediate physics, remote physics, etc.
	// NOTE: for some implementations like async physics, there are both Game- and Physics-Context
	// implementations within the async implementation. Pinning a handle will return the object 
	// appropriate for the context.
	class UE_INTERNAL IRigidBody: public IRigidTyped
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IRigidBody);

		IRigidBody()
		{
		}

		virtual ~IRigidBody()
		{
		}

		// Is the body active in its scene?
		// Inactive bodies do not participate in physics in any way.
		UE_INTERNAL RIGIDPHYSICS_API virtual bool IsActive() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return false;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void Activate()
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void Deactivate()
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}


		// The handle to this body
		UE_INTERNAL RIGIDPHYSICS_API virtual FRigidBodyHandle GetHandle() const = 0;

		// Is this body Static? Static bodies can be moved but have no velocity.
		UE_INTERNAL RIGIDPHYSICS_API virtual bool IsStatic() const = 0;

		// Is this body kinematic? Kinematic bodies can be explicitly moved and have velocity, but do
		// not react to forces, collisions, etc.
		UE_INTERNAL RIGIDPHYSICS_API virtual bool IsKinematic() const = 0;

		// Is this a dynamic body? Dynamic bodies have momentum and react to forces and collisions.
		UE_INTERNAL RIGIDPHYSICS_API virtual bool IsDynamic() const = 0;

		// Make the body dynamic (will only affect Kinematic bodies. Static bodies cannot be made dynamic)
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetIsDynamic(bool bIsDynamic) const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Is this a sleeping dynamic body? Sleeping bodies are dynamic bodies that are ignored by
		// the simulation (as an optimization) until the scene changes in a way that might affect them, 
		// or they are explicitly woken.
		UE_INTERNAL RIGIDPHYSICS_API virtual bool IsSleeping() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return false;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual int32 GetNumShapes() const = 0;
		UE_INTERNAL RIGIDPHYSICS_API virtual FConstRigidShapeInstancePtr GetShape(int32 ShapeIndex) const = 0;

		// Add a Collision Shape
		UE_INTERNAL RIGIDPHYSICS_API virtual void AddShape(const FConstRigidShapeInstancePtr& InShape)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Set the transform and initialize body state (velocity etc.) at the new location.
		UE_INTERNAL RIGIDPHYSICS_API virtual void InitTransform(const FTransform3d& InTransform)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Set the transform without changing any other rigid body state.
		UE_INTERNAL RIGIDPHYSICS_API virtual void UpdateTransform(const FTransform3d& InTransform)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Set the kinematic target. The body will attempt to reach the target at the next
		// tick. Kinematic bodies will always reach the target bscause they do not respond
		// to forces or collisions. Dynamic bodies will only reach their target if their
		// velocity in the absence of interactions (forces, collisions, or other constraints).
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetKinematicTarget(const FTransform3d& InTransform)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Get the current transform. NOTE: This will immediately reflect any recent calls to
		// to InitTransform or UpdateTransform, but will not reflect the latest KinematicTarget
		// until after the next physics tick.
		UE_INTERNAL RIGIDPHYSICS_API virtual FTransform3d GetTransform() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return FTransform3d::Identity;
		}

		// Get the world-space bounds at the current transform
		UE_INTERNAL RIGIDPHYSICS_API virtual FBounds3d GetBounds() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return FBounds3d(FVector3d::Zero(), FVector3d::Zero());
		}

		// TODO: Maybe just Set/GetMassProperties
		UE_INTERNAL RIGIDPHYSICS_API virtual double GetMass() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return 0;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetMass(double InM)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual FVector3d GetInertia() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return FVector3d::Zero();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetInertia(const FVector3d& InInertia)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetCCDEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetMACDEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetSmoothEdgeCollisionsEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetMaxLinearVelocity(float InMax)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetMaxAngularVelocity(float InMax)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetInertiaConditioningEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetGyroscopicTorqueEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetGravityGroup(int32 InId)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetGravityScale(float InScale)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetWakeEventsEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetNumPositionIterations(int32 InNum)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetNumVelocityIterations(int32 InNum)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetNumProjectionIterations(int32 InNum)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetIsSleeping(bool bInSleeping)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
	};


	// This class only exists so that TRigidBodyPtr can have pointer semantics rather than object semantics,
	// and so that we can disable functions based on ContextType
	// See TRigidBodyPtr for comments.
	template<typename ContextType>
	class UE_INTERNAL TRigidBodyPtrImpl
	{
	public:
		using FContext = ContextType;
		using FInterface = IRigidBody;
		using FHandle = FRigidBodyHandle;

		UE_INTERNAL TRigidBodyPtrImpl()
			: BodyRaw(nullptr)
		{
		}

		UE_INTERNAL TRigidBodyPtrImpl(IRigidBody* InBody)
			: BodyRaw(InBody)
		{
		}

		TRigidBodyPtrImpl(const TRigidBodyPtrImpl& InBodyPtr) = delete;

		TRigidBodyPtrImpl(TRigidBodyPtrImpl&& InBodyPtr)
			: BodyRaw(InBodyPtr.BodyRaw)
		{
			InBodyPtr.BodyRaw = nullptr;
		}

		~TRigidBodyPtrImpl()
		{
			Reset();
		}

		UE_INTERNAL void Reset()
		{
			BodyRaw = nullptr;
		}

		UE_INTERNAL bool IsValid() const
		{
			return (BodyRaw != nullptr);
		}

		const FRigidTypeId& GetTypeId() const
		{
			return BodyRaw->GetTypeId();
		}

		FRigidBodyHandle GetHandle() const;

		FRigidBodyContainerHandle GetContainerHandle() const;

		bool IsActive() const
		{
			return BodyRaw->IsActive();
		}

		void Activate()
		{
			BodyRaw->Activate();
		}

		void Deactivate()
		{
			BodyRaw->Deactivate();
		}

		bool IsStatic() const
		{
			return BodyRaw->IsStatic();
		}
		
		bool IsKinematic() const
		{
			return BodyRaw->IsKinematic();
		}

		bool IsDynamic() const
		{
			return BodyRaw->IsDynamic();
		}

		int32 GetNumShapes() const
		{
			return BodyRaw->GetNumShapes();
		}

		FConstRigidShapeInstancePtr GetShape(int32 InShapeIndex) const
		{
			return BodyRaw->GetShape(InShapeIndex);
		}

		void AddShape(const FConstRigidShapeInstancePtr& InShape)
		{
			BodyRaw->AddShape(InShape);
		}

		void InitTransform(const FTransform3d& InTransform)
		{
			BodyRaw->InitTransform(InTransform);
		}

		void UpdateTransform(const FTransform3d& InTransform)
		{
			BodyRaw->UpdateTransform(InTransform);
		}

		void SetKinematicTarget(const FTransform3d& InTransform)
		{
			BodyRaw->SetKinematicTarget(InTransform);
		}

		FTransform3d GetTransform() const
		{
			return BodyRaw->GetTransform();
		}

		FBounds3d GetBounds() const
		{
			return BodyRaw->GetBounds();
		}

		double GetMass() const
		{
			return BodyRaw->GetMass();
		}

		void SetMass(double InMass)
		{
			BodyRaw->SetMass(InMass);
		}

		FVector3d GetInertia() const
		{
			return BodyRaw->GetInertia();
		}

		void SetInertia(const FVector3d& InInertia)
		{
			BodyRaw->SetInertia(InInertia);
		}

		void SetCCDEnabled(bool bInEnabled)
		{
			BodyRaw->SetCCDEnabled(bInEnabled);
		}

		void SetMACDEnabled(bool bInEnabled)
		{
			BodyRaw->SetMACDEnabled(bInEnabled);
		}

		void SetSmoothEdgeCollisionsEnabled(bool bInEnabled)
		{
			BodyRaw->SetSmoothEdgeCollisionsEnabled(bInEnabled);
		}

		void SetMaxLinearVelocity(float InMax)
		{
			BodyRaw->SetMaxLinearVelocity(InMax);
		}
		
		void SetMaxAngularVelocity(float InMax)
		{
			BodyRaw->SetMaxAngularVelocity(InMax);
		}

		void SetInertiaConditioningEnabled(bool bInEnabled)
		{
			BodyRaw->SetInertiaConditioningEnabled(bInEnabled);
		}

		void SetGyroscopicTorqueEnabled(bool bInEnabled)
		{
			BodyRaw->SetGyroscopicTorqueEnabled(bInEnabled);
		}

		void SetGravityGroup(int32 InId)
		{
			BodyRaw->SetGravityGroup(InId);
		}
		
		void SetGravityScale(float InScale)
		{
			BodyRaw->SetGravityScale(InScale);
		}

		void SetWakeEventsEnabled(bool bInEnabled)
		{
			BodyRaw->SetWakeEventsEnabled(bInEnabled);
		}

		void SetNumPositionIterations(int32 InNum)
		{
			BodyRaw->SetNumPositionIterations(InNum);
		}

		void SetNumVelocityIterations(int32 InNum)
		{
			BodyRaw->SetNumVelocityIterations(InNum);
		}

		void SetNumProjectionIterations(int32 InNum)
		{
			BodyRaw->SetNumProjectionIterations(InNum);
		}
		
		void SetIsSleeping(bool bInSleeping)
		{
			BodyRaw->SetIsSleeping(bInSleeping);
		}

		friend bool operator==(const TRigidBodyPtrImpl& L, const TRigidBodyPtrImpl& R) = default;
		friend bool operator!=(const TRigidBodyPtrImpl& L, const TRigidBodyPtrImpl& R) = default;

		UE_INTERNAL IRigidBody* Get() const
		{
			return BodyRaw;
		}

	private:
		// IRigidBody implementation depends on Context type
		IRigidBody* BodyRaw;
	};


	// A handle to a rigid body in a container.
	// This handle may be copied and stored, and can be used to retrieve a
	// body reference by "pinning" it and providing the context.
	// 
	// Example contexts are: 
	// - Read-Only Game-Thread
	// - Read-Write Game Thread
	// - Read-Write Physics-Thread Callback
	//
	class FRigidBodyHandle
	{
	public:
		FRigidBodyHandle() = default;
		FRigidBodyHandle(const FRigidBodyHandle& R) = default;

		UE_INTERNAL FRigidBodyHandle(const FRigidBodyContainerHandle& InBodyContainerHandle, const FRigidObjectId& InBodyId)
			: BodyId(InBodyId)
			, BodyContainerHandle(InBodyContainerHandle)
		{
		}

		const FRigidObjectId& GetId() const
		{
			return BodyId;
		}

		const FRigidBodyContainerHandle& GetContainerHandle() const
		{
			return BodyContainerHandle;
		}

		void Reset()
		{
			BodyContainerHandle.Reset();
			BodyId.Reset();
		}

		// Convert the handle to a pointer in the specified context
		// Impl in RigidContext.h
		template<typename ContextType>
		TRigidBodyPtr<ContextType> Pin(const ContextType& InContext) const;

		friend bool operator==(const FRigidBodyHandle& L, const FRigidBodyHandle& R) = default;
		friend bool operator!=(const FRigidBodyHandle& L, const FRigidBodyHandle& R) = default;

	private:
		FRigidObjectId BodyId;
		FRigidBodyContainerHandle BodyContainerHandle;
	};

	template<typename ContextType>
	FRigidBodyHandle TRigidBodyPtrImpl<ContextType>::GetHandle() const
	{
		if (BodyRaw != nullptr)
		{
			return BodyRaw->GetHandle();
		}
		return FRigidBodyHandle();
	}

	template<typename ContextType>
	FRigidBodyContainerHandle TRigidBodyPtrImpl<ContextType>::GetContainerHandle() const
	{
		return GetHandle().GetContainerHandle();
	}

	//
	// Implementations to avoid circular dependency in headers
	//

	template<typename ContextType>
	TRigidBodyPtr<ContextType> TRigidBodyContainerPtrImpl<ContextType>::GetBody(const FRigidObjectId& InBodyId) const
	{
		return BodyContainerRaw->GetBody(InBodyId);
	}

	template<typename ContextType>
	TRigidBodyPtr<ContextType> TRigidBodyContainerPtrImpl<ContextType>::CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType) const
	{
		return BodyContainerRaw >CreateBody(InName, InMovementType);
	}

	template<typename ContextType>
	void TRigidBodyContainerPtrImpl<ContextType>::DestroyBody(TRigidBodyPtr<FContext>&& InBodyPtr)
	{
		BodyContainerRaw->DestroyBody(InBodyPtr.Get());
	}

	template<typename ContextType>
	TRigidBodyPtr<ContextType> TRigidScenePtrImpl<ContextType>::CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType)
	{
		return SceneRaw->CreateBody(InName, InMovementType);
	}

	template<typename ContextType>
	void TRigidScenePtrImpl<ContextType>::DestroyBody(TRigidBodyPtr<ContextType>&& InBody)
	{
		if (InBody.IsValid())
		{
			SceneRaw->DestroyBody(InBody.Get());
			InBody.Reset();
		}
	}

}

#endif // UE_RIGIDPHYSICS_API_ENABLED