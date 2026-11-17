// Copyright Epic Games, Inc. All Rights Reserved.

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

		/** False where no curve reached the position, in which case Direction holds the fallback. */
		bool bValid = false;
	};

	struct FCurveEvaluatorSettings
	{
		/**
		* World space radius in centimetres.
		* A curve's influence is full at no distance and zero at the radius.
		*/
		float FalloffRadius = 10.0f;

		/**
		* Exponent on each curve's drawn width where curves overlap.
		* Zero ignores thickness, one makes a curve's say proportional to how thick it was drawn.
		*/
		float ThicknessInfluence = 0.0f;

		/**
		* Least agreement, as a dot product, between a curve point's authored normal and the surface
		* under the sample before that point is allowed to contribute.
		*
		* What keeps a curve drawn on one side of a thin shape off the other. Distance alone cannot
		* separate them, since the two sides are closer to each other than the falloff radius.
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
		* Whether each sample's curve wraps, so its arc length can be averaged the way it runs.
		* A closed curve's parameter is an angle: 0 and 1 are the same place, and averaging them
		* arithmetically lands halfway round the loop instead of at the seam.
		*/
		TArray<bool> ClosedSamples;

		/** Points bucketed by cell, as start offsets into GridPointIndices. */
		TArray<int32> GridCellStarts;
		TArray<int32> GridPointIndices;
		FVector3f GridMin = FVector3f::ZeroVector;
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
};

/** Pen pressure or arc length of the drawn flow at the sampled position. */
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
