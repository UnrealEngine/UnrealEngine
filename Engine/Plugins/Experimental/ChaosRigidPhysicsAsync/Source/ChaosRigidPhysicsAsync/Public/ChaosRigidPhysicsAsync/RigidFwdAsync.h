// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once 

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Framework/Threading.h"

namespace Chaos::Rigids::Async
{
	class UE_INTERNAL FRigidBodyAsyncGT;
	class UE_INTERNAL FRigidBodyAsyncPT;
	class UE_INTERNAL FRigidBodyContainerAsyncGT;
	class UE_INTERNAL FRigidBodyContainerAsyncPT;
	class UE_INTERNAL FRigidSceneAsyncGT;
	class UE_INTERNAL FRigidSceneAsyncPT;
}

namespace Chaos::Rigids::Async::Private
{
	using UE_INTERNAL FRigidAccessor = UE::Physics::Private::FRigidAccessor;
}

// Enable asserts if we have a context to check (not TEST or SHIPPING builds)
#if PHYSICS_THREAD_CONTEXT && DO_CHECK
#define CHAOSRIGIDPHYSICSASYNC_CHECK(X) check(X)
#else
#define CHAOSRIGIDPHYSICSASYNC_CHECK(X)
#endif

#endif // UE_RIGIDPHYSICS_API_ENABLED