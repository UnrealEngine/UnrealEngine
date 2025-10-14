// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Math/Bounds.h"
#include "Misc/Crc.h"
#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidScene.h"
#include "Templates/SharedPointer.h"

// NOTES
// 
// Using SharedPtr and WeakPtr in a few places where they are technically required, 
// but in practice may not be (e.g., FBodyHandle). However this is hidden as
// an implementation detail so we have the option to switch to raw pointers if we
// can guarantee lifetime, or retain pointer tracking in non-ship builds, etc.
//

extern uint32 GetTypeHash(UE::Physics::FRigidBodyId& RigidBodyId);

namespace UE::Physics
{
	// An ID for a rigid body that is guaranteed to be unique and never reused
	// within its container. There is no guarantee of uniqueness between
	// containers, which means you need a Conainer + BodyId to access a body.
	// (see FRigidBodyHandle, and FRigidBodyContainerHandle).
	class FRigidBodyId
	{
	public:
		FRigidBodyId()
			: IntId(INDEX_NONE)
		{
		}

		explicit FRigidBodyId(uint64 InId)
			: IntId(InId)
		{
		}

		void Reset()
		{
			IntId = INDEX_NONE;
		}

		friend bool operator==(const FRigidBodyId& L, const FRigidBodyId& R) = default;
		
		friend bool operator<(const FRigidBodyId& L, const FRigidBodyId& R)
		{
			return L.IntId < R.IntId;
		}
		
		friend uint32 GetTypeHash(const FRigidBodyId& BodyId)
		{ 
			return GetTypeHash(BodyId.IntId);
		}

	private:
		friend class Private::FRigidAccessor;

		uint64 IntId;
	};

	// The full rigid body API. There will be several implementations of this API. E.g., synchronous
	// physics, asynchronous physics, immediate physics, remote physics, etc.
	// NOTE: for some implementations like async physics, there are both Game- and Physics-Context
	// implementations within the async implementation. Locking a handle will return the object 
	// appropriate for the context.
	class RIGIDPHYSICS_API IRigidBody
	{
	public:
		IRigidBody();
		virtual ~IRigidBody();

		virtual bool IsValid() const = 0;
		virtual bool IsInScene() const = 0;

		// The ID for this body. This is only guaranteed to be unique in its container.
		// i.e., you need a Conainer+ID to access a body (or a FRigidBodyHandle).
		virtual FRigidBodyId GetBodyId() const = 0;

		// The handle to this body
		virtual FRigidBodyHandle GetBodyHandle() const = 0;

		// Is this body Static? Static bodies can be moved but have no velocity.
		virtual bool IsStatic() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return true;
		}

