// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/Internal/IRigidBodyContainer.h"
#include "RigidPhysics/RigidBodyContainerHandle.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"
#include "RigidPhysics/RigidObjectRegistry.h"
#include "RigidPhysics/RigidTyped.h"

namespace UE::Physics
{
	// Utility wrapper around IRigidBodyContainer that adds Context and allows
	// TRigidBodyContainerPtr to have pointer semantics without exposing IRigidBodyContainer
	template<typename ContextType>
	class UE_INTERNAL TRigidBodyContainerPtrImpl
	{
	public:
		using FContext = ContextType;
		using FInterface = IRigidBodyContainer;
		using FHandle = FRigidBodyContainerHandle;
		using FRigidScenePtr = TRigidScenePtr<FContext>;

		UE_INTERNAL TRigidBodyContainerPtrImpl(IRigidBodyContainer* InBodyContainer)
			: BodyContainerRaw(InBodyContainer)
		{
		}

		virtual ~TRigidBodyContainerPtrImpl()
		{
		}

		UE_INTERNAL void Reset()
		{
			BodyContainerRaw = nullptr;
		}

		UE_INTERNAL bool IsValid() const
		{
			return (BodyContainerRaw != nullptr);
		}

		const FRigidTypeId& GetTypeId() const
		{
			return BodyContainerRaw->GetTypeId();
		}

		FRigidObjectId GetId() const
		{
			return BodyContainerRaw->GetId();
		}

		FRigidBodyContainerHandle GetHandle() const
		{
			return BodyContainerRaw->GetHandle();
		}

		bool IsInScene() const
		{
			return BodyContainerRaw->IsInScene();
		}

		int32 GetNumBodies() const
		{
			return BodyContainerRaw->GetNumBodies();
		}

		TRigidBodyPtr<FContext> GetBody(const FRigidObjectId& InBodyId) const
		{
			return BodyContainerRaw->GetBody(InBodyId);
		}

		TRigidBodyPtr<FContext> CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType) const
		{
			return BodyContainerRaw->CreateBody(InName, InMovementType);
		}

		void DestroyBody(TRigidBodyPtr<FContext>&& InBodyPtr)
		{
			BodyContainerRaw->DestroyBody(InBodyPtr.Get());
		}

		UE_INTERNAL IRigidBodyContainer* Get() const
		{
			return BodyContainerRaw;
		}

	private:
		// Pointer to implementation, object depends on Context type
		IRigidBodyContainer* BodyContainerRaw;
	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED