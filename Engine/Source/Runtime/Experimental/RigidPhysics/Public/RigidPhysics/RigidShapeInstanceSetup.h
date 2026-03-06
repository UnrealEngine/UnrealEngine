// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED
#include "Math/Transform.h"
#include "RigidPhysics/Geometry/AnyGeometry.h"

UE_EXPERIMENTAL(5.8, "The new Chaos API is experimental")
namespace UE::Physics
{
	class FRigidShapeInstanceSetup
	{
	public:
		FRigidShapeInstanceSetup(const FAnyGeometry& InGeometry)
			: Geometry(InGeometry)
		{
		}

		FAnyGeometry Geometry;
		FTransform3f LocalTransform;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
