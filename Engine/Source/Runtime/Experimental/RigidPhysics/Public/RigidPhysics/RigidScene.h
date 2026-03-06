// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/Internal/IRigidScene.h"
#include "RigidPhysics/RigidLockable.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"
#include "RigidPhysics/RigidSceneHandle.h"
#include "RigidPhysics/RigidTyped.h"
#include "Templates/SharedPointer.h"

UE_EXPERIMENTAL(5.8, "The new Chaos API is experimental")
namespace UE::Physics
{
	// A wrapper around IRigidScene.
	// Exists only to give pointer semantics to TRigidScenePtr.
	template <typename ContextType>
	class UE_INTERNAL TRigidScenePtrImpl
	{
	public:
		using FContext = ContextType;
		using FInterface = IRigidScene;
		using FHandle = FRigidSceneHandle;

		UE_INTERNAL TRigidScenePtrImpl() = default;
		UE_INTERNAL TRigidScenePtrImpl(IRigidScene* InScene)
			: SceneRaw(InScene)
		{
		}
		~TRigidScenePtrImpl() = default;

		bool IsValid() const
		{
			return (SceneRaw != nullptr);
		}

		FRigidSceneHandle GetHandle() const
		{
			return SceneRaw->GetHandle();
		}

		IRigidBodyContainer* GetBodyContainer(const FRigidObjectId& InBodyContainerId) const
		{
			return SceneRaw->GetBodyContainer(InBodyContainerId);
		}

		IRigidGeometryCollection* GetGeometryCollection(const FRigidObjectId& InGeometryCollectionId) const
		{
			return SceneRaw->GetGeometryCollection(InGeometryCollectionId);
		}

		void RegisterModifier(IRigidSceneModifier* Modifier)
		{
			SceneRaw->RegisterModifier(Modifier);
		}

		void UnregisterModifier(IRigidSceneModifier* Modifier)
		{
			SceneRaw->UnregisterModifier(Modifier);
		}

		TRigidBodyPtr<FContext> CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType)
		{
			return SceneRaw->CreateBody(InName, InMovementType);
		}

		void DestroyBody(TRigidBodyPtr<FContext>&& InBody)
		{
			if (InBody.IsValid())
			{
				SceneRaw->DestroyBody(InBody.Get());
				InBody.Reset();
			}
		}

		TRigidGeometryCollectionPtr<FContext> CreateGeometryCollection(const FRigidDebugName& InName, const FSimulationParameters& InParameters)
		{
			return SceneRaw->CreateGeometryCollection(InName, InParameters);
		}

		void DestroyGeometryCollection(TRigidGeometryCollectionPtr<ContextType>&& InGC)
		{
			SceneRaw->DestroyGeometryCollection(InGC.Get());
			InGC.Reset();
		}

		TJointConstraint6DOFPtr<FContext> CreateJointConstraint6DOF()
		{
			return SceneRaw->CreateJointConstraint6DOF();
		}

		void DestroyJointConstraint(TJointConstraint6DOFPtr<FContext>&& InConstraint)
		{
			if (InConstraint.IsValid())
			{
				SceneRaw->DestroyJointConstraint(InConstraint.Get());
				InConstraint.Reset();
			}
		}

		UE_INTERNAL IJointConstraint* GetJointConstraint(const FRigidObjectId& InConstraintId) const
		{
			return SceneRaw->GetJointConstraint(InConstraintId);
		}

		bool Query(const FRigidQueryDesc& QueryDesc, TArray<FRigidQueryHit>& OutHits)  const
		{
			return SceneRaw->Query(QueryDesc, OutHits);
		}

		void Tick(float Dt)
		{
			SceneRaw->Tick(Dt);
		}

		UE_INTERNAL void Reset()
		{
			SceneRaw = nullptr;
		}

		UE_INTERNAL IRigidScene* Get() const
		{
			return SceneRaw;
		}

	private:
		IRigidScene* SceneRaw = nullptr;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