		// Is this body kinematic? Kinematic bodies can be explicitly moved and have velocity, but do
		// not react to forces, collisions, etc.
		virtual bool IsKinematic() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return false;
		}

		// Is this a dynamic body? Dynamic bodies have momentum and react to forces and collisions.
		virtual bool IsDynamic() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return false;
		}

		// Is this a sleeping dynamic body? Sleeping bodies are dynamic bodies that are ignored by
		// the simulation (as an optimization) until the scene changes in a way that might affect them, 
		// or they are explicitly woken.
		virtual bool IsSleeping() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return false;
		}

		// Set the transform and initialize body state (velocity etc.) at the new location.
		virtual void InitTransform(const FTransform& InTransform)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Set the transform without changing any other rigid body state.
		virtual void UpdateTransform(const FTransform& InTransform)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Set the kinematic target. The body will attempt to reach the target at the next
		// tick. Kinematic bodies will always reach the target bscause they do not respond
		// to forces or collisions. Dynamic bodies will only reach their target if their
		// velocity in the absence of interactions (forces, collisions, or other constraints).
		virtual void SetKinematicTarget(const FTransform& InTransform)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Get the current transform. NOTE: This will immediately reflect any recent calls to
		// to InitTransform or UpdateTransform, but will not reflect the latest KinematicTarget
		// until after the next physics tick.
		virtual FTransform GetTransform() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return FTransform::Identity;
		}

		// Get the world-space bounds at the current transform
		virtual FBounds3d GetBounds() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return FBounds3d(FVector3d::Zero(), FVector3d::Zero());
		}

		// TODO: Maybe just Set/GetMassProperties
		virtual double GetMass() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return 0;
		}

		virtual void SetMass(double InM)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		virtual void SetCCDEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		virtual void SetMACDEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetSmoothEdgeCollisionsEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		virtual void SetMaxLinearVelocity(float InMax)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetMaxAngularVelocity(float InMax)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetInertiaConditioningEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetGyroscopicTorqueEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		virtual void SetGravityGroup(int32 InId)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetGravityScale(float InScale)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		virtual void SetWakeEventsEnabled(bool bInEnabled)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetNumPositionIterations(int32 InNum)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetNumVelocityIterations(int32 InNum)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetNumProjectionIterations(int32 InNum)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void SetIsSleeping(bool bInSleeping)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

	protected:

		virtual const char* GetTypeName() const
		{
			return "Unknown";
		}
	};

	// Internal API for rigid bodies. Not intended for public use.
	class RIGIDPHYSICS_API IRigidBodyInternal : public IRigidBody
	{
	public:
		IRigidBodyInternal() {}
		virtual ~IRigidBodyInternal() {}

		virtual void SetSpatialIdx() {}
	};


	// This class only exists so that TRigidBodyPtr can have pointer semantics rather than object semantics.
	// See TRigidBodyPtr for comments.
	template<typename ContextType>
	class TRigidBodyPtrImpl
	{
	public:
		using FContext = ContextType;
		using FRigidScenePtr = TRigidScenePtr<ContextType>;

		~TRigidBodyPtrImpl()
		{
			Reset();
		}

		// Forward to IRigidBody. See IRigidBody for comments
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

		void InitTransform(const FTransform& InTransform)
		{
			BodyRaw->InitTransform(InTransform);
		}

		void UpdateTransform(const FTransform& InTransform)
		{
			BodyRaw->UpdateTransform(InTransform);
		}

		void SetKinematicTarget(const FTransform& InTransform)
		{
			BodyRaw->SetKinematicTarget(InTransform);
		}

		FTransform GetTransform() const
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

	private:
		friend class Private::FRigidAccessor;
		friend class TRigidBodyPtr<FContext>;

		TRigidBodyPtrImpl(const TRigidBodyPtrImpl& R) = default;
		TRigidBodyPtrImpl(TRigidBodyPtrImpl&& R) = default;

		TRigidBodyPtrImpl(IRigidBody* InBody)
			: BodyRaw(InBody)
			, SceneLock()
		{
		}

		// NOTE: Receiving a transient lock, so we must store it
		void Lock(FRigidScenePtr&& InScene)
		{
			SceneLock = MoveTemp(InScene);
		}

		void Reset()
		{
			BodyRaw = nullptr;
		}

		bool IsValid() const
		{
			return (BodyRaw != nullptr);
		}

		// IRigidBody implementation depends on Context type
		IRigidBody* BodyRaw;

		// Holds a lock on the scene (if set)
		FRigidScenePtr SceneLock;
	};


	// A context-aware IRigidBody pointer that simply forwards all context-legal operations to IRigidBody. 
	// Provides access to a restricted RigidBody API where the restrictions depend on the context 
	// (template-parameter), and attempts to call disallowed functions (in the context) produce compiler errors.
	// 
	// Uses pointer semantics and may be "null". Check IsValid() before dereferencing. Also implicitly casts 
	// to boolean for validity checks.
	// 
	// Cannot be copied or stored - use FRigidBodyHandle for that.
	template<typename ContextType>
	class TRigidBodyPtr
	{
	public:
		using FContext = ContextType;
		using FRigidBodyPtrImpl = TRigidBodyPtrImpl<FContext>;
		using FRigidBodyContainerPtr = TRigidBodyContainerPtr<FContext>;
		using FRigidScenePtr = TRigidScenePtr<ContextType>;

		TRigidBodyPtr()
			: BodyImpl(nullptr)
		{
		}

		~TRigidBodyPtr()
		{
		}

		// Has this pointer been initialized with a body pointer?
		bool IsValid() const
		{
			return BodyImpl.IsValid();
		}

		// Auto cast to bool to support using in if statements:
		//	if (TRigidBodyPtr<FGameContextRO> Body = BodyHandle.LockRO())...
		operator bool() const
		{
			return IsValid();
		}

		// Get the handle for this body
		FRigidBodyHandle GetHandle() const;

		operator FRigidBodyHandle() const;

		// Pointer sematics
		const FRigidBodyPtrImpl* operator->() const
		{
			checkf(IsValid(), TEXT("Check IsValid() before dereferencing"));
			return &BodyImpl;
		}

		// Pointer sematics
		FRigidBodyPtrImpl* operator->() const requires (FContext::bWriteEnabled)
		{
			checkf(IsValid(), TEXT("Check IsValid() before dereferencing"));
			return &BodyImpl;
		}

		friend bool operator==(const TRigidBodyPtr& L, const TRigidBodyPtr& R) = default;
		friend bool operator!=(const TRigidBodyPtr& L, const TRigidBodyPtr& R) = default;

	private:
		friend class Private::FRigidAccessor;
		friend class TRigidBodyContainerPtrImpl<FContext>;
		friend class TRigidScenePtrImpl<FContext>;
		friend class FRigidBodyHandle;

		TRigidBodyPtr(const TRigidBodyPtr& R) = default;
		TRigidBodyPtr(TRigidBodyPtr&& R) = default;

		// Create a pointer with no scene lock. Used in situations were the scene is known to  be 
		// locked before the rigid body pointer is retrieved from the ID. This will be when 
		// the user wants to use multiple physics objects under one lock.
		TRigidBodyPtr(IRigidBody* InBody)
			: BodyImpl(InBody)
		{
		}

		// NOTE: Receiving a transient lock, so we must store it. Should be used
		// when only a small number of physics objects are being accessed and extra locking
		// overhead is not an issue. Otherise an external scene lock is preferred.
		TRigidBodyPtr& Lock(FRigidScenePtr&& InScene)
		{
			BodyImpl.Lock(MoveTemp(InScene));
			return *this;
		}

		mutable FRigidBodyPtrImpl BodyImpl;
	};


	// A handle to a rigid body in a container.
	// This handle may be copied and stored, and can be used to retrieve a useful
	// body reference by "locking" it and providing the necessary context.
	// 
	// Example contexts are: 
	// - Read-Only Game-Thread
	// - Read-Write Game Thread
	// - Physics-Thread BeginTick Callback
	// - etc.
	//
	// NOTE: If you have many bodies from the same container, it will be more efficient
	// to store a set of BodyIds separately from the ContainerHandle. See TRigidBodyPtr.
	//
	class FRigidBodyHandle
	{
	public:
		FRigidBodyHandle() = default;

		FRigidBodyHandle(const FRigidBodyContainerHandle& InBodyContainerHandle, const FRigidBodyId& InBodyId)
			: BodyContainerHandle(InBodyContainerHandle)
			, BodyId(InBodyId)
		{
		}

		void Reset()
		{
			BodyContainerHandle.Reset();
			BodyId.Reset();
		}

		const FRigidSceneHandle& GetSceneHandle() const
		{
			return BodyContainerHandle.GetSceneHandle();
		}

		const FRigidBodyContainerHandle& GetContainerHandle() const
		{
			return BodyContainerHandle;
		}

		const FRigidBodyId& GetBodyId() const
		{
			return BodyId;
		}

		// Get a pointer to the GameContext rigid body and hold a read-lock on the scene for the duration of the pointer.
		TRigidBodyPtr<FGameContextRO> LockRO() const
		{
			// NOTE: Passing a transient lock.
			return Lock(GetSceneHandle().LockRO());
		}

		// Get a pointer to the GameContext rigid body and hold a write-lock on the scene for the duration of the pointer.
		TRigidBodyPtr<FGameContextRW> LockRW() const
		{
			// NOTE: Passing a transient lock.
			return Lock(GetSceneHandle().LockRW());
		}

		// Get a pointer to the Context-specific rigid body. This does not hold a lock on the scene,
		// which is assumed to be locked externally with a TRigidScenePtr whose lifetime
		// exceeds this pointer. Using this pointer after the external lock is released will 
		// cause race conditions and random crashes.
		template<typename ContextType>
		TRigidBodyPtr<ContextType> Pin(const TRigidScenePtr<ContextType>& InScene) const
		{
			if (TRigidBodyContainerPtr<ContextType> Container = BodyContainerHandle.Pin(InScene))
			{
				return Container->GetRigidBody(BodyId);
			}
			return TRigidBodyPtr<ContextType>();
		}

		friend bool operator==(const FRigidBodyHandle& L, const FRigidBodyHandle& R) = default;
		friend bool operator!=(const FRigidBodyHandle& L, const FRigidBodyHandle& R) = default;

	private:
		friend class Private::FRigidAccessor;

		// Rvalue version is private and deleted to prevent users from being able to Pin with a
		// lock whose lifetime is limited to the scope of the call. Do not implement this 
		// as it could easily be used incorrectly. See Lock() instead.
		template<typename ContextType>
		TRigidBodyPtr<ContextType> Pin(TRigidScenePtr<ContextType>&& InScene) const = delete;

		// NOTE: Receiving a transient lock, so we must store it in RigidBodyPtr.
		template<typename ContextType>
		TRigidBodyPtr<ContextType> Lock(TRigidScenePtr<ContextType>&& InScene) const
		{
			return Pin(InScene).Lock(MoveTemp(InScene));
		}

		FRigidBodyContainerHandle BodyContainerHandle;
		FRigidBodyId BodyId;
	};


	template<typename ContextType>
	FRigidBodyHandle TRigidBodyPtr<ContextType>::GetHandle() const
	{
		if (IsValid())
		{
			return BodyImpl.BodyRaw->GetBodyHandle();
		}
		return FRigidBodyHandle();
	}

	template<typename ContextType>
	TRigidBodyPtr<ContextType>::operator FRigidBodyHandle() const
	{
		return GetHandle();
	}

	//
	// Container implementations to avoid circular dependency in headers
	//

	template<typename ContextType>
	TRigidBodyPtr<ContextType> TRigidBodyContainerPtrImpl<ContextType>::GetRigidBody(const FRigidBodyId& BodyId) const
	{
		UE_RIGIDPHYSICS_CHECK(IsValid());
		return TRigidBodyPtr<ContextType>(BodyContainerRaw->GetRigidBody(BodyId));
	}

	//
	// Scene implementations to avoid circular dependency in headers
	//

	template<typename ContextType>
	TRigidBodyPtr<ContextType> TRigidScenePtrImpl<ContextType>::CreateRigidBody(const FRigidNamePtr& InName, ERigidMovementType InMovementType) const
	{
		UE_RIGIDPHYSICS_CHECK(IsValid());
		return TRigidBodyPtr<FContext>(SceneRaw->CreateRigidBody(InName, InMovementType));
	}

	template<typename ContextType>
	void TRigidScenePtrImpl<ContextType>::DestroyRigidBody(const FRigidBodyHandle& BodyHandle) const
	{
		UE_RIGIDPHYSICS_CHECK(IsValid());
		SceneRaw->DestroyRigidBody(BodyHandle);
	}

	template<typename ContextType>
	void TRigidScenePtrImpl<ContextType>::RegisterRigidBody(const FRigidBodyHandle& BodyHandle)
	{
		UE_RIGIDPHYSICS_CHECK(IsValid());
		SceneRaw->RegisterRigidBody(BodyHandle);
	}

	template<typename ContextType>
	void TRigidScenePtrImpl<ContextType>::UnregisterRigidBody(const FRigidBodyHandle& BodyHandle)
	{
		UE_RIGIDPHYSICS_CHECK(IsValid());
		SceneRaw->UnregisterRigidBody(BodyHandle);
	}

	template<typename ContextType>
	TRigidBodyContainerPtr<ContextType> TRigidScenePtrImpl<ContextType>::GetRigidBodyContainer(const FRigidBodyContainerId& InBodyContainerId) const
	{
		UE_RIGIDPHYSICS_CHECK(IsValid());
		return TRigidBodyContainerPtr<ContextType>(SceneRaw->GetRigidBodyContainer(InBodyContainerId));
	}

}

#endif // UE_RIGIDPHYSICS_API_ENABLED