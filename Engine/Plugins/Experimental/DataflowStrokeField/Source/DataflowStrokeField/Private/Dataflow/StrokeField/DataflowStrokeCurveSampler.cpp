// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/StrokeField/DataflowStrokeCurveSampler.h"

#include "Async/ParallelFor.h"
#include "Dataflow/DataflowMesh.h"
#include "Dataflow/StrokeField/DataflowStrokeCurveProjection.h"
#include "Math/Box.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Dataflow::StrokeCurves
{
	namespace Private
	{
		/** Cap per axis on the acceleration grid so a dense drawing cannot blow up the cell count. */
		constexpr int32 MaxCurveGridResolution = 64;

		/** Below this many samples the work is too small to be worth handing to the task graph. */
		constexpr int32 MinCurveSamplesPerThread = 256;

		/**
		* Samples are independent, and once built the evaluator is read only: the caches are const and
		* the AABB tree queries it makes are const traversals, so they are safe to run concurrently.
		*/
		EParallelForFlags GetCurveParallelForFlags(int32 InNumSamples)
		{
			return InNumSamples < MinCurveSamplesPerThread ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None;
		}

		/**
		* Spacing the curves are resampled at before they are indexed, as a fraction of the falloff.
		* Half a radius leaves no reachable gap between one sample and the next.
		*/
		constexpr float SampleSpacingFraction = 0.5f;

		/** Floor on that spacing in centimetres, so a tiny falloff cannot ask for unbounded samples. */
		constexpr float MinSampleSpacing = 0.05f;

		/**
		* Floor on the falloff radius in centimetres, since the weighting divides by it.
		*
		* Tied to the sample spacing rather than chosen freely: a radius small enough that half of it
		* falls under the spacing floor would leave samples further apart than the radius can reach,
		* which is the gap the resampling exists to close. A tenth of a millimetre is already far
		* below anything a drawing on a model resolves.
		*/
		constexpr float MinCurveFalloffRadius = MinSampleSpacing / SampleSpacingFraction;

		/**
		* Floor on the distance to a curve, in centimetres, since the weighting divides by that too.
		*
		* A micron, so a sample landing on a curve outweighs one a centimetre off by ten thousand to
		* one and the drawn direction comes through whole, without the division running away.
		*/
		constexpr float MinCurveDistance = 1.0e-4f;
	}

	FCurveFieldEvaluator::FCurveFieldEvaluator(FDataflowStrokeCurves&& InCurves, const UDataflowMesh* InSurface,
		const FCurveEvaluatorSettings& InSettings)
		: StrokeCurves(MoveTemp(InCurves))
		, Settings(InSettings)
	{
		Settings.FalloffRadius = FMath::Max(Settings.FalloffRadius, Private::MinCurveFalloffRadius);
		Settings.FallbackDirection = Settings.FallbackDirection.GetSafeNormal();
		if (Settings.FallbackDirection.IsNearlyZero())
		{
			Settings.FallbackDirection = FVector3f::UpVector;
		}

		if (InSurface)
		{
			if (const UE::Geometry::FDynamicMesh3* const SurfaceMesh = InSurface->GetDynamicMesh())
			{
				Surface = MakeShared<UE::Geometry::FDynamicMesh3>(*SurfaceMesh);
				SurfaceTree = MakeUnique<UE::Geometry::FDynamicMeshAABBTree3>(Surface.Get());
			}
		}

		StrokeCurves.Sanitize();

		BuildPointCache();
		BuildGrid();
	}

	void FCurveFieldEvaluator::BuildPointCache()
	{
		const bool bUseThickness = Settings.ThicknessInfluence > 0.0f;

		/**
		* Samples are laid along each curve at a fixed spacing rather than taken from its stored points.
		*
		* A drawing is simplified as it is committed, so a straight stroke can arrive as two points far
		* enough apart that everything between them falls outside the falloff of either and the stroke
		* reads as a gap. Even spacing also stops a densely drawn curve outweighing a sparse one purely
		* by contributing more points to the same blend.
		*/
		const float MaxSpacing = FMath::Max(Settings.FalloffRadius * Private::SampleSpacingFraction,
			Private::MinSampleSpacing);

		for (const FDataflowStrokeCurve& Curve : StrokeCurves.Curves)
		{
			const int32 Count = Curve.Points.Num();

			// Two points cannot wrap: the seam and the span are the same segment, which would leave
			// every tangent zero.
			const bool bClosed = Curve.bClosed && Count >= 3;
			const int32 NumSegments = bClosed ? Count : Count - 1;

			// Taken against the default width so the base sits near one whatever the influence.
			// Only the ratio between curves matters anyway, since the blend normalizes by the total.
			const float RelativeThickness = FMath::Max(Curve.Width, UE_SMALL_NUMBER) / FDataflowStrokeCurve::DefaultWidth;

			auto AddSample = [this, bUseThickness, bClosed, RelativeThickness]
				(const FVector3f& InPosition, const FVector3f& InNormal, float InWeight,
					const FVector3f& InTangent, float InParam)
				{
					Points.Add(InPosition);
					Normals.Add(InNormal.GetSafeNormal());
					Weights.Add(InWeight);
					Tangents.Add(InTangent);
					Params.Add(InParam);
					ClosedSamples.Add(bClosed);
					ThicknessWeights.Add(bUseThickness
						? FMath::Pow(RelativeThickness * FMath::Max(InWeight, UE_SMALL_NUMBER), Settings.ThicknessInfluence)
						: 1.0f);
				};

			// Arc length in world units, so a gradient keeps its pace around the model rather than
			// stretching wherever the drawing happened to be far from the camera. The closing segment
			// counts, or a closed curve's arc length stops short of the seam it wraps at.
			float TotalLength = 0.0f;
			for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
			{
				TotalLength += FVector3f::Distance(
					Curve.Points[(SegmentIndex + 1) % Count].Position, Curve.Points[SegmentIndex].Position);
			}

			const float InverseTotalLength = TotalLength > UE_SMALL_NUMBER ? 1.0f / TotalLength : 0.0f;

			if (TotalLength <= UE_SMALL_NUMBER)
			{
				// Every point sits on top of the next. One sample still lets it pull on anything
				// that lands on it, which is all a curve of no length can mean.
				const FDataflowStrokeCurvePoint& Only = Curve.Points[0];
				AddSample(Only.Position, Only.Normal, Only.Weight, FVector3f::ZeroVector, 0.0f);

				continue;
			}

			// Placed at even arc length along the whole curve rather than per stored segment, so how
			// finely the stroke happened to be stored changes nothing. Taking at least one sample per
			// stored segment would let a curve kept as a hundred short segments outweigh the same
			// shape kept as one, purely by bringing more samples to the same blend.
			const int32 NumSpans = FMath::Max(1, FMath::CeilToInt(TotalLength / MaxSpacing));
			const int32 NumSamples = bClosed ? NumSpans : NumSpans + 1;
			const float Step = TotalLength / float(NumSpans);

			int32 SegmentIndex = 0;
			float SegmentStartLength = 0.0f;
			float SegmentLength = FVector3f::Distance(Curve.Points[1 % Count].Position, Curve.Points[0].Position);

			for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
			{
				const float TargetLength = Step * float(SampleIndex);

				// Walks forward only, so the whole curve costs one pass however many samples it takes.
				while (SegmentIndex < NumSegments - 1 && TargetLength > SegmentStartLength + SegmentLength)
				{
					SegmentStartLength += SegmentLength;
					++SegmentIndex;
					SegmentLength = FVector3f::Distance(
						Curve.Points[(SegmentIndex + 1) % Count].Position, Curve.Points[SegmentIndex].Position);
				}

				const FDataflowStrokeCurvePoint& Start = Curve.Points[SegmentIndex];
				const FDataflowStrokeCurvePoint& End = Curve.Points[(SegmentIndex + 1) % Count];

				const float Alpha = SegmentLength > UE_SMALL_NUMBER
					? FMath::Clamp((TargetLength - SegmentStartLength) / SegmentLength, 0.0f, 1.0f)
					: 0.0f;

				AddSample(
					FMath::Lerp(Start.Position, End.Position, Alpha),
					FMath::Lerp(Start.Normal, End.Normal, Alpha),
					FMath::Lerp(Start.Weight, End.Weight, Alpha),
					(End.Position - Start.Position).GetSafeNormal(),
					TargetLength * InverseTotalLength);
			}
		}
	}

	void FCurveFieldEvaluator::BuildGrid()
	{
		GridCellStarts.Reset();
		GridPointIndices.Reset();
		GridResolution = FIntVector(1, 1, 1);

		const int32 NumPoints = Points.Num();
		if (NumPoints == 0)
		{
			GridCellStarts.SetNumZeroed(2);
			return;
		}

		FVector3f Min = Points[0];
		FVector3f Max = Points[0];
		for (const FVector3f& Point : Points)
		{
			Min = Min.ComponentMin(Point);
			Max = Max.ComponentMax(Point);
		}

		GridMin = Min;

		// A cell per falloff radius, so a query never reaches past the 27 cells around the sample.
		const FVector3f Extent = (Max - Min).ComponentMax(FVector3f(UE_KINDA_SMALL_NUMBER));
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			GridResolution[Axis] = FMath::Clamp(FMath::CeilToInt(Extent[Axis] / Settings.FalloffRadius),
				1, Private::MaxCurveGridResolution);
			InverseCellSize[Axis] = float(GridResolution[Axis]) / Extent[Axis];
		}

		const int32 NumCells = GridResolution.X * GridResolution.Y * GridResolution.Z;

		TArray<int32> CellCounts;
		CellCounts.SetNumZeroed(NumCells);
		for (const FVector3f& Point : Points)
		{
			++CellCounts[GetCellIndex(GetCellCoord(Point))];
		}

		GridCellStarts.SetNumUninitialized(NumCells + 1);
		int32 RunningStart = 0;
		for (int32 CellIndex = 0; CellIndex < NumCells; ++CellIndex)
		{
			GridCellStarts[CellIndex] = RunningStart;
			RunningStart += CellCounts[CellIndex];
		}
		GridCellStarts[NumCells] = RunningStart;

		TArray<int32> Cursors(GridCellStarts.GetData(), NumCells);
		GridPointIndices.SetNumUninitialized(NumPoints);
		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			GridPointIndices[Cursors[GetCellIndex(GetCellCoord(Points[PointIndex]))]++] = PointIndex;
		}
	}

	FIntVector FCurveFieldEvaluator::GetCellCoord(const FVector3f& Position) const
	{
		const FVector3f Local = (Position - GridMin) * InverseCellSize;

		return FIntVector(
			FMath::Clamp(FMath::FloorToInt(Local.X), 0, GridResolution.X - 1),
			FMath::Clamp(FMath::FloorToInt(Local.Y), 0, GridResolution.Y - 1),
			FMath::Clamp(FMath::FloorToInt(Local.Z), 0, GridResolution.Z - 1));
	}

	int32 FCurveFieldEvaluator::GetCellIndex(const FIntVector& Coord) const
	{
		return (Coord.Z * GridResolution.Y + Coord.Y) * GridResolution.X + Coord.X;
	}

	bool FCurveFieldEvaluator::FindSurfaceNormal(const FVector3f& Position, FVector3f& OutNormal) const
	{
		return SurfaceTree && FindNearestNormal(*SurfaceTree, Position, OutNormal);
	}

	FCurveFieldSample FCurveFieldEvaluator::SampleAt(const FVector3f& Position) const
	{
		FCurveFieldSample Sample;
		Sample.Direction = Settings.FallbackDirection;

		if (Points.IsEmpty())
		{
			return Sample;
		}

		FVector3f SurfaceNormal = FVector3f::UpVector;
		const bool bHasSurfaceNormal = FindSurfaceNormal(Position, SurfaceNormal);

		const float FalloffRadius = Settings.FalloffRadius;
		const float InverseFalloffRadius = 1.0f / FalloffRadius;

		const FVector3f Reach(FalloffRadius);
		const FIntVector MinCoord = GetCellCoord(Position - Reach);
		const FIntVector MaxCoord = GetCellCoord(Position + Reach);

		FVector3f DirectionSum = FVector3f::ZeroVector;
		float WeightSum = 0.0f;
		float InfluenceSum = 0.0f;

		// Arc length is gathered two ways because the two kinds of curve mean different things by it.
		// Along an open curve it is a distance from one end, and averages straight. Around a closed
		// one it is an angle, where 0 and 1 are the same place, so samples either side of the seam
		// have to be averaged as directions or they come out halfway round the loop.
		float OpenParamSum = 0.0f;
		float OpenInfluence = 0.0f;
		FVector2f ClosedParamSum = FVector2f::ZeroVector;
		float ClosedInfluence = 0.0f;

		for (int32 Z = MinCoord.Z; Z <= MaxCoord.Z; ++Z)
		{
			for (int32 Y = MinCoord.Y; Y <= MaxCoord.Y; ++Y)
			{
				const int32 RowStart = GetCellIndex(FIntVector(0, Y, Z));

				for (int32 X = MinCoord.X; X <= MaxCoord.X; ++X)
				{
					const int32 CellIndex = RowStart + X;

					for (int32 Slot = GridCellStarts[CellIndex]; Slot < GridCellStarts[CellIndex + 1]; ++Slot)
					{
						const int32 PointIndex = GridPointIndices[Slot];

						// The two sides of a thin shape are closer to each other than the falloff
						// radius, so distance alone would let a drawing bleed through to the back.
						if (bHasSurfaceNormal
							&& FVector3f::DotProduct(Normals[PointIndex], SurfaceNormal) < Settings.NormalThreshold)
						{
							continue;
						}

						const float Distance = FVector3f::Distance(Points[PointIndex], Position);
						if (Distance >= FalloffRadius)
						{
							continue;
						}

						const float Influence = ThicknessWeights[PointIndex]
							* (1.0f - Distance * InverseFalloffRadius)
							/ (Distance + Private::MinCurveDistance);

						DirectionSum += Tangents[PointIndex] * Influence;
						WeightSum += Weights[PointIndex] * Influence;
						InfluenceSum += Influence;

						if (ClosedSamples[PointIndex])
						{
							const float Angle = Params[PointIndex] * UE_TWO_PI;
							ClosedParamSum += FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Influence;
							ClosedInfluence += Influence;
						}
						else
						{
							OpenParamSum += Params[PointIndex] * Influence;
							OpenInfluence += Influence;
						}
					}
				}
			}
		}

		if (InfluenceSum <= 0.0f)
		{
			return Sample;
		}

		const float InverseInfluence = 1.0f / InfluenceSum;
		Sample.Weight = WeightSum * InverseInfluence;

		// Whichever kind of curve has most of the say decides how its arc length reads. Mixing the
		// two would be averaging a distance with an angle.
		if (ClosedInfluence > OpenInfluence)
		{
			const float Angle = FMath::Atan2(ClosedParamSum.Y, ClosedParamSum.X);
			Sample.Param = Angle < 0.0f ? (Angle + UE_TWO_PI) / UE_TWO_PI : Angle / UE_TWO_PI;
		}
		else if (OpenInfluence > 0.0f)
		{
			Sample.Param = OpenParamSum / OpenInfluence;
		}

		FVector3f Direction = DirectionSum * InverseInfluence;
		if (Settings.bProjectToSurfaceTangent && bHasSurfaceNormal)
		{
			Direction -= SurfaceNormal * FVector3f::DotProduct(Direction, SurfaceNormal);
		}

		Direction = Direction.GetSafeNormal();
		if (Direction.IsNearlyZero())
		{
			// Curves that met head on cancelled out. The pressure and arc length they agreed on still stand.
			return Sample;
		}

		Sample.Direction = Direction;
		Sample.bValid = true;

		return Sample;
	}

	FBox FCurveFieldEvaluator::GetRenderBounds() const
	{
		if (Surface)
		{
			const UE::Geometry::FAxisAlignedBox3d SurfaceBounds = Surface->GetBounds(true);
			const FVector Center = 0.5 * (FVector(SurfaceBounds.Min) + FVector(SurfaceBounds.Max));
			const FVector Extent = 0.5 * (FVector(SurfaceBounds.Max) - FVector(SurfaceBounds.Min));

			return FBox(Center - 1.2 * Extent, Center + 1.2 * Extent);
		}

		FBox Bounds(ForceInit);
		for (const FVector3f& Point : Points)
		{
			Bounds += FVector(Point);
		}

		return Bounds.IsValid ? Bounds.ExpandBy(Settings.FalloffRadius) : FBox(FVector(-50.0), FVector(50.0));
	}
}

FDataflowStrokeCurveVectorSampler::FDataflowStrokeCurveVectorSampler(
	const TSharedRef<const UE::Dataflow::StrokeCurves::FCurveFieldEvaluator>& InEvaluator)
	: Evaluator(InEvaluator)
{
}

void FDataflowStrokeCurveVectorSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const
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
		UE::Dataflow::StrokeCurves::Private::GetCurveParallelForFlags(NumSamples));
}

FBox FDataflowStrokeCurveVectorSampler::GetRenderBounds() const
{
	return Evaluator ? Evaluator->GetRenderBounds() : FDataflowVectorSamplerBase::GetRenderBounds();
}

FDataflowStrokeCurveFloatSampler::FDataflowStrokeCurveFloatSampler(
	const TSharedRef<const UE::Dataflow::StrokeCurves::FCurveFieldEvaluator>& InEvaluator,
	EDataflowStrokeCurveFloatOutput InOutputType)
	: Evaluator(InEvaluator)
	, OutputType(InOutputType)
{
}

void FDataflowStrokeCurveFloatSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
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

	const bool bWantsWeight = OutputType == EDataflowStrokeCurveFloatOutput::Weight;

	ParallelFor(NumSamples, [this, bWantsWeight, &Positions, &OutValues](int32 Index)
		{
			const UE::Dataflow::StrokeCurves::FCurveFieldSample FieldSample = Evaluator->SampleAt(Positions[Index]);
			OutValues[Index] = bWantsWeight ? FieldSample.Weight : FieldSample.Param;
		},
		UE::Dataflow::StrokeCurves::Private::GetCurveParallelForFlags(NumSamples));
}

FBox FDataflowStrokeCurveFloatSampler::GetRenderBounds() const
{
	return Evaluator ? Evaluator->GetRenderBounds() : FDataflowFloatSamplerBase::GetRenderBounds();
}
