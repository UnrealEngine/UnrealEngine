// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/StrokeField/DataflowStrokeViews.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Math/IntRect.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include "DataflowStrokeFieldSampler.generated.h"

class UDataflowMesh;

namespace UE::Dataflow::StrokeField
{
	/** What the field has to say at one position. */
	struct FFieldSample
	{
		FVector3f Direction = FVector3f::UpVector;

		/** Blended pen pressure of the strokes near the position. */
		float Weight = 0.0f;

		/** Blended normalized arc length along the nearest stroke of each contributing view. */
		float Param = 0.0f;

		/** False when no view saw the position, in which case Direction holds the configured fallback. */
		bool bValid = false;
	};

	struct FEvaluatorSettings
	{
		/**
		* World space radius, in centimetres
		* Influence of a stroke at distance = radius is zero and full at distance = 0
		*/
		float FalloffRadius = 10.0f;

		/** Exponent on the surface facing term. Higher values make each view win over a narrower band. */
		float FacingPower = 2.0f;

		/**
		* Exponent on each stroke's thickness where strokes overlap.
		* Zero ignores thickness, one makes a stroke's say proportional to how thick it was drawn, higher exaggerates it.
		*/
		float ThicknessInfluence = 0.0f;

		/** Whether a view is refused where the surface hides the sample from it. */
		bool bTestOcclusion = true;

		/**
		* Distance from the surface, in centimetres, over which the facing test stops being applied.
		* Facing reads the nearest triangle's normal, which only stands in for visibility while the sample is on the surface.
		* Zero applies facing at any distance.
		*/
		float FacingFalloffDistance = 5.0f;

		/** Returned where no view saw the sampled position. */
		FVector3f FallbackDirection = FVector3f::UpVector;
	};

	/**
	* A stroke point taken back out into the world: the line of positions that could have been under it when it was drawn.
	*/
	struct FViewRay
	{
		FVector3f Origin = FVector3f::ZeroVector;
		FVector3f Direction = FVector3f::ForwardVector;

		/** Reciprocal of the ray against the view plane normal, which is constant for a view. */
		float InverseDirectionDotNormal = 0.0f;

		/** Where this ray crosses the plane through Position parallel to the view plane. */
		bool IntersectSamplePlane(const FVector3f& Position, const FVector3f& PlaneNormal, FVector3f& OutPosition) const
		{
			if (InverseDirectionDotNormal == 0.0f)
			{
				return false;
			}

			const float Distance = FVector3f::DotProduct(Position - Origin, PlaneNormal) * InverseDirectionDotNormal;
			OutPosition = Origin + Direction * Distance;

			return true;
		}
	};

	/**
	* Shared state behind the Vector, Weight and Param outputs.
	*/
	class FFieldEvaluator
	{
	public:
		FFieldEvaluator(FDataflowStrokeViews&& InViews, const UDataflowMesh* InSurface, const FEvaluatorSettings& InSettings);

		FFieldSample SampleAt(const FVector3f& Position) const;

		/** Bounds of the drawn surface, or a box around the cameras when the field was drawn without one. */
		FBox GetRenderBounds() const;

	private:
		/** Derived per view data: everything recomputed from the stored strokes so edits cannot desync it. */
		struct FViewCache
		{
			FMatrix InverseViewProjection = FMatrix::Identity;

			/** Unit normal of the view plane, which every sample plane is parallel to. */
			FVector3f PlaneNormal = FVector3f::ForwardVector;

			/** One per stroke point, in the same order as Points. */
			TArray<FViewRay> PointRays;

			/** Rays through view space (0,0), (1,0) and (0,1), to measure the view's extent on a plane. */
			FViewRay ExtentRays[3];

			/**
			* Every stroke's points, flattened, so the acceleration grid can address them with a single index.
			* Sampling blends across strokes anyway, so it never needs to know which stroke a point came from.
			*/
			TArray<FVector2f> Points;
			TArray<float> Weights;

			/** How much say each point has where strokes overlap, folded down from its stroke's thickness and the influence setting so sampling is one multiply rather than a pow. */
			TArray<float> ThicknessWeights;

			/** Unit view space tangent at each point. Zero where the neighbouring points coincide. */
			TArray<FVector2f> Tangents;

			/** Normalized arc length at each point, along the stroke it belongs to. */
			TArray<float> Params;

			/** Points bucketed by view space cell, as start offsets into GridPointIndices. */
			TArray<int32> GridCellStarts;
			TArray<int32> GridPointIndices;
			int32 GridResolution = 1;

			int32 CellIndex(const FVector2f& ViewPoint) const;
		};

		/**
		* Normal of the nearest triangle on the surface, and how far away that surface is.
		* Returns false when there is no usable surface.
		*/
		bool FindSurfaceNormal(const FVector3f& Position, FVector3f& OutNormal, float& OutDistance) const;

		/** How much the facing test is worth at a given distance from the surface, from 1 down to 0. */
		float GetFacingRelevance(float DistanceToSurface) const;

		/** Whether the surface comes between the sample and the camera the view was drawn from. */
		bool IsHiddenFromView(int32 ViewIndex, const FVector3f& Position, const FVector2f& ViewPoint) const;

		/** One view's contribution, already lifted to world space. Returns false when the view does not see Position. */
		bool SampleView(int32 ViewIndex, const FVector3f& Position, const FVector3f* SurfaceNormal,
			FVector3f& OutDirection, float& OutWeight, float& OutParam) const;

		FDataflowStrokeViews StrokeViews;
		TArray<FViewCache> ViewCaches;

		/**
		* Copied rather than referenced: UDataflowMesh owns its mesh by TUniquePtr, 
		* and a sampler lives in the Dataflow context long after the node that produced it has been evaluated.
		*/
		TSharedPtr<const UE::Geometry::FDynamicMesh3> Surface;
		TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> SurfaceTree;

		FEvaluatorSettings Settings;
	};
}

/** Direction of the drawn flow at the sampled position. */
USTRUCT()
struct FDataflowStrokeFieldVectorSampler : public FDataflowVectorSamplerBase
{
	GENERATED_BODY()

	FDataflowStrokeFieldVectorSampler() = default;
	explicit FDataflowStrokeFieldVectorSampler(const TSharedRef<const UE::Dataflow::StrokeField::FFieldEvaluator>& InEvaluator);

	virtual ~FDataflowStrokeFieldVectorSampler() override = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const override;
	virtual FBox GetRenderBounds() const override;

private:
	TSharedPtr<const UE::Dataflow::StrokeField::FFieldEvaluator> Evaluator;
};

UENUM()
enum class EDataflowStrokeFieldFloatOutput : uint8
{
	/** Blended pen pressure of the strokes near the sampled position. */
	Weight,

	/** Normalized arc length along the nearest stroke, so iso-lines follow the drawing. */
	Param,
};

/** Pen pressure or arc length of the drawn flow at the sampled position. */
USTRUCT()
struct FDataflowStrokeFieldFloatSampler : public FDataflowFloatSamplerBase
{
	GENERATED_BODY()

	FDataflowStrokeFieldFloatSampler() = default;
	FDataflowStrokeFieldFloatSampler(const TSharedRef<const UE::Dataflow::StrokeField::FFieldEvaluator>& InEvaluator,
		EDataflowStrokeFieldFloatOutput InOutputType);

	virtual ~FDataflowStrokeFieldFloatSampler() override = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const override;
	virtual FBox GetRenderBounds() const override;

private:
	TSharedPtr<const UE::Dataflow::StrokeField::FFieldEvaluator> Evaluator;
	EDataflowStrokeFieldFloatOutput OutputType = EDataflowStrokeFieldFloatOutput::Weight;
};
