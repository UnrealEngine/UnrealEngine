// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/CollisionFilterData.h"
#include "Math/Transform.h"
#include "RigidPhysics/Geometry/AnyGeometry.h"
#include "RigidPhysics/RigidShapeInstanceHandle.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidTyped.h"

UE_EXPERIMENTAL(5.8, "The new Chaos API is experimental")
namespace UE::Physics
{
	class UE_INTERNAL IRigidShapeInstance : public IRigidTyped
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IRigidShapeInstance);

		IRigidShapeInstance() = default;
		virtual ~IRigidShapeInstance() = default;

		UE_INTERNAL virtual FRigidShapeInstanceHandle GetHandle() const = 0;

		UE_INTERNAL virtual FAnyGeometry GetGeometry() const = 0;
		// TODO: SetGeometry

		UE_INTERNAL virtual FTransform3f GetLocalTransform() const = 0;
		// TODO: SetLocalTransform

		UE_INTERNAL virtual Chaos::Filter::FShapeFilterData GetShapeFilter() const = 0;
		UE_INTERNAL virtual void SetShapeFilter(const Chaos::Filter::FShapeFilterData& ShapeFilter) = 0;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
