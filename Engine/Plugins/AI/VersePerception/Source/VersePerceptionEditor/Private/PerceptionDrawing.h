// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "PerceptionVolumeGeometry.h"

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

		/** Whether the detector has an active detection, which draws the acquire shell in the alert color. */
		bool bAlert = false;

		/** Exact comparison of every field. */
		friend bool operator==(const FSightConeDrawData& Lhs, const FSightConeDrawData& Rhs)
		{
			return Lhs.ConeToWorld.Equals(Rhs.ConeToWorld, 0.0)
				&& Lhs.HalfAngle == Rhs.HalfAngle
				&& Lhs.LoseHalfAngle == Rhs.LoseHalfAngle
				&& Lhs.Range == Rhs.Range
				&& Lhs.LoseRange == Rhs.LoseRange
				&& Lhs.NearClipRadius == Rhs.NearClipRadius
				&& Lhs.bAlert == Rhs.bAlert;
		}
	};

	using UE::VersePerception::FVolumeCollision;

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

	/** A world-space line segment. */
	struct FLineDrawData
	{
		/** First endpoint. */
		FVector Start = FVector::ZeroVector;

		/** Second endpoint. */
		FVector End = FVector::ZeroVector;

		/** Line color. */
		FColor Color = FColor::White;

		/** Line thickness; zero draws a hairline. */
		float Thickness = 0.f;

		/** Whether the line is drawn dashed. */
		bool bDashed = false;

		/** Exact comparison of every field. */
		friend bool operator==(const FLineDrawData& Lhs, const FLineDrawData& Rhs)
		{
			return Lhs.Start == Rhs.Start
				&& Lhs.End == Rhs.End
				&& Lhs.Color == Rhs.Color
				&& Lhs.Thickness == Rhs.Thickness
				&& Lhs.bDashed == Rhs.bDashed;
		}
	};

	/** A world-space point drawn at a fixed screen size. */
	struct FMarkerDrawData
	{
		/** World location. */
		FVector Location = FVector::ZeroVector;

		/** Marker color. */
		FColor Color = FColor::White;

		/** Size in pixels. */
		float Size = 0.f;

		/** Radius in centimeters of a horizontal ring drawn around the marker; zero draws none. */
		float RingRadius = 0.f;

		/** Exact comparison of every field. */
		friend bool operator==(const FMarkerDrawData& Lhs, const FMarkerDrawData& Rhs)
		{
			return Lhs.Location == Rhs.Location
				&& Lhs.Color == Rhs.Color
				&& Lhs.Size == Rhs.Size
				&& Lhs.RingRadius == Rhs.RingRadius;
		}
	};

	/** Color DrawVolume draws a volume's collision with. */
	FColor GetVolumeColor();

	/** Color DrawVolume draws an AABB that clips the collision with. */
	FColor GetVolumeAabbClipColor();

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

	/** Draws the acquire and hysteresis shells, each starting at the near-clip radius; an alert cone draws its acquire shell in the alert color. */
	void DrawSightCone(FPrimitiveDrawInterface& PDI, const FSightConeDrawData& Cone);

	/** Draws the collision when queryable, otherwise the world AABB, plus the AABB wherever it clips the collision. */
	void DrawVolume(FPrimitiveDrawInterface& PDI, const FVolumeDrawData& Volume);

	/** Draws the line, dashed when it asks to be. */
	void DrawLine(FPrimitiveDrawInterface& PDI, const FLineDrawData& Line);

	/** Draws the marker as a screen-sized point, ringed when it has a ring radius. */
	void DrawMarker(FPrimitiveDrawInterface& PDI, const FMarkerDrawData& Marker);
}
