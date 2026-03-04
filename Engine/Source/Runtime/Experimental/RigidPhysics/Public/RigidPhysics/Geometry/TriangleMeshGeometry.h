// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/TriangleMeshImplicitObject.h"

UE_EXPERIMENTAL(5.8, "The new Chaos API is experimental")
namespace UE::Physics
{
	class FTriangleMeshGeometry
	{
	public:
		UE_INTERNAL FTriangleMeshGeometry() = default;
		UE_INTERNAL RIGIDPHYSICS_API FTriangleMeshGeometry(Chaos::FTriangleMeshImplicitObject* InImplicit);

		bool operator==(const FTriangleMeshGeometry&) const = default;
		bool operator!=(const FTriangleMeshGeometry&) const = default;

		RIGIDPHYSICS_API FString ToString() const;

	private:
		Chaos::FTriangleMeshImplicitObjectPtr Implicit;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
