// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once 

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	class FRigidSceneSettingsAsync;
}

// Internal fwd decls
namespace Chaos::Rigids::Async
{
	class UE_INTERNAL FRigidBodyAsyncGT;
	class UE_INTERNAL FRigidBodyAsyncPT;
	class UE_INTERNAL FRigidBodyPoolAsyncGT;
	class UE_INTERNAL FRigidBodyPoolAsyncPT;
	class UE_INTERNAL FRigidGeometryCollectionAsyncGT;
	class UE_INTERNAL FRigidGeometryCollectionAsyncPT;
	class UE_INTERNAL FRigidSceneAsyncGT;
	class UE_INTERNAL FRigidSceneAsyncPT;
}

#endif // UE_RIGIDPHYSICS_API_ENABLED