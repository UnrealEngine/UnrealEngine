// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once 

#include "ChaosRigidPhysicsAsync/RigidFwdAsync.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/CollisionFilterData.h"
#include "Math/Transform.h"
#include "RigidPhysics/RigidShapeInstance.h"

namespace Chaos::Rigids::Async
{
	class UE_INTERNAL FRigidShapeInstanceAsync : public UE::Physics::IRigidShapeInstance
	{
		using FShapeFilterData = Chaos::Filter::FShapeFilterData;
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(CHAOSRIGIDPHYSICSASYNC_API, FRigidShapeInstanceAsync);

		FRigidShapeInstanceAsync() = default;
		virtual ~FRigidShapeInstanceAsync() = default;

		UE_INTERNAL static Chaos::FPerShapeData* Create(const UE::Physics::FRigidShapeInstanceSetup& InSetup);

		UE_INTERNAL virtual UE::Physics::FRigidShapeInstanceHandle GetHandle() const override final;
		UE_INTERNAL virtual UE::Physics::FAnyGeometry GetGeometry() const override final;

		UE_INTERNAL virtual FTransform3f GetLocalTransform() const override final;
		UE_INTERNAL virtual FShapeFilterData GetShapeFilter() const override final;
		UE_INTERNAL virtual void SetShapeFilter(const FShapeFilterData& ShapeFilter) override final;

		UE_INTERNAL Chaos::FPerShapeData* PerShapeData = nullptr;
		UE_INTERNAL UE::Physics::FRigidShapeInstanceHandle Handle;
		UE_INTERNAL bool bAttachedToBody = false;
	};
} // namespace Chaos::Rigids::Async

#endif // UE_RIGIDPHYSICS_API_ENABLED
