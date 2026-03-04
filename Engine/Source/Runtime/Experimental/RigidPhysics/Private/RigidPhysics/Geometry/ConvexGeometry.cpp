// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/Geometry/ConvexGeometry.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	FConvexGeometry::FConvexGeometry(Chaos::FImplicitConvex3* InImplicit)
		: Implicit(InImplicit)
	{
	}

	FString FConvexGeometry::ToString() const
	{
		return TEXT("Convex");
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
