// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/Convex.h"

UE_EXPERIMENTAL(5.8, "The new Chaos API is experimental")
namespace UE::Physics
{
	class FConvexGeometry
	{
	public:
		UE_INTERNAL FConvexGeometry() = default;
		UE_INTERNAL RIGIDPHYSICS_API FConvexGeometry(Chaos::FImplicitConvex3* InImplicit);

		bool operator==(const FConvexGeometry&) const = default;
		bool operator!=(const FConvexGeometry&) const = default;

		RIGIDPHYSICS_API FString ToString() const;

	private:
		Chaos::FConvexPtr Implicit;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
