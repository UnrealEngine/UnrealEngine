// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/StrokeField/DataflowStrokeCurves.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Math/IntVector.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include "DataflowStrokeCurveSampler.generated.h"

class UDataflowMesh;

namespace UE::Dataflow::StrokeCurves
{
	/** What the field has to say at one position. */
	struct FCurveFieldSample
	{
		FVector3f Direction = FVector3f::UpVector;

		/** Blended pen pressure of the curves near the position. */
		float Weight = 0.0f;

		/** Blended normalized arc length along the curves near the position. */
		float Param = 0.0f;

		/**
		* Blended world length, in centimetres, of the curve still ahead of the position.
		*
		* Counted from the position to the end of the curve rather than over the whole of it, because a
		* stroke is one strand's path and not a length handed to everything under it. A stroke from the
		* crown to the neck leaves long hair at the crown and short hair at the neck, which is what the
		* drawing meant.
		*/
		float Length = 0.0f;

		/** False where no curve reached the position, in which case Direction holds the fallback. */
		bool bValid = false;
	};

	/**
	* Where one curve comes closest to a sample, and how far away that is.
	*
	* Held as a place along the curve rather than as one of the points it was cached at, so what the
	* curve has to say slides as the sample moves instead of stepping from one cached point to the
	* next. Cached every half a falloff radius, the steps were centimetres wide.
	*/
	struct FCurveProximity
	{
		/** Cached point the values are read from. */
		int32 PointIndex = INDEX_NONE;

		/** The one they are carried towards, or INDEX_NONE where the curve ends here. */
		int32 NextPointIndex = INDEX_NONE;

		/** How far between the two the sample falls. */
		float Alpha = 0.0f;

		/** To the cached point, not to the interpolated place: it is what the weighting is built on. */
		float Distance = 0.0f;
	};

	/** Curves a sample is expected to reach, held inline so the usual gather costs no allocation. */
	inline constexpr int32 ExpectedCurveNeighbours = 16;

	/**
	* What one sample found, one entry per curve.
	* Inline because a gather happens for every sampled position, and there may be millions of those.
	*/
	using FCurveProximities = TArray<FCurveProximity, TInlineAllocator<ExpectedCurveNeighbours>>;

	struct FCurveEvaluatorSettings
	{
		/**
		* World space radius in centimetres over which curves blend.
		*
		* How wide the blend is, never whether there is an answer: where fewer than Neighbour Count
		* curves lie within it the radius opens up until that many are found. A drawing therefore
		* never has holes in it, and the artist is free to leave space between strokes.
		*/
		float FalloffRadius = 10.0f;

		/**
		* How many curves a sample reaches for where the falloff radius alone would find too few.
		*
		* The radius grows until this many are in range, so the furthest of them sits exactly at the
		* edge of the blend and contributes nothing. That is what lets the set of curves change as a
		* sample moves without the direction jumping as one enters or leaves.
		*/
		int32 NeighbourCount = 3;

		/**
		* Exponent on each curve's drawn width where curves overlap.
		* Zero ignores thickness, one makes a curve's say proportional to how thick it was drawn.
		*/
		float ThicknessInfluence = 0.0f;

		/**
		* How much further the field reaches straight out from a curve than it does across the surface.
		*
		* One is a sphere, which is the plain distance query. Above that the reach becomes an ellipsoid
		* stretched along the curve point's own normal, so a strand growing off the surface keeps
		* reading the curve underneath it instead of leaving the field a few centimetres up.
		*
		* Stretching the radius itself would reach further across the surface too and blend neighbouring
		* strokes into each other, which is the opposite of what a drawing is for.
		*
		* Outward only. Hair grows away from the surface, and a reach that ran inward as far would put a
		* curve drawn on the scalp through the skull, or one on a garment through to its other side.
		*/
		float NormalReachScale = 1.0f;

		/**
		* Agreement, as a dot product between a curve point's authored normal and the surface under
		* the sample, below which that curve has effectively nothing to say.
		*
		* What keeps a curve drawn on one side of a thin shape off the other. Distance alone cannot
		* separate them, since the two sides are closer to each other than the blend reaches.
		*
		* A weight rather than a gate, so a curve fades out as it turns away instead of being refused.
		* Refusing left a sample with nothing at all wherever every curve in range faced the wrong
		* way, which is the same hole the widening search exists to prevent.
		*/
		float NormalThreshold = 0.0f;

		/** Whether the blended direction is laid flat against the surface before it is returned. */
		bool bProjectToSurfaceTangent = true;

		/** Returned where no curve reached the sampled position. */
		FVector3f FallbackDirection = FVector3f::UpVector;
	};

	/**
	* Shared state behind the Vector, Weight and Param outputs.
	*
	* Curves arrive already resolved onto the surface, so sampling is a plain distance query against a
	* set of world space polylines: no camera to deproject through, and nothing to occlusion test,
	* because a curve on the far side of the model is simply far away.
	*/
	class FCurveFieldEvaluator
	{
	public:
		FCurveFieldEvaluator(FDataflowStrokeCurves&& InCurves, const UDataflowMesh* InSurface,
			const FCurveEvaluatorSettings& InSettings);

		FCurveFieldSample SampleAt(const FVector3f& Position) const;

		/** Bounds of the drawn surface, or a box around the curves when the field was drawn without one. */
		FBox GetRenderBounds() const;

	private:
		/** Interpolated surface normal under a sample. False where there is no surface to ask. */
		bool FindSurfaceNormal(const FVector3f& Position, FVector3f& OutNormal) const;

		/**
		* Distance from a sample to one cached point, reaching further out from the surface than across
		* it so a strand growing away from the drawing stays with the curve it grew from.
		*/
		float MeasureDistance(const FVector3f& Position, int32 PointIndex) const;

		/**
		* The closest acceptable point each curve has within InSearchRadius, one entry per curve.
		*
		* Per curve rather than per point, so a stroke gets one say in the blend whatever length of it
		* happens to run past the sample. Gathering points instead let a curve lying alongside outweigh
		* one crossing simply by bringing more of itself, which is not something the artist can see.
		*/
		void GatherNearestPerCurve(const FVector3f& Position, float InSearchRadius,
			FCurveProximities& OutProximities) const;

		/**
		* Pin a proximity to the place along the curve the sample is nearest, rather than to the
		* cached point the gather settled on.
		*
		* Both segments meeting at that point are tried, because the sample can lie either side of it
		* and taking only one would step as the nearest cached point changed.
		*
		* Known to be approximate in two places, both left as they are.
		*
		* A closed curve's seam is not among the segments tried, so a sample beside the join reads
		* the curve from one of its ends instead of across it. Carrying a parameter over the wrap
		* means reading it a turn further on, or it runs backwards down the closing segment.
		*
		* And the place is looked for around the nearest cached point, which on a stroke doubling
		* back on itself can belong to the other branch where the two run closer together than half
		* the spacing the curve was cached at. Finding it properly means measuring every segment in
		* reach for every point in reach, which is the cost the gather's table exists to avoid.
		*/
		void RefineAlongCurve(const FVector3f& Position, FCurveProximity& InOutProximity) const;

		/** Cell a world position falls in, clamped to the grid. */
		FIntVector GetCellCoord(const FVector3f& Position) const;

		int32 GetCellIndex(const FIntVector& Coord) const;

		void BuildPointCache();
		void BuildGrid();

		FDataflowStrokeCurves StrokeCurves;

		/**
		* Every curve's points, flattened, so the grid can address them with a single index.
		* Sampling blends across curves anyway, so it never needs to know which curve a point came from.
		*/
		TArray<FVector3f> Points;
		TArray<FVector3f> Normals;
		TArray<float> Weights;

		/** How much say each point has where curves overlap, folded down from its curve's drawn width and the influence setting. */
		TArray<float> ThicknessWeights;

		/** Unit world tangent at each point. Zero where the neighbouring points coincide. */
		TArray<FVector3f> Tangents;

		/** Normalized arc length at each point, along the curve it belongs to. */
		TArray<float> Params;

		/**
		* World length of the curve remaining ahead of each point, so it falls to zero at an open
		* curve's end and holds the whole length around a closed one.
		*
		* Held per point rather than per curve because the blend never learns which curve a point came
		* from: a sample weighs points, so the length has to arrive the same way the tangent does.
		*/
		TArray<float> Lengths;

		/**
		* Whether each sample's curve wraps, so its arc length can be averaged the way it runs.
		* A closed curve's parameter is an angle: 0 and 1 are the same place, and averaging them
		* arithmetically lands halfway round the loop instead of at the seam.
		*/
		TArray<bool> ClosedSamples;

		/** Which curve each point came from, so the blend can give a stroke one say rather than one per point. */
		TArray<int32> CurveIndices;

		/** How many curves the cache holds, which bounds how many neighbours a sample can ever find. */
		int32 NumCurves = 0;

		/**
		* Furthest a sample can be from a curve point and still reach it, along any axis.
		*
		* The falloff radius once the normal stretch is taken into account. The grid is built and
		* queried against this rather than the radius, because a cell sized to the radius would leave
		* a stretched reach spanning cells the query never visits, and those curves would go missing
		* rather than merely weigh less.
		*/
		float MaxReach = 10.0f;

		/** Furthest the widening search can usefully reach from a position: the far corner of the grid. */
		float GetMaxUsefulRadius(const FVector3f& Position) const;

		/** Points bucketed by cell, as start offsets into GridPointIndices. */
		TArray<int32> GridCellStarts;
		TArray<int32> GridPointIndices;
		FVector3f GridMin = FVector3f::ZeroVector;
		FVector3f GridMax = FVector3f::ZeroVector;
		FVector3f InverseCellSize = FVector3f::OneVector;
		FIntVector GridResolution = FIntVector(1, 1, 1);

		/**
		* Copied rather than referenced: UDataflowMesh owns its mesh by TUniquePtr,
		* and a sampler lives in the Dataflow context long after the node that produced it was evaluated.
		*/
		TSharedPtr<const UE::Geometry::FDynamicMesh3> Surface;
		TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> SurfaceTree;

		FCurveEvaluatorSettings Settings;
	};
}

/** Direction of the drawn flow at the sampled position. */
USTRUCT()
struct FDataflowStrokeCurveVectorSampler : public FDataflowVectorSamplerBase
{
	GENERATED_BODY()

	FDataflowStrokeCurveVectorSampler() = default;
	explicit FDataflowStrokeCurveVectorSampler(const TSharedRef<const UE::Dataflow::StrokeCurves::FCurveFieldEvaluator>& InEvaluator);

	virtual ~FDataflowStrokeCurveVectorSampler() override = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const override;
	virtual FBox GetRenderBounds() const override;

private:
	TSharedPtr<const UE::Dataflow::StrokeCurves::FCurveFieldEvaluator> Evaluator;
};

UENUM()
enum class EDataflowStrokeCurveFloatOutput : uint8
{
	/** Blended pen pressure of the curves near the sampled position. */
	Weight,

	/** Normalized arc length along the nearest curve, so iso-lines follow the drawing. */
	Param,

	/** World length left ahead along the nearest curve, so a stroke runs out where it was lifted. */
	Length,
};

/** Pen pressure, arc length or curve length of the drawn flow at the sampled position. */
USTRUCT()
struct FDataflowStrokeCurveFloatSampler : public FDataflowFloatSamplerBase
{
	GENERATED_BODY()

	FDataflowStrokeCurveFloatSampler() = default;
	FDataflowStrokeCurveFloatSampler(const TSharedRef<const UE::Dataflow::StrokeCurves::FCurveFieldEvaluator>& InEvaluator,
		EDataflowStrokeCurveFloatOutput InOutputType);

	virtual ~FDataflowStrokeCurveFloatSampler() override = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const override;
	virtual FBox GetRenderBounds() const override;

private:
	TSharedPtr<const UE::Dataflow::StrokeCurves::FCurveFieldEvaluator> Evaluator;
	EDataflowStrokeCurveFloatOutput OutputType = EDataflowStrokeCurveFloatOutput::Weight;
};
