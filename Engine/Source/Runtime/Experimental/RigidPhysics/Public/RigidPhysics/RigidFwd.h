// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// A define to allow us to toggle between old and new APIs in BodyInstance etc
// Also can be searched to identify all engine changes required to change to the new API
//
// NOTE: Do not check this in set to 1 until we are done!!
// For now it is set only in Test Target.cs files like this:
//   GlobalDefinitions.Add("UE_RIGIDPHYSICS_API_ENABLED=1");
//
#ifndef UE_RIGIDPHYSICS_API_ENABLED
#define UE_RIGIDPHYSICS_API_ENABLED 0
#endif

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Templates/SharedPointer.h"

#if DO_CHECK

// Enable checks in the Rigid accessors. This can add significant overhead.
#define UE_RIGIDPHYSICS_CHECK(expr) check(expr)
#define UE_RIGIDPHYSICS_CHECKF(expr, format, ...) checkf(expr, format, ##__VA_ARGS__)

// Enable scene handle safety where we assert that the handle is still valid when accessed.
// NOTE: When disabled, the scene handle wraps a raw pointer and we have no way of knowing
// whether the referenced object still exists or not. It is therefre an error to ever use a 
// scene handle after the scene is destroyed, even if UE_RIGIDPHYSICS_HANDLE_SAFTEY_ENABLED=1
// Safety comes at the cost of pinning a weak pointer whenever the scene is accessed, which
// can add up if the scene is pinned many times. Shipping builds should probably disable
// handle safety unless you are trying to track down a handle lifetime issue.
#define UE_RIGIDPHYSICS_HANDLE_SAFTEY_ENABLED 1

#else
#define UE_RIGIDPHYSICS_CHECK(X)
#define UE_RIGIDPHYSICS_CHECKF(expr, format, ...)
#define UE_RIGIDPHYSICS_HANDLE_SAFTEY_ENABLED 0
#endif


// NOTES
// 
// Using SharedPtr and WeakPtr in a few places where they are technically required, 
// but in practice may not be (e.g., FBodyHandle). However this is hidden as
// an implementation detail so we have the option to switch to raw pointers if we
// can guarantee lifetime, or retain pointer tracking in non-ship builds, etc.
//

// Math/Bounds.h
template<typename T> struct TBounds;
using FBounds3f = TBounds< float >;
using FBounds3d = TBounds< double >;

namespace UE::Physics
{
	class FRigidBodyHandle;
	class FRigidBodyId;
	class FRigidBodyContainerHandle;
	class FRigidBodyContainerId;
	class FRigidQueryDesc;
	class FRigidQueryHit;
	class FRigidSceneHandle;

	class IRigidBody;
	class IRigidBodyContainer;
	class IRigidQuery;
	class IRigidScene;
	class IRigidSceneModifier;

	template<typename ContextType> class TConstLockedRigidSceneHandle;
	template<typename ContextType> class TRigidScenePtr;
	template<typename ContextType> class TRigidScenePtrImpl;
	template<typename ContextType> class TRigidBodyPtr;
	template<typename ContextType> class TRigidBodyPtrImpl;
	template<typename ContextType> class TRigidBodyContainerPtr;
	template<typename ContextType> class TRigidBodyContainerPtrImpl;

	using FRigidSceneSharedPtr = TSharedPtr<IRigidScene, ESPMode::ThreadSafe>;
	using FRigidSceneWeakPtr = TWeakPtr<IRigidScene, ESPMode::ThreadSafe>;
	using FRigidBodyContainerSharedPtr = TSharedPtr<IRigidBodyContainer, ESPMode::ThreadSafe>;
	using FRigidBodyContainerWeakPtr = TWeakPtr<IRigidBodyContainer, ESPMode::ThreadSafe>;

	using FRigidNamePtr = TSharedPtr<FString, ESPMode::ThreadSafe>;
}

namespace UE::Physics
{
	// Physics execution is split into Game and Simulation contexts. In async
	// modes, these are on different threads.
	enum class EContextEnv
	{
		Game,
		Sim,
	};

	// The context must be locked before reading or writing to any objects in physics.
	// The lock may be read-only or read-write.
	enum class EContextLockType
	{
		None,
		ReadOnly,
		ReadWrite,
	};

	class FSimContextRW;
	template<EContextLockType LockTypeParam> class TGameContext;
	using FGameContextRO = TGameContext<EContextLockType::ReadOnly>;
	using FGameContextRW = TGameContext<EContextLockType::ReadWrite>;
}

namespace UE::Physics::Private
{
	class UE_INTERNAL FRigidAccessor;
}

#endif // UE_RIGIDPHYSICS_API_ENABLED