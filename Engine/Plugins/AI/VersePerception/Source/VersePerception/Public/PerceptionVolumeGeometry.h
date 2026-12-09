// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/Convex.h"
#include "CoreMinimal.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/SphereElem.h"
#include "PhysicsEngine/SphylElem.h"
#include "PhysicsEngine/TaperedCapsuleElem.h"

namespace verse
{
	class mesh_component;
}

namespace UE::VersePerception
{
	/** The simple shapes Chaos creates as query shapes for a mesh's body. */
	struct FVolumeCollision
	{
		/** Query-enabled sphere elements, unscaled. */
		TArray<FKSphereElem> Spheres;

		/** Query-enabled box elements, unscaled. */
		TArray<FKBoxElem> Boxes;

		/** Query-enabled capsule elements, unscaled. */
		TArray<FKSphylElem> Sphyls;

		/** Query-enabled tapered capsule elements, unscaled. */
		TArray<FKTaperedCapsuleElem> TaperedCapsules;

		/** Query-enabled convex hulls, shared with the physics body. */
		TArray<Chaos::FConvexPtr> Convexes;

		/** True when there are no shapes of any kind. */
		VERSEPERCEPTION_API bool IsEmpty() const;

		/** Element-wise comparison; convexes compare by pointer. */
		friend bool operator==(const FVolumeCollision& Lhs, const FVolumeCollision& Rhs)
		{
			return Lhs.Spheres == Rhs.Spheres
				&& Lhs.Boxes == Rhs.Boxes
				&& Lhs.Sphyls == Rhs.Sphyls
				&& Lhs.TaperedCapsules == Rhs.TaperedCapsules
				&& Lhs.Convexes == Rhs.Convexes;
		}
	};

	/** Gathers the query shapes Chaos builds for Mesh's body, mirroring ChaosInterface::CreateGeometry. */
	VERSEPERCEPTION_API void GatherQueryCollision(verse::mesh_component& Mesh, FVolumeCollision& OutCollision);

	/** Appends Convex's edges in mesh space as segment endpoint pairs, each edge once. @return False when the convex has no structure data. */
	VERSEPERCEPTION_API bool GatherConvexEdges(const Chaos::FConvex& Convex, TArray<TPair<FVector, FVector>>& OutEdges);
}
