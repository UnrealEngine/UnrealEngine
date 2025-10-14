// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidScene.h"

namespace UE::Physics::Private
{
	class UE_INTERNAL FRigidAccessor
	{
	public:
		UE_INTERNAL static const FRigidBodyId& GetRigidBodyId(const FRigidBodyHandle& BodyHandle)
		{
			return BodyHandle.BodyId;
		}

		UE_INTERNAL static uint64 GetRigidBodyIdInt(const FRigidBodyHandle& BodyHandle)
		{
			return BodyHandle.BodyId.IntId;
		}

		UE_INTERNAL static uint64 GetRigidBodyIdInt(const FRigidBodyId& BodyId)
		{
			return BodyId.IntId;
		}

		template<typename ContextType>
		UE_INTERNAL static TRigidScenePtr<ContextType> MakeRigidScenePtr(const ContextType& Context, IRigidScene* Scene)
		{
			return TRigidScenePtr<ContextType>(Scene);
		}

		template<typename ContextType>
		UE_INTERNAL static IRigidScene* GetIRigidScene(const TRigidScenePtr<ContextType>& InScenePtr)
		{
			return InScenePtr.SceneImpl.SceneRaw;
		}

		template<typename ContextType>
		UE_INTERNAL static IRigidBody* GetIRigidBody(const TRigidBodyPtr<ContextType>& InBodyPtr)
		{
			return InBodyPtr.BodyImpl.BodyRaw;
		}

	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED
