// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/Geometry/TriangleMeshGeometry.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	FTriangleMeshGeometry::FTriangleMeshGeometry(Chaos::FTriangleMeshImplicitObject* InImplicit)
		: Implicit(InImplicit)
	{
	}

	FString FTriangleMeshGeometry::ToString() const
	{
		return TEXT("TriangleMesh");
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
