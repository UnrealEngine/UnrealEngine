// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Convex.h"
#include "CoreMinimal.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/SphereElem.h"
#include "PhysicsEngine/SphylElem.h"
#include "PhysicsEngine/TaperedCapsuleElem.h"

class FPrimitiveDrawInterface;
struct FEngineShowFlags;

namespace verse
{
	class component;
	class sight_detector_component;
}

namespace UE::VersePerception::Editor
{
	/** Whether the Perception show flag is on in ShowFlags. Safe on the render thread. */
	bool IsPerceptionShowFlagEnabled(const FEngineShowFlags& ShowFlags);

	/** A sight detector's cone as the sight sense applies it, in radians and centimeters. */
	struct FSightConeDrawData
	{
		/** Detector placement without scale; the cone opens along +X. */
		FTransform ConeToWorld = FTransform::Identity;

		/** Acquire half-angle. */
		double HalfAngle = 0.0;

		/** Half-angle within which an emitter already in sight stays in sight. */
		double LoseHalfAngle = 0.0;

		/** Acquire range. */
		double Range = 0.0;

		/** Range within which an emitter already in sight stays in sight. */
		double LoseRange = 0.0;

		/** Radius around the detector within which nothing is perceived. */
		double NearClipRadius = 0.0;

		/** Exact comparison of every field. */
		friend bool operator==(const FSightConeDrawData& Lhs, const FSightConeDrawData& Rhs)
		{
			return Lhs.ConeToWorld.Equals(Rhs.ConeToWorld, 0.0)
				&& Lhs.HalfAngle == Rhs.HalfAngle
				&& Lhs.LoseHalfAngle == Rhs.LoseHalfAngle
				&& Lhs.Range == Rhs.Range
				&& Lhs.LoseRange == Rhs.LoseRange
				&& Lhs.NearClipRadius == Rhs.NearClipRadius;
		}
	};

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
		bool IsEmpty() const;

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

	/** Snapshot of a spatial volume whose mesh does not render. */
	struct FVolumeDrawData
	{
		/** The volume mesh's world transform, including scale. */
		FTransform MeshToWorld = FTransform::Identity;

		/** The mesh's query shapes; empty when the mesh is not queryable or not enabled. */
		FVolumeCollision Collision;

		/** The world-axis-aligned box the spatial sense culls with. */
		FBox WorldAabb = FBox(ForceInit);

		/** Whether containment also tests the collision, beyond the AABB. */
		bool bQueryable = false;

		/** Exact comparison of every field. */
		friend bool operator==(const FVolumeDrawData& Lhs, const FVolumeDrawData& Rhs)
		{
			return Lhs.MeshToWorld.Equals(Rhs.MeshToWorld, 0.0)
				&& Lhs.Collision == Rhs.Collision
				&& Lhs.WorldAabb == Rhs.WorldAabb
				&& Lhs.bQueryable == Rhs.bQueryable;
		}
	};

	/** Fails when the detector is not in an entity or is hidden in the editor. */
	bool TryMakeSightConeDrawData(const verse::sight_detector_component& Detector, FSightConeDrawData& OutCone);

	/** Whether Component implements spatial_sense_emitter or spatial_sense_detector. */
	bool IsSpatialParticipant(const verse::component& Component);

	/** Fails unless the participant is the first shown spatial participant on its entity and its volume mesh does not render. */
	bool TryMakeVolumeDrawData(const verse::component& Participant, FVolumeDrawData& OutVolume);

	/** World bounds enclosing both of the cone's drawn shells. */
	FBox CalcSightConeBounds(const FSightConeDrawData& Cone);

	/** World bounds enclosing the volume's AABB and drawn collision. */
	FBox CalcVolumeBounds(const FVolumeDrawData& Volume);

	/** Draws the acquire and hysteresis shells, each starting at the near-clip radius. */
	void DrawSightCone(FPrimitiveDrawInterface& PDI, const FSightConeDrawData& Cone);

	/** Draws the collision when queryable, otherwise the world AABB, plus the AABB wherever it clips the collision. */
	void DrawVolume(FPrimitiveDrawInterface& PDI, const FVolumeDrawData& Volume);
}
