// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/NumericLimits.h"
#include "Math/Vector2D.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UWorld;
class UStaticMesh;

namespace GridSampleGrassExclusion
{
	/** Top-down outline of a mesh with an exclusion component. Gathered once per world and shared by its grass fields. */
	struct FFootprint
	{
		TArray<FVector2f> PolygonCm;
		FBox2f BoundsCm = FBox2f(ForceInit);
		/** Move the grass edge outward, or inward for negative values. */
		float EdgeOffsetCm = 0.0f;
		/** Lowest world Z of the mesh points the outline was built from. */
		float MinZCm = 0.0f;
		/** Maximum gap above ground that still clears grass. Max float disables the ground check. */
		float MaxGroundGapCm = TNumericLimits<float>::Max();
	};

	/** Footprints of every actor with exclusion components in one world, kept between updates and rebuilt per actor. */
	using FFootprintsByActor = TMap<TWeakObjectPtr<const AActor>, TArray<FFootprint>>;

	/** Coverage edge width in cells. CPU and shader checks must use the same width. */
	inline constexpr float CoverageRangeCells = 2.0f;
	/** Maximum vertices uploaded per coverage window. Each spline is sampled to fit it alone, and shapes past the shared budget are skipped with a once-per-field warning. */
	inline constexpr int32 MaxCoverageVertices = 8192;

	/** GPU layout of one exclusion shape, matches FGridSampleGrassExclusionShape in GridSampleGrassGridmap.usf. */
	struct FPackedShape
	{
		FVector2f BoundsMinCm = FVector2f::ZeroVector;
		FVector2f BoundsMaxCm = FVector2f::ZeroVector;
		uint32 VertexOffset = 0;
		uint32 VertexCount = 0;
		uint32 EdgeBlockOffset = 0;
		float EdgeOffsetCm = 0.0f;

		bool operator==(const FPackedShape&) const = default;
	};

	/** Exclusion shapes of one field as sent to its proxy. */
	struct FPackedShapes
	{
		TArray<FPackedShape> Shapes;
		TArray<FVector2f> VerticesCm;

		void Add(TConstArrayView<FVector2f> PolygonCm, const FBox2f& BoundsCm, float EdgeOffsetCm = 0.0f)
		{
			FPackedShape& Shape = Shapes.AddDefaulted_GetRef();
			Shape.BoundsMinCm = BoundsCm.Min;
			Shape.BoundsMaxCm = BoundsCm.Max;
			Shape.EdgeOffsetCm = EdgeOffsetCm;
			Shape.VertexOffset = (uint32)VerticesCm.Num();
			Shape.VertexCount = (uint32)PolygonCm.Num();
			VerticesCm.Append(PolygonCm.GetData(), PolygonCm.Num());
		}
	};

	/** Queue a rebuild of every footprint in one world at end of frame. Use after mesh or collision asset edits, undo and Blueprint recompiles. */
	GRIDSAMPLEGRASS_API void RequestRebuild(const UWorld* World);

	/** Queue an update of one actor's footprints from any thread. Updates are rate limited per world, but the final state is always applied. */
	GRIDSAMPLEGRASS_API void RequestActorRebuild(const AActor* Actor);

	/** Queue a field refresh from any thread for field moves. Updates are rate limited, but the final position is always applied. */
	GRIDSAMPLEGRASS_API void RequestMovementRebuild(const UWorld* World);

	/** Count the actors that own exclusion components, which keeps instance changes watched only while any exist. */
	void AddExclusionOwner(const AActor* Owner);
	void RemoveExclusionOwner(const AActor* Owner);

	/** Rebuild the footprints of the given actors, or of every registered exclusion when bAll is set or nothing is cached yet. */
	const FFootprintsByActor& UpdateFootprints(const UWorld* World, bool bAll, TConstArrayView<TWeakObjectPtr<const AActor>> Actors, TSet<TWeakObjectPtr<UStaticMesh>>* InOutStaticMeshes = nullptr);

	/** Drop the footprints kept for a world, or for every world when World is null. The next update rebuilds them all. */
	void ForgetWorld(const UWorld* World);
}
