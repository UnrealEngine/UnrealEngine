// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidBodyContainerHandle.h"
#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"

namespace UE::Physics
{
	class IRigidBody;
	template <typename ContextType>
	class UE_INTERNAL TRigidBodyPtrImpl;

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
		FRigidBodyHandle(const FRigidBodyHandle&) = default;

		UE_INTERNAL RIGIDPHYSICS_API FRigidBodyHandle(const FRigidBodyContainerHandle& InBodyContainerHandle, const FRigidObjectId& InBodyId);

		friend bool operator==(const FRigidBodyHandle&, const FRigidBodyHandle&) = default;
		friend bool operator!=(const FRigidBodyHandle&, const FRigidBodyHandle&) = default;

		// Convert the handle to a pointer in the specified context.
		template <typename ContextType>
		TRigidBodyPtr<ContextType> Pin(const ContextType& InContext) const
		{
			if (InContext.IsValid())
			{
				if (TRigidBodyContainerPtr<ContextType> BodyContainer = BodyContainerHandle.Pin(InContext))
				{
					return PinInternal(BodyContainer.Get());
				}
			}
			return TRigidBodyPtr<ContextType>();
		}

		UE_INTERNAL RIGIDPHYSICS_API const FRigidObjectId& GetId() const;
		UE_INTERNAL RIGIDPHYSICS_API const FRigidBodyContainerHandle& GetContainerHandle() const;
		UE_INTERNAL RIGIDPHYSICS_API void Reset();

	private:
		RIGIDPHYSICS_API IRigidBody* PinInternal(const IRigidBodyContainer* Container) const;

		FRigidObjectId BodyId;
		FRigidBodyContainerHandle BodyContainerHandle;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED