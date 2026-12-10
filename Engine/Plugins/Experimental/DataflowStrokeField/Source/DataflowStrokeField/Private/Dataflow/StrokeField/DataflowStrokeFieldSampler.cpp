// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/StrokeField/DataflowStrokeFieldSampler.h"

#include "Async/ParallelFor.h"
#include "Dataflow/DataflowMesh.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogDataflowStrokeField, Log, All);

namespace UE::Dataflow::StrokeField
{
	namespace Private
	{
		/** Cap on the acceleration grid so a dense drawing cannot blow up the cell count. */
		constexpr int32 MaxGridResolution = 128;

		/** Stroke points per grid cell the resolution aims for. */
		constexpr int32 TargetPointsPerCell = 4;

		/** Below this many samples the work is too small to be worth handing to the task graph. */
		constexpr int32 MinSamplesPerThread = 256;

		/**
		* Samples are independent, and once built the evaluator is read only:
		* the caches are const and the AABB tree queries it uses are const traversals, so they are safe to run concurrently.
		*/
		EParallelForFlags GetParallelForFlags(int32 NumSamples)
		{
			return NumSamples < MinSamplesPerThread ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None;
		}

		/** Floor on the falloff radius in centimetres, since the weighting divides by it. */
		constexpr float MinFalloffRadius = UE_KINDA_SMALL_NUMBER;

		/**
		* Floor on the distance to a stroke, in centimetres, since the weighting divides by that too.
		*
		* A micron, so a sample landing on a stroke outweighs one a centimetre off by ten thousand to
		* one and the drawn direction comes through whole, without the division running away.
		*/
		constexpr float MinDistance = 1.0e-4f;

		/**
		* How far along the blended tangent to step when lifting it into world space.
		* Small enough to stay local to the sample, large enough not to lose precision in the subtraction.
		*/
		constexpr float TangentStep = 0.01f;

		/**
		* Slack on the occlusion test, in centimetres and as a fraction of the distance to the camera.
		* Samples are expected to sit on the surface, so the test has to tolerate one landing slightly inside the geometry it belongs to without calling it hidden behind itself.
		*/
		constexpr float OcclusionTolerance = 0.5f;
		constexpr float RelativeOcclusionTolerance = 1.0e-3f;

		/** A stored point's world ray, with the plane crossing term the sampler needs alongside it. */
		void MakeWorldRay(const FMatrix& InverseViewProjection, const FVector2f& ViewPoint,
			const FVector3f& PlaneNormal, FViewRay& OutRay)
		{
			FVector Origin = FVector::ZeroVector;
			FVector Direction = FVector::ForwardVector;
			DeprojectFromViewSpace(InverseViewProjection, ViewPoint, Origin, Direction);

			OutRay.Origin = FVector3f(Origin);
			OutRay.Direction = FVector3f(Direction).GetSafeNormal();

			const float DirectionDotNormal = FVector3f::DotProduct(OutRay.Direction, PlaneNormal);
			OutRay.InverseDirectionDotNormal = FMath::Abs(DirectionDotNormal) > UE_SMALL_NUMBER ? 1.0f / DirectionDotNormal : 0.0f;
		}
	}

	FFieldEvaluator::FFieldEvaluator(FDataflowStrokeViews&& InViews, const UDataflowMesh* InSurface, const FEvaluatorSettings& InSettings)
		: StrokeViews(MoveTemp(InViews))
		, Settings(InSettings)
	{
		Settings.FalloffRadius = FMath::Max(Settings.FalloffRadius, Private::MinFalloffRadius);
		Settings.FallbackDirection = Settings.FallbackDirection.GetSafeNormal();
		if (Settings.FallbackDirection.IsNearlyZero())
		{
			Settings.FallbackDirection = FVector3f::UpVector;
		}

		if (InSurface)
		{
			if (const UE::Geometry::FDynamicMesh3* SurfaceMesh = InSurface->GetDynamicMesh())
			{
				Surface = MakeShared<UE::Geometry::FDynamicMesh3>(*SurfaceMesh);
				SurfaceTree = MakeUnique<UE::Geometry::FDynamicMeshAABBTree3>(Surface.Get());
			}
		}

		ViewCaches.SetNum(StrokeViews.Views.Num());
		for (int32 ViewIndex = 0; ViewIndex < StrokeViews.Views.Num(); ++ViewIndex)
		{
			FDataflowStrokeView& View = StrokeViews.Views[ViewIndex];
			View.Sanitize();

			FViewCache& Cache = ViewCaches[ViewIndex];
			Cache.InverseViewProjection = View.ViewProjection.Inverse();
			Cache.PlaneNormal = FVector3f(View.ViewDirection).GetSafeNormal();
			if (Cache.PlaneNormal.IsNearlyZero())
			{
				Cache.PlaneNormal = FVector3f::ForwardVector;
			}

			// The view's own corners, so the extent it covers can be measured on any sample plane.
			Private::MakeWorldRay(Cache.InverseViewProjection, FVector2f(0.0f, 0.0f), Cache.PlaneNormal, Cache.ExtentRays[0]);
			Private::MakeWorldRay(Cache.InverseViewProjection, FVector2f(1.0f, 0.0f), Cache.PlaneNormal, Cache.ExtentRays[1]);
			Private::MakeWorldRay(Cache.InverseViewProjection, FVector2f(0.0f, 1.0f), Cache.PlaneNormal, Cache.ExtentRays[2]);

			int32 NumPoints = 0;
			for (const FDataflowStroke& Stroke : View.Strokes)
			{
				NumPoints += Stroke.Points.Num();
			}

			Cache.Points.Reserve(NumPoints);
			Cache.Weights.Reserve(NumPoints);
			Cache.ThicknessWeights.Reserve(NumPoints);
			Cache.Tangents.Reserve(NumPoints);
			Cache.Params.Reserve(NumPoints);
			Cache.PointRays.Reserve(NumPoints);

			for (const FDataflowStroke& Stroke : View.Strokes)
			{
				const int32 Count = Stroke.Points.Num();

				// Taken against the default brush so the base sits near one whatever the influence, rather than raising a few thousandths to a power.
				// Only the ratio between strokes matters anyway, since the blend normalizes by the total.
				const float RelativeThickness = FMath::Max(Stroke.BrushSize, UE_SMALL_NUMBER) / FDataflowStroke::DefaultBrushSize;
				const bool bUseThickness = Settings.ThicknessInfluence > 0.0f;

				for (int32 Index = 0; Index < Count; ++Index)
				{
					// The point weight is a multiple of the brush size rather than a quantity of its own, so the two together are the stroke's width here.
					// Taking the brush size alone would let a stroke tapered to a hairline still push at its full width.
					const float LocalThickness = FMath::Max(RelativeThickness * Stroke.Points[Index].Weight, UE_SMALL_NUMBER);
					Cache.ThicknessWeights.Add(bUseThickness ? FMath::Pow(LocalThickness, Settings.ThicknessInfluence) : 1.0f);
					const int32 Previous = (Index > 0) ? Index - 1 : (Stroke.bClosed ? Count - 1 : Index);
					const int32 Next = (Index + 1 < Count) ? Index + 1 : (Stroke.bClosed ? 0 : Index);

					Cache.Points.Add(Stroke.Points[Index].Position);
					Cache.Weights.Add(Stroke.Points[Index].Weight);
					Cache.Tangents.Add((Stroke.Points[Next].Position - Stroke.Points[Previous].Position).GetSafeNormal());

					// The ray only depends on the view, so it is built here rather than per sample.
					Private::MakeWorldRay(Cache.InverseViewProjection, Stroke.Points[Index].Position,
						Cache.PlaneNormal, Cache.PointRays.AddDefaulted_GetRef());
				}

				const int32 ParamBase = Cache.Params.Num();

				float ArcLength = 0.0f;
				Cache.Params.Add(0.0f);
				for (int32 Index = 1; Index < Count; ++Index)
				{
					ArcLength += (Stroke.Points[Index].Position - Stroke.Points[Index - 1].Position).Size();
					Cache.Params.Add(ArcLength);
				}

				float TotalLength = ArcLength;
				if (Stroke.bClosed)
				{
					TotalLength += (Stroke.Points[0].Position - Stroke.Points[Count - 1].Position).Size();
				}

				if (TotalLength > UE_SMALL_NUMBER)
				{
					for (int32 Index = ParamBase; Index < Cache.Params.Num(); ++Index)
					{
						Cache.Params[Index] /= TotalLength;
					}
				}
			}

			// Sized by how many points there are rather than by the falloff: the search radius is a world distance now,
			// so how much of the view it covers is only known per sample.
			Cache.GridResolution = FMath::Clamp(
				FMath::CeilToInt(FMath::Sqrt(float(NumPoints) / float(Private::TargetPointsPerCell))),
				1, Private::MaxGridResolution);

			const int32 NumCells = Cache.GridResolution * Cache.GridResolution;

			TArray<int32> PointCells;
			PointCells.SetNumUninitialized(NumPoints);
			Cache.GridCellStarts.SetNumZeroed(NumCells + 1);

			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				PointCells[Index] = Cache.CellIndex(Cache.Points[Index]);
				++Cache.GridCellStarts[PointCells[Index] + 1];
			}

			for (int32 Cell = 0; Cell < NumCells; ++Cell)
			{
				Cache.GridCellStarts[Cell + 1] += Cache.GridCellStarts[Cell];
			}

			TArray<int32> CellCursors = Cache.GridCellStarts;
			Cache.GridPointIndices.SetNumUninitialized(NumPoints);
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				Cache.GridPointIndices[CellCursors[PointCells[Index]]++] = Index;
			}

			FVector2f PointsMin = FVector2f(TNumericLimits<float>::Max());
			FVector2f PointsMax = FVector2f(-TNumericLimits<float>::Max());
			for (const FVector2f& Point : Cache.Points)
			{
				PointsMin = FVector2f::Min(PointsMin, Point);
				PointsMax = FVector2f::Max(PointsMax, Point);
			}

			UE_LOGF(LogDataflowStrokeField, Log,
				"StrokeField view %d: %d stroke(s), %d point(s), grid %dx%d, origin %ls, direction %ls",
				ViewIndex, View.Strokes.Num(), NumPoints, Cache.GridResolution, Cache.GridResolution,
				*View.ViewOrigin.ToString(), *View.ViewDirection.ToString());

			// Points are stored normalized, so anything outside 0..1 means the drawing was made before that became the convention and has to be redrawn.
			UE_CLOGF(NumPoints > 0, LogDataflowStrokeField, Log,
				"StrokeField view %d: stored points span (%f, %f) to (%f, %f), expected within (0, 0) to (1, 1)",
				ViewIndex, PointsMin.X, PointsMin.Y, PointsMax.X, PointsMax.Y);
		}

		UE_LOGF(LogDataflowStrokeField, Log, "StrokeField evaluator: %d view(s), surface %ls, falloff %f cm, facing power %f",
			StrokeViews.Views.Num(), Surface ? TEXT("bound") : TEXT("none"), Settings.FalloffRadius, Settings.FacingPower);
	}

	int32 FFieldEvaluator::FViewCache::CellIndex(const FVector2f& ViewPoint) const
	{
		const int32 CellX = FMath::Clamp(FMath::FloorToInt(ViewPoint.X * GridResolution), 0, GridResolution - 1);
		const int32 CellY = FMath::Clamp(FMath::FloorToInt(ViewPoint.Y * GridResolution), 0, GridResolution - 1);

		return CellY * GridResolution + CellX;
	}

	bool FFieldEvaluator::SampleView(int32 ViewIndex, const FVector3f& Position, const FVector3f* SurfaceNormal,
		FVector3f& OutDirection, float& OutWeight, float& OutParam) const
	{
		const FDataflowStrokeView& View = StrokeViews.Views[ViewIndex];
		const FViewCache& Cache = ViewCaches[ViewIndex];

		if (Cache.Points.IsEmpty())
		{
			return false;
		}

		FVector2f ViewPoint = FVector2f::ZeroVector;
		if (!ProjectToViewSpace(View.ViewProjection, FVector(Position), ViewPoint))
		{
			return false;
		}


		// How much world space the view covers on the plane through this sample. 
		// Measured by crossing the view's own corner rays with that plane, which needs no field of view and holds for an orthographic projection as readily as a perspective one.
		FVector3f ExtentOrigin = FVector3f::ZeroVector;
		FVector3f ExtentAlongX = FVector3f::ZeroVector;
		FVector3f ExtentAlongY = FVector3f::ZeroVector;

		if (!Cache.ExtentRays[0].IntersectSamplePlane(Position, Cache.PlaneNormal, ExtentOrigin)
			|| !Cache.ExtentRays[1].IntersectSamplePlane(Position, Cache.PlaneNormal, ExtentAlongX)
			|| !Cache.ExtentRays[2].IntersectSamplePlane(Position, Cache.PlaneNormal, ExtentAlongY))
		{
			return false;
		}

		const float WorldPerViewX = (ExtentAlongX - ExtentOrigin).Size();
		const float WorldPerViewY = (ExtentAlongY - ExtentOrigin).Size();
		if (WorldPerViewX <= UE_SMALL_NUMBER || WorldPerViewY <= UE_SMALL_NUMBER)
		{
			return false;
		}

		// The falloff sphere covers a different fraction of the view on each axis, so the grid query is an axis aligned box rather than a square.
		const float SearchRadiusX = Settings.FalloffRadius / WorldPerViewX;
		const float SearchRadiusY = Settings.FalloffRadius / WorldPerViewY;
		const float SquaredFalloff = Settings.FalloffRadius * Settings.FalloffRadius;

		// The constructor floors the radius, so this cannot divide by zero.
		const float InverseFalloffRadius = 1.0f / Settings.FalloffRadius;

		const int32 MinCellX = FMath::Clamp(FMath::FloorToInt((ViewPoint.X - SearchRadiusX) * Cache.GridResolution), 0, Cache.GridResolution - 1);
		const int32 MaxCellX = FMath::Clamp(FMath::FloorToInt((ViewPoint.X + SearchRadiusX) * Cache.GridResolution), 0, Cache.GridResolution - 1);
		const int32 MinCellY = FMath::Clamp(FMath::FloorToInt((ViewPoint.Y - SearchRadiusY) * Cache.GridResolution), 0, Cache.GridResolution - 1);
		const int32 MaxCellY = FMath::Clamp(FMath::FloorToInt((ViewPoint.Y + SearchRadiusY) * Cache.GridResolution), 0, Cache.GridResolution - 1);

		FVector2f TangentSum = FVector2f::ZeroVector;
		float WeightSum = 0.0f;
		float ParamSum = 0.0f;
		float InfluenceSum = 0.0f;

		for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
		{
			for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
			{
				const int32 Cell = CellY * Cache.GridResolution + CellX;
				for (int32 Slot = Cache.GridCellStarts[Cell]; Slot < Cache.GridCellStarts[Cell + 1]; ++Slot)
				{
					const int32 PointIndex = Cache.GridPointIndices[Slot];

					// Project the stroke onto the sample's plane and measure there, so the falloff is a real world distance however the view was projected.
					FVector3f StrokeOnPlane = FVector3f::ZeroVector;
					if (!Cache.PointRays[PointIndex].IntersectSamplePlane(Position, Cache.PlaneNormal, StrokeOnPlane))
					{
						continue;
					}

					const float SquaredDistance = (StrokeOnPlane - Position).SizeSquared();
					if (SquaredDistance > SquaredFalloff)
					{
						continue;
					}

					// Inverse distance, so that a point between two strokes lands on the straight line between them: the shares work out to b/(a+b) and a/(a+b), 
					// The square of the distance instead would hold each stroke through its own neighbourhood and swing across in the middle.
					// Windowed to reach zero at the falloff rather than stopping at whatever it had left there, or a stroke would take a third of the blend the instant it came into range.
					// The window bends the straight line a little, by less the further the radius is set beyond the spacing between strokes.
					//
					// Thickness folds into the same weight,
					// so a stroke drawn heavily wins the point outright rather than only steering its direction while a hairline crossing it still contributes its pressure and arc length.
					const float Distance = FMath::Sqrt(SquaredDistance);
					const float Influence = Cache.ThicknessWeights[PointIndex]
						* (1.0f - Distance * InverseFalloffRadius)
						/ (Distance + Private::MinDistance);

					TangentSum += Cache.Tangents[PointIndex] * Influence;
					WeightSum += Cache.Weights[PointIndex] * Influence;
					ParamSum += Cache.Params[PointIndex] * Influence;
					InfluenceSum += Influence;
				}
			}
		}

		if (InfluenceSum <= 0.0f)
		{
			return false;
		}

		const FVector2f ViewTangent = (TangentSum / InfluenceSum).GetSafeNormal();
		if (ViewTangent.IsNearlyZero())
		{
			return false;
		}

		// The tangent is a direction in the view, so it is lifted by stepping along it and taking where that lands on the same plane.
		// Going through a ray keeps roll and perspective shear.
		FViewRay TangentRay;
		Private::MakeWorldRay(Cache.InverseViewProjection, ViewPoint + ViewTangent * Private::TangentStep, Cache.PlaneNormal, TangentRay);

		FVector3f TangentTarget = FVector3f::ZeroVector;
		if (!TangentRay.IntersectSamplePlane(Position, Cache.PlaneNormal, TangentTarget))
		{
			return false;
		}

		FVector3f WorldTangent = (TangentTarget - Position).GetSafeNormal();

		if (View.Settings.Lift == EDataflowStrokeLift::SurfaceTangent && SurfaceNormal)
		{
			WorldTangent = (WorldTangent - *SurfaceNormal * FVector3f::DotProduct(WorldTangent, *SurfaceNormal)).GetSafeNormal();
		}

		if (WorldTangent.IsNearlyZero())
		{
			return false;
		}

		// Left until last because it costs a ray cast, and a view with no stroke nearby has already // been refused by then.
		if (Settings.bTestOcclusion && IsHiddenFromView(ViewIndex, Position, ViewPoint))
		{
			return false;
		}

		OutDirection = WorldTangent;
		OutWeight = WeightSum / InfluenceSum;
		OutParam = ParamSum / InfluenceSum;

		return true;
	}

	bool FFieldEvaluator::IsHiddenFromView(int32 ViewIndex, const FVector3f& Position, const FVector2f& ViewPoint) const
	{
		if (!SurfaceTree)
		{
			return false;
		}

		const FViewCache& Cache = ViewCaches[ViewIndex];

		// The sample's own ray, so the march toward it starts where the camera did, perspective or not.
		FViewRay SampleRay;
		Private::MakeWorldRay(Cache.InverseViewProjection, ViewPoint, Cache.PlaneNormal, SampleRay);

		const float DistanceToSample = FVector3f::DotProduct(Position - SampleRay.Origin, SampleRay.Direction);
		if (DistanceToSample <= 0.0f)
		{
			return false;
		}

		const FRay3d Ray(FVector(SampleRay.Origin), FVector(SampleRay.Direction));

		double HitDistance = 0.0;
		int32 HitTriangle = IndexConstants::InvalidID;
		FVector3d HitBarycentrics = FVector3d::ZeroVector;
		if (!SurfaceTree->FindNearestHitTriangle(Ray, HitDistance, HitTriangle, HitBarycentrics))
		{
			return false;
		}

		// Marching from the camera rather than from the sample means the sample's own triangle is hit at roughly its own distance, not at zero, so only something genuinely in front counts.
		// The tolerance absorbs samples sitting a little inside the surface they belong to.
		const float Tolerance = FMath::Max(Private::OcclusionTolerance, DistanceToSample * Private::RelativeOcclusionTolerance);

		return HitDistance < DistanceToSample - Tolerance;
	}

	bool FFieldEvaluator::FindSurfaceNormal(const FVector3f& Position, FVector3f& OutNormal, float& OutDistance) const
	{
		if (!SurfaceTree)
		{
			return false;
		}

		double SquaredDistance = 0.0;
		const int32 TriangleIndex = SurfaceTree->FindNearestTriangle(FVector(Position), SquaredDistance);
		if (!Surface->IsTriangle(TriangleIndex))
		{
			return false;
		}

		OutNormal = FVector3f(Surface->GetTriNormal(TriangleIndex));
		OutDistance = float(FMath::Sqrt(SquaredDistance));

		return !OutNormal.IsNearlyZero();
	}

	float FFieldEvaluator::GetFacingRelevance(float DistanceToSurface) const
	{
		if (Settings.FacingFalloffDistance <= 0.0f)
		{
			return 1.0f;
		}

		const float Alpha = FMath::Clamp(DistanceToSurface / Settings.FacingFalloffDistance, 0.0f, 1.0f);

		return 1.0f - Alpha * Alpha * (3.0f - 2.0f * Alpha);
	}

	FFieldSample FFieldEvaluator::SampleAt(const FVector3f& Position) const
	{
		FVector3f SurfaceNormal = FVector3f::ZeroVector;
		float DistanceToSurface = 0.0f;
		const bool bHasSurfaceNormal = FindSurfaceNormal(Position, SurfaceNormal, DistanceToSurface);
		const float FacingRelevance = bHasSurfaceNormal ? GetFacingRelevance(DistanceToSurface) : 0.0f;


		FVector3f DirectionSum = FVector3f::ZeroVector;
		float WeightSum = 0.0f;
		float ParamSum = 0.0f;
		float FacingSum = 0.0f;

		for (int32 ViewIndex = 0; ViewIndex < StrokeViews.Views.Num(); ++ViewIndex)
		{
			const FDataflowStrokeView& View = StrokeViews.Views[ViewIndex];

			float Facing = 1.0f;
			if (FacingRelevance > 0.0f)
			{
				const float NormalAgainstView = FVector3f::DotProduct(SurfaceNormal, -FVector3f(View.ViewDirection));

				// The threshold folds into the weight rather than gating separately, so fading the test out with distance cannot leave a step at the point where it stops applying.
				// Max keeps the base non negative, which Pow needs for a fractional facing power.
				const float SurfaceFacing = (NormalAgainstView < View.Settings.FacingThreshold)
					? 0.0f
					: FMath::Pow(FMath::Max(NormalAgainstView, 0.0f), Settings.FacingPower);

				Facing = FMath::Lerp(1.0f, SurfaceFacing, FacingRelevance);
				if (Facing <= 0.0f)
				{
					continue;
				}
			}

			FVector3f ViewDirection = FVector3f::ZeroVector;
			float ViewWeight = 0.0f;
			float ViewParam = 0.0f;
			if (!SampleView(ViewIndex, Position, bHasSurfaceNormal ? &SurfaceNormal : nullptr, ViewDirection, ViewWeight, ViewParam))
			{
				continue;
			}

			DirectionSum += ViewDirection * Facing;
			WeightSum += ViewWeight * Facing;
			ParamSum += ViewParam * Facing;
			FacingSum += Facing;
		}

		FFieldSample Sample;
		if (FacingSum <= 0.0f)
		{
			Sample.Direction = Settings.FallbackDirection;
			return Sample;
		}

		// Divided through before normalizing: the facing weights can be arbitrarily small at a high facing power, 
		// and normalizing their raw sum would read as a degenerate direction and fall back on a sample that a view did contribute to.
		Sample.Direction = (DirectionSum / FacingSum).GetSafeNormal();
		if (Sample.Direction.IsNearlyZero())
		{
			Sample.Direction = Settings.FallbackDirection;
			return Sample;
		}

		Sample.Weight = WeightSum / FacingSum;
		Sample.Param = ParamSum / FacingSum;
		Sample.bValid = true;

		return Sample;
	}

	FBox FFieldEvaluator::GetRenderBounds() const
	{
		if (Surface)
		{
			const UE::Geometry::FAxisAlignedBox3d SurfaceBounds = Surface->GetBounds(true);
			const FVector Center = 0.5 * (FVector(SurfaceBounds.Min) + FVector(SurfaceBounds.Max));
			const FVector Extent = 0.5 * (FVector(SurfaceBounds.Max) - FVector(SurfaceBounds.Min));

			return FBox(Center - 1.2 * Extent, Center + 1.2 * Extent);
		}

		FBox Bounds(ForceInit);
		for (const FDataflowStrokeView& View : StrokeViews.Views)
		{
			Bounds += View.ViewOrigin;
		}

		return Bounds.IsValid ? Bounds.ExpandBy(100.0) : FBox(FVector(-50.0), FVector(50.0));
	}
}

FDataflowStrokeFieldVectorSampler::FDataflowStrokeFieldVectorSampler(const TSharedRef<const UE::Dataflow::StrokeField::FFieldEvaluator>& InEvaluator)
	: Evaluator(InEvaluator)
{
}

void FDataflowStrokeFieldVectorSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const
{
	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());

	if (!Evaluator)
	{
		for (int32 Index = 0; Index < NumSamples; ++Index)
		{
			OutValues[Index] = FVector3f::ZeroVector;
		}
		return;
	}

	ParallelFor(NumSamples, [this, &Positions, &OutValues](int32 Index)
		{
			OutValues[Index] = Evaluator->SampleAt(Positions[Index]).Direction;
		},
		UE::Dataflow::StrokeField::Private::GetParallelForFlags(NumSamples));
}

FBox FDataflowStrokeFieldVectorSampler::GetRenderBounds() const
{
	return Evaluator ? Evaluator->GetRenderBounds() : FDataflowVectorSamplerBase::GetRenderBounds();
}

FDataflowStrokeFieldFloatSampler::FDataflowStrokeFieldFloatSampler(
	const TSharedRef<const UE::Dataflow::StrokeField::FFieldEvaluator>& InEvaluator, EDataflowStrokeFieldFloatOutput InOutputType)
	: Evaluator(InEvaluator)
	, OutputType(InOutputType)
{
}

void FDataflowStrokeFieldFloatSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());

	if (!Evaluator)
	{
		for (int32 Index = 0; Index < NumSamples; ++Index)
		{
			OutValues[Index] = 0.0f;
		}
		return;
	}

	const bool bWantsWeight = OutputType == EDataflowStrokeFieldFloatOutput::Weight;

	ParallelFor(NumSamples, [this, bWantsWeight, &Positions, &OutValues](int32 Index)
		{
			const UE::Dataflow::StrokeField::FFieldSample FieldSample = Evaluator->SampleAt(Positions[Index]);
			OutValues[Index] = bWantsWeight ? FieldSample.Weight : FieldSample.Param;
		},
		UE::Dataflow::StrokeField::Private::GetParallelForFlags(NumSamples));
}

FBox FDataflowStrokeFieldFloatSampler::GetRenderBounds() const
{
	return Evaluator ? Evaluator->GetRenderBounds() : FDataflowFloatSamplerBase::GetRenderBounds();
}
