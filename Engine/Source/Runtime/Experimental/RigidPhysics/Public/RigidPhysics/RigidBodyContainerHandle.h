// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"
#include "RigidPhysics/RigidSceneHandle.h"

namespace UE::Physics
{
	template <typename ContextType>
	class UE_INTERNAL TRigidBodyContainerPtrImpl;

	class FRigidBodyContainerHandle
	{
	public:
		FRigidBodyContainerHandle() = default;
		UE_INTERNAL RIGIDPHYSICS_API FRigidBodyContainerHandle(const FRigidSceneHandle& InSceneHandle, const FRigidObjectId& InBodyContainerId);

		friend bool operator==(const FRigidBodyContainerHandle&, const FRigidBodyContainerHandle&) = default;
		friend bool operator!=(const FRigidBodyContainerHandle&, const FRigidBodyContainerHandle&) = default;

		// Convert the handle to a pointer in the specified context.
		template <typename ContextType>
		TRigidBodyContainerPtr<ContextType> Pin(const ContextType& InContext) const
		{
			// NOTE: we don't use our copy of SceneHandle here (or anywhere!)
			// TODO @ JoshD: This seems wrong. We need some safety checking here...
			if (InContext.IsValid())
			{
				const IRigidScene* Scene = InContext.GetScene().Get();
				return PinInternal(Scene);
			}
			return nullptr;
		}

		UE_INTERNAL RIGIDPHYSICS_API void Reset();
		UE_INTERNAL RIGIDPHYSICS_API const FRigidObjectId& GetId() const;

		// NOTE: We don't really need the scene handle because it is provided by the Context
		// in Pin(). It is only needed for the debugger visualizers (see RigidPhysics.natvis).
		// TODO_CHAOSAPI: Consider making SceneHandle shipping only
		UE_INTERNAL RIGIDPHYSICS_API const FRigidSceneHandle GetSceneHandle() const;

	private:
		RIGIDPHYSICS_API IRigidBodyContainer* PinInternal(const IRigidScene* InScene) const;

		FRigidObjectId BodyContainerId;
		FRigidSceneHandle SceneHandle;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED