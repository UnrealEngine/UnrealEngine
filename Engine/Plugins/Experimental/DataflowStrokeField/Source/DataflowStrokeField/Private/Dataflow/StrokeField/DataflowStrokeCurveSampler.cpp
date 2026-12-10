// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		/**
		* Least of a unit direction that has to survive flattening for the result to carry a bearing.
		*
		* Flattening leaves the sine of the angle the direction makes with the surface normal, so a
		* thousandth is under a tenth of a degree off it: deep enough inside the degenerate cone that
		* nothing drawn across a surface lands there by accident, and well clear of where float
		* precision would be the one deciding the answer.
		*/
		constexpr float MinFlattenedLength = 1.0e-3f;

		/**
		* How many times the search may double its radius looking for enough curves.
		*
		* A guard against spinning, not a reach: the search already stops at the furthest corner of
		* the grid. Doubling covers a billion times the starting radius well inside this, so it is
		* the grid that ends the search in every case that can actually arise.
		*/
		constexpr int32 MaxSearchExpansions = 32;

		/**
		* How far past the threshold a curve has to face before it carries its full say.
		*
		* A band rather than a step, so a curve fades as it turns away from the surface under the
		* sample instead of vanishing from one sample to the next and taking the direction with it.
		*/
		constexpr float NormalAlignmentBand = 0.25f;

		/**
		* Least say a curve keeps however far it faces away.
		*
		* A thousandth, so anything better placed drowns it out wherever there is something better
		* placed. Where there is not, the drawing still answers: a stroke on the chest read from the
		* back is a poor answer, but it is a better one than the fallback direction, and it cannot
		* leave the hole that refusing outright would.
		*/
		constexpr float MinNormalAlignment = 1.0e-3f;

		/**
		* How much the curves reaching a sample have to agree before their average is used.
		*
		* The length of the mean of their unit tangents, so a tenth is about where two curves of equal
		* say are ten degrees off meeting head on. Past that the average is mostly what failed to
		* cancel rather than anything either curve said, and normalizing it back to full length would
		* dress that up as a direction.
		*/
		constexpr float MinDirectionCoherence = 0.1f;

		/**
		* How far past the last curve the blend reaches when the drawing holds no more than the
		* sample asked for.
		*
		* Twice its distance, so the furthest keeps about half the say of one sitting on top of the
		* sample rather than none at all. Any figure continuous in the distance would serve, since
		* with the whole drawing in hand there is no set left to change and nothing to keep steady.
		*/
		constexpr float LoneCurveBlendMargin = 2.0f;

		/**
		* Slots in the gather's curve table. A power of two, so the hash wraps with a mask.
		*
		* Past any number of curves that could reach one sample, since a drawing holding a thousand
		* separate strokes would be a remarkable one and they would have to be piled on top of each
		* other to arrive together. Size costs nothing here: the table is stamped rather than
		* cleared, so a gather never walks it.
		*/
		constexpr int32 CurveSlotCount = 1024;

		/** One curve's place in the gather's table, good only for the gather that stamped it. */
		struct FCurveSlot
		{
			uint32 Generation = 0;
			int32 CurveIndex = INDEX_NONE;
			int32 ProximityIndex = INDEX_NONE;
		};

		/**
		* The slot holding this curve for this gather, or the one it should take.
		*
		* A slot left by an earlier gather reads as empty, which is what lets the table be reused
		* without clearing it: emptying a thousand slots for every one of millions of samples would
		* cost more than the walk the table replaced.
		*/
		int32 FindCurveSlot(const FCurveSlot* InSlots, uint32 InGeneration, int32 InCurveIndex)
		{
			int32 Slot = InCurveIndex & (CurveSlotCount - 1);

			for (int32 Probe = 0; Probe < CurveSlotCount; ++Probe)
			{
				const FCurveSlot& Held = InSlots[Slot];
				if (Held.Generation != InGeneration || Held.CurveIndex == InCurveIndex)
				{
					return Slot;
				}

				Slot = (Slot + 1) & (CurveSlotCount - 1);
			}

			return INDEX_NONE;
		}
	}

	FCurveFieldEvaluator::FCurveFieldEvaluator(FDataflowStrokeCurves&& InCurves, const UDataflowMesh* InSurface,
		const FCurveEvaluatorSettings& InSettings)
		: StrokeCurves(MoveTemp(InCurves))
		, Settings(InSettings)
	{
		Settings.FalloffRadius = FMath::Max(Settings.FalloffRadius, Private::MinCurveFalloffRadius);
		Settings.NormalReachScale = FMath::Max(Settings.NormalReachScale, 1.0f);
		MaxReach = Settings.FalloffRadius * Settings.NormalReachScale;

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

		// Counted as they are cached rather than taken from the drawing, since a curve with no
		// length is passed over and one the blend can never reach for should not be among the
		// number it reaches for.
		NumCurves = 0;

		for (int32 CurveIndex = 0; CurveIndex < StrokeCurves.Curves.Num(); ++CurveIndex)
		{
			const FDataflowStrokeCurve& Curve = StrokeCurves.Curves[CurveIndex];
			const int32 Count = Curve.Points.Num();

			// Two points cannot wrap: the seam and the span are the same segment, which would leave
			// every tangent zero.
			const bool bClosed = Curve.bClosed && Count >= 3;
			const int32 NumSegments = bClosed ? Count : Count - 1;

			// Taken against the default width so the base sits near one whatever the influence.
			// Only the ratio between curves matters anyway, since the blend normalizes by the total.
			const float RelativeThickness = FMath::Max(Curve.Width, UE_SMALL_NUMBER) / FDataflowStrokeCurve::DefaultWidth;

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

			auto AddSample = [this, bUseThickness, bClosed, RelativeThickness, TotalLength, InverseTotalLength, CurveIndex]
				(const FVector3f& InPosition, const FVector3f& InNormal, float InWeight,
					const FVector3f& InTangent, float InArcLength)
				{
					Points.Add(InPosition);
					Normals.Add(InNormal.GetSafeNormal());
					Weights.Add(InWeight);
					Tangents.Add(InTangent);
					Params.Add(InArcLength * InverseTotalLength);

					// What is left of the curve ahead of this point, which is how much of the drawn
					// path a strand rooted here still has to follow. A stroke drawn from the crown to
					// the neck is one hair's journey, not a length every hair under it is given: the
					// ones near the end of it are nearly at the tip already.
					// A loop has no end to run out at, so it keeps its whole length throughout.
					Lengths.Add(bClosed ? TotalLength : TotalLength - InArcLength);

					ClosedSamples.Add(bClosed);
					CurveIndices.Add(CurveIndex);
					ThicknessWeights.Add(bUseThickness
						? FMath::Pow(RelativeThickness * FMath::Max(InWeight, UE_SMALL_NUMBER), Settings.ThicknessInfluence)
						: 1.0f);
				};

			if (TotalLength <= UE_SMALL_NUMBER)
			{
				// Every point sits on top of the next, so the curve has no direction to give and no
				// length to be anywhere along. Caching it anyway put a curve in reach that answered
				// nothing: a sample would count it among the neighbours it was looking for, stop
				// widening, and then find it had nothing to say.
				continue;
			}

			// Where the curve's samples start, so it can be told afterwards whether it managed to
			// leave any. A curve long enough overall can still be built from steps each too short
			// to carry a direction, and every one of them is passed over below.
			const int32 FirstSampleIndex = Points.Num();

			// A sample on every stored point, and as many between them as the spacing asks for.
			//
			// Two neighbouring samples then always lie on the same drawn segment, which is what lets
			// a reader place itself along the straight line between them and still land where the
			// artist drew. A line that spanned a corner would cut across it, and the arc length read
			// there would belong to neither side of the bend.
			//
			// Spaced within each segment rather than evenly along the whole curve. Even spacing was
			// there to stop a curve stored as a hundred short segments outweighing the same shape
			// stored as one, by bringing more of itself to the same blend. That cannot happen now the
			// blend takes a single point from each curve however many of them land in range.
			float SegmentStartLength = 0.0f;
			FVector3f LastTangent = FVector3f::ZeroVector;

			for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
			{
				const FDataflowStrokeCurvePoint& Start = Curve.Points[SegmentIndex];
				const FDataflowStrokeCurvePoint& End = Curve.Points[(SegmentIndex + 1) % Count];

				// A stored point repeated leaves a segment with no length and no direction to give.
				// Passing over it costs nothing, since the segment after opens on the same position
				// and does have one, where sampling it would plant a directionless point for every
				// reader to find first and come away with nothing.
				const float SegmentLength = FVector3f::Distance(End.Position, Start.Position);
				if (SegmentLength <= UE_SMALL_NUMBER)
				{
					continue;
				}

				const FVector3f Tangent = (End.Position - Start.Position).GetSafeNormal();
				LastTangent = Tangent;

				// Opens on the stored point and stops short of the next one, which the following
				// segment opens with in its turn.
				const int32 NumSteps = FMath::Max(1, FMath::CeilToInt(SegmentLength / MaxSpacing));
				for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
				{
					const float Alpha = float(StepIndex) / float(NumSteps);

					AddSample(
						FMath::Lerp(Start.Position, End.Position, Alpha),
						FMath::Lerp(Start.Normal, End.Normal, Alpha),
						FMath::Lerp(Start.Weight, End.Weight, Alpha),
						Tangent,
						SegmentStartLength + Alpha * SegmentLength);
				}

				SegmentStartLength += SegmentLength;
			}

			// An open curve finishes on a point no segment opened with. A closed one wraps back onto
			// the sample its first segment began with, so adding it there would double the seam.
			// Carrying the last direction the curve had rather than taking it from the final two
			// points, which say nothing when those two are the repeated pair. A curve that left no
			// direction at all left no samples either, and ending it on a directionless one would
			// put back exactly the point every reader has to look past.
			if (!bClosed && !LastTangent.IsNearlyZero())
			{
				const FDataflowStrokeCurvePoint& Last = Curve.Points[Count - 1];

				AddSample(Last.Position, Last.Normal, Last.Weight, LastTangent, TotalLength);
			}

			// Counted only if it actually left something to find, so the number of curves the blend
			// reaches for never includes one it cannot reach.
			if (Points.Num() > FirstSampleIndex)
			{
				++NumCurves;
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
		GridMax = Max;

		// A cell per furthest reach, so a query never looks past the 27 cells around the sample.
		// Sized against the reach rather than the radius because the normal stretch points wherever
		// the drawing's normals do, which no axis aligned cell can be narrowed against.
		const FVector3f Extent = (Max - Min).ComponentMax(FVector3f(UE_KINDA_SMALL_NUMBER));
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			GridResolution[Axis] = FMath::Clamp(FMath::CeilToInt(Extent[Axis] / MaxReach),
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

	float FCurveFieldEvaluator::GetMaxUsefulRadius(const FVector3f& Position) const
	{
		// Distance to the furthest corner of everything the grid holds, measured from where the
		// sample actually stands. The span of the grid alone says nothing about that: a sample
		// twenty centimetres away from a one centimetre drawing is already past the span, and a
		// search that gave up there would report no curves with one plainly in reach.
		const FVector3f ToFurthest(
			FMath::Max(FMath::Abs(Position.X - GridMin.X), FMath::Abs(Position.X - GridMax.X)),
			FMath::Max(FMath::Abs(Position.Y - GridMin.Y), FMath::Abs(Position.Y - GridMax.Y)),
			FMath::Max(FMath::Abs(Position.Z - GridMin.Z), FMath::Abs(Position.Z - GridMax.Z)));

		return ToFurthest.Size();
	}

	bool FCurveFieldEvaluator::FindSurfaceNormal(const FVector3f& Position, FVector3f& OutNormal) const
	{
		return SurfaceTree && FindNearestNormal(*SurfaceTree, Position, OutNormal);
	}

	float FCurveFieldEvaluator::MeasureDistance(const FVector3f& Position, int32 PointIndex) const
	{
		const FVector3f Offset = Position - Points[PointIndex];

		if (Settings.NormalReachScale <= 1.0f)
		{
			return Offset.Size();
		}

		// Measured across the curve's own normal rather than straight through space, so a strand
		// standing off the surface stays with the curve it grew from instead of drifting to whichever
		// curve happens to be nearest in a straight line.
		const float NormalOffset = FVector3f::DotProduct(Offset, Normals[PointIndex]);
		const FVector3f Tangential = Offset - Normals[PointIndex] * NormalOffset;

		// Outward only, or the same reach would carry a curve through a thin shape to its other side,
		// which the normal threshold exists to prevent.
		const float ScaledNormalOffset = NormalOffset > 0.0f
			? NormalOffset / Settings.NormalReachScale
			: NormalOffset;

		return FMath::Sqrt(Tangential.SizeSquared() + ScaledNormalOffset * ScaledNormalOffset);
	}

	void FCurveFieldEvaluator::GatherNearestPerCurve(const FVector3f& Position, float InSearchRadius,
		FCurveProximities& OutProximities) const
	{
		OutProximities.Reset();

		// Recognising a curve already gathered has to cost the same whether two of them reached the
		// sample or two hundred, since this runs for every cached point in range and that for every
		// one of millions of samples.
		//
		// One table per thread, carried between gathers and stamped with a number that moves on each
		// time, so nothing is emptied and nothing is shared. Samples are handed out across threads
		// and are otherwise independent, which is the only reason this can be kept at all.
		static thread_local Private::FCurveSlot CurveSlots[Private::CurveSlotCount];
		static thread_local uint32 GatherGeneration = 0;

		if (++GatherGeneration == 0)
		{
			// Wrapped, so every stamp still in the table reads as current. Four billion gathers in,
			// and the once-ever cost of putting it right is a thousand writes.
			for (Private::FCurveSlot& Stale : CurveSlots)
			{
				Stale = Private::FCurveSlot();
			}

			++GatherGeneration;
		}

		// The metric shortens the outward axis, so a curve within InSearchRadius of the sample can lie
		// that much further away in world space. The cell range has to allow for it or the search
		// would quietly miss the very curves the stretch exists to reach.
		const FVector3f Reach(InSearchRadius * FMath::Max(Settings.NormalReachScale, 1.0f));
		const FIntVector MinCoord = GetCellCoord(Position - Reach);
		const FIntVector MaxCoord = GetCellCoord(Position + Reach);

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

						const float Distance = MeasureDistance(Position, PointIndex);
						if (Distance > InSearchRadius)
						{
							continue;
						}

						const int32 CurveIndex = CurveIndices[PointIndex];

						// Which entry this curve already holds, found by probing rather than by
						// walking the list. This runs for every cached point in range, so a walk
						// cost the points in range times the curves among them, and a dense drawing
						// pays that on every one of millions of samples.
						// Full only if more than a thousand separate curves reached this one sample,
						// which takes a drawing nobody is going to make. Leaving the point out is
						// still the right answer over walking the list: one curve among a thousand
						// cannot move a blend that divides by their total.
						const int32 CurveSlot = Private::FindCurveSlot(CurveSlots, GatherGeneration, CurveIndex);
						if (CurveSlot == INDEX_NONE)
						{
							continue;
						}

						// Named rather than positional: the place along the curve is pinned down later,
						// and listing these in order would quietly hand the distance to whichever
						// field came to sit second.
						FCurveProximity Nearer;
						Nearer.PointIndex = PointIndex;
						Nearer.Distance = Distance;

						Private::FCurveSlot& Held = CurveSlots[CurveSlot];
						if (Held.Generation != GatherGeneration)
						{
							Held.Generation = GatherGeneration;
							Held.CurveIndex = CurveIndex;
							Held.ProximityIndex = OutProximities.Num();

							OutProximities.Add(Nearer);
						}
						else if (Distance < OutProximities[Held.ProximityIndex].Distance)
						{
							OutProximities[Held.ProximityIndex] = Nearer;
						}
					}
				}
			}
		}
	}

	void FCurveFieldEvaluator::RefineAlongCurve(const FVector3f& Position, FCurveProximity& InOutProximity) const
	{
		const int32 PointIndex = InOutProximity.PointIndex;
		const int32 CurveIndex = CurveIndices[PointIndex];

		float BestDistanceSquared = TNumericLimits<float>::Max();

		/**
		* Shorten the way out of the surface, as the gather's own measure does.
		*
		* Finding the place along the curve by plain distance while the curve itself was chosen by a
		* stretched one lands on a different place entirely once the stretch is on, and the arc length
		* read there belongs to neither.
		*
		* Taken against the cached point's normal and applied to both sides of the stretch rather than
		* only outwards. Over one resampling step the normal barely turns and the sample stays on one
		* side, so the two agree where it matters, and this stays a projection rather than a search.
		*/
		const FVector3f Normal = Normals[PointIndex];
		const float NormalShrink = 1.0f - 1.0f / FMath::Max(Settings.NormalReachScale, 1.0f);

		auto Compress = [&Normal, NormalShrink](const FVector3f& Delta)
			{
				return Delta - Normal * (FVector3f::DotProduct(Delta, Normal) * NormalShrink);
			};

		const FVector3f ToSample = Compress(Position - Points[PointIndex]);

		// Cached points run in order along their curve, so the two either side of this one are the
		// segments it sits between. One of them belonging to another curve means the curve ended.
		const int32 Neighbours[] = { PointIndex - 1, PointIndex + 1 };
		for (const int32 NeighbourIndex : Neighbours)
		{
			if (!Points.IsValidIndex(NeighbourIndex) || CurveIndices[NeighbourIndex] != CurveIndex)
			{
				continue;
			}

			const FVector3f Segment = Compress(Points[NeighbourIndex] - Points[PointIndex]);
			const float SegmentLengthSquared = Segment.SizeSquared();
			if (SegmentLengthSquared <= UE_SMALL_NUMBER)
			{
				continue;
			}

			const float Alpha = FMath::Clamp(
				FVector3f::DotProduct(ToSample, Segment) / SegmentLengthSquared, 0.0f, 1.0f);

			const float DistanceSquared = (ToSample - Segment * Alpha).SizeSquared();
			if (DistanceSquared < BestDistanceSquared)
			{
				BestDistanceSquared = DistanceSquared;
				InOutProximity.NextPointIndex = NeighbourIndex;
				InOutProximity.Alpha = Alpha;
			}
		}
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

		// The radius is where the blend starts, not where the drawing stops. Widening it until enough
		// curves are in range is what keeps the field answerable everywhere, so an artist can leave
		// space between strokes instead of filling it to stop the defaults showing through.
		// How many curves have a say, and then one more to stand at the edge of the blend carrying
		// nothing. Asking only for the ones that contribute left the furthest of them doubling as
		// the edge, so the last curve to arrive always weighed nothing: at one, the only curve in
		// hand weighed nothing at all and the sample fell back to naming it outright, which is a
		// switch and not a blend. Two is the fewest that can mix, since two curves tying for nearest
		// both need to be inside the edge.
		const int32 WantedContributors = FMath::Max(Settings.NeighbourCount, 2);
		const int32 WantedNeighbours = FMath::Clamp(WantedContributors + 1, 1, FMath::Max(NumCurves, 1));

		FCurveProximities Proximities;

		// Clamped to the furthest reach rather than stopped short of it, so the last widening is
		// always gathered at before the loop gives up. Stopping on the doubled radius instead left
		// the widest search the one radius never actually queried.
		// Known to be slow where a drawing is sparse, and left that way. Each widening walks every
		// cell its box covers, empty ones included, and a search that has to cross the whole grid
		// walks all of them. Answering everywhere is what the artists asked for and this is what it
		// costs; past some width, reading the cached points straight through would be cheaper than
		// visiting the cells they are filed under, since their number is what is really bounded.
		const float MaxUsefulRadius = GetMaxUsefulRadius(Position);

		float SearchRadius = FMath::Min(Settings.FalloffRadius, MaxUsefulRadius);
		for (int32 Attempt = 0; Attempt < Private::MaxSearchExpansions; ++Attempt)
		{
			GatherNearestPerCurve(Position, SearchRadius, Proximities);

			if (Proximities.Num() >= WantedNeighbours || SearchRadius >= MaxUsefulRadius)
			{
				break;
			}

			SearchRadius = FMath::Min(SearchRadius * 2.0f, MaxUsefulRadius);
		}

		if (Proximities.IsEmpty())
		{
			// Either there is nothing drawn within reach of the whole grid, or the normal threshold
			// refused everything that was. The second is deliberate: a stroke on the chest is meant
			// to have nothing to say about the back.
			return Sample;
		}

		Proximities.Sort([](const FCurveProximity& A, const FCurveProximity& B)
			{
				return A.Distance < B.Distance;
			});

		// Once per curve rather than once per candidate point: only the handful that reached the
		// sample are worth pinning down, and the gather has already thrown the rest away.
		for (FCurveProximity& Proximity : Proximities)
		{
			RefineAlongCurve(Position, Proximity);
		}

		// What a curve has to say where the sample actually falls, rather than at the cached point
		// the gather happened to settle on.
		auto Interpolate = [](const TArray<float>& Values, const FCurveProximity& Proximity)
			{
				return Proximity.NextPointIndex != INDEX_NONE
					? FMath::Lerp(Values[Proximity.PointIndex], Values[Proximity.NextPointIndex], Proximity.Alpha)
					: Values[Proximity.PointIndex];
			};

		// The curve asked for last sits exactly at the edge of the blend and so carries no weight.
		// That is what lets curves enter and leave the set as the sample moves without the direction
		// stepping as they do.
		//
		// Counted off against the neighbour count rather than against whatever the search happened to
		// sweep up. A widening pass returns everything inside the radius it ended on, which can reach
		// well past the curve that satisfied it, and measuring the blend against that let the edge
		// jump outward the moment one curve slipped out of the starting radius.
		//
		// Unless the drawing has no more curves than the sample asked for. Nothing can then enter or
		// leave the set however the sample moves, so nothing needs to sit at the edge carrying
		// nothing, and holding the blend open past the last of them is what keeps two lone curves
		// mixing rather than swapping over as the sample crosses between them. A property of the
		// drawing and not of where the sample stands, so it cannot itself become a seam.
		const bool bHoldsEveryCurve = NumCurves <= WantedContributors;

		const int32 EdgeIndex = FMath::Min(WantedContributors, Proximities.Num() - 1);
		const float EdgeDistance = bHoldsEveryCurve
			? Proximities.Last().Distance * Private::LoneCurveBlendMargin
			: Proximities[EdgeIndex].Distance;

		const float BlendRadius = FMath::Max(Settings.FalloffRadius, EdgeDistance);
		const float InverseBlendRadius = 1.0f / FMath::Max(BlendRadius, Private::MinCurveFalloffRadius);

		/**
		* One curve's tangent, laid against the surface under the sample before anything averages it.
		*
		* A curve sits on its own patch of a curved surface, so its tangent carries a little of that
		* patch's tilt as seen from here. Averaging first and flattening the result afterwards lets
		* those tilts survive wherever the parts lying along the surface cancel out, and that is the
		* definition of a singularity. A head has to have one: it is a sphere, and a sphere cannot be
		* combed flat. All that is left at one is the tilt, which points along the normal, and a
		* strand handed it stands on end. Laying each curve down first leaves nothing pointing that
		* way to survive.
		*/
		auto LayAgainstSurface = [this, &SurfaceNormal, bHasSurfaceNormal](const FCurveProximity& Proximity)
			{
				FVector3f Tangent = Proximity.NextPointIndex != INDEX_NONE
					? FMath::Lerp(Tangents[Proximity.PointIndex], Tangents[Proximity.NextPointIndex], Proximity.Alpha)
					: Tangents[Proximity.PointIndex];

				// A stroke that doubles back carries opposite directions either side of the turn,
				// and halfway between them they cancel. The curve has a direction there all the
				// same, so take the one belonging to whichever of the two the sample is nearest
				// rather than report a curve that runs somewhere as running nowhere.
				if (Tangent.IsNearlyZero())
				{
					Tangent = Tangents[Proximity.PointIndex];
				}

				if (!Settings.bProjectToSurfaceTangent || !bHasSurfaceNormal)
				{
					return Tangent;
				}

				const FVector3f Flattened = Tangent - SurfaceNormal * FVector3f::DotProduct(Tangent, SurfaceNormal);

				// Only a curve standing off the surface itself, as a mohawk does, has nothing left
				// once flattened. Standing off was the whole of what it had to say, so it keeps it.
				return Flattened.SizeSquared() < Private::MinFlattenedLength * Private::MinFlattenedLength
					? Tangent
					: Flattened.GetSafeNormal();
			};

		/**
		* The nearest curve that has a direction to give, or INDEX_NONE where none of them do.
		*
		* A curve of two points sitting on each other passes the sanitizer and caches a zero tangent.
		* Taking the nearest curve blind would hand that back and fall through to the fallback with a
		* usable curve standing just behind it.
		*/
		auto FindNearestDirectional = [&Proximities, &LayAgainstSurface]() -> const FCurveProximity*
			{
				for (const FCurveProximity& Proximity : Proximities)
				{
					if (!LayAgainstSurface(Proximity).GetSafeNormal().IsNearlyZero())
					{
						return &Proximity;
					}
				}

				return nullptr;
			};

		FVector3f DirectionSum = FVector3f::ZeroVector;
		float WeightSum = 0.0f;
		float LengthSum = 0.0f;
		float InfluenceSum = 0.0f;

		// Arc length is gathered two ways because the two kinds of curve mean different things by it.
		// Along an open curve it is a distance from one end, and averages straight. Around a closed
		// one it is an angle, where 0 and 1 are the same place, so samples either side of the seam
		// have to be averaged as directions or they come out halfway round the loop.
		float OpenParamSum = 0.0f;
		float OpenInfluence = 0.0f;
		FVector2f ClosedParamSum = FVector2f::ZeroVector;
		float ClosedInfluence = 0.0f;

		for (const FCurveProximity& Proximity : Proximities)
		{
			const int32 PointIndex = Proximity.PointIndex;

			// How much the curve faces the way the surface under the sample does, as a weight rather
			// than a gate. The two sides of a thin shape sit closer together than the blend reaches,
			// so without this a drawing bleeds through to the back; refusing a curve outright instead
			// left nothing to answer with wherever everything in range faced the wrong way, and the
			// sample fell through to the fallback direction.
			float Alignment = 1.0f;
			if (bHasSurfaceNormal)
			{
				// Read where the sample falls along the curve, as everything else about the curve
				// is. Taking it from the cached point alone let the weight step as the nearest of
				// them changed, which is the stepping the rest of this works to avoid.
				const FVector3f CurveNormal = Proximity.NextPointIndex != INDEX_NONE
					? FMath::Lerp(Normals[PointIndex], Normals[Proximity.NextPointIndex], Proximity.Alpha).GetSafeNormal()
					: Normals[PointIndex];

				const float Agreement = FVector3f::DotProduct(CurveNormal, SurfaceNormal);

				// Held far enough below one to leave the band somewhere to run. A threshold of one
				// would put the far end at 1.25, which no dot product of unit vectors can reach, so
				// a curve facing exactly the right way would score the same as one facing backwards.
				const float BandStart = FMath::Min(Settings.NormalThreshold, 1.0f - Private::NormalAlignmentBand);

				Alignment = FMath::Max(
					FMath::SmoothStep(BandStart, BandStart + Private::NormalAlignmentBand, Agreement),
					Private::MinNormalAlignment);
			}

			const float Influence = Interpolate(ThicknessWeights, Proximity) * Alignment
				* FMath::Max(1.0f - Proximity.Distance * InverseBlendRadius, 0.0f)
				/ (Proximity.Distance + Private::MinCurveDistance);

			DirectionSum += LayAgainstSurface(Proximity) * Influence;
			WeightSum += Interpolate(Weights, Proximity) * Influence;
			LengthSum += Interpolate(Lengths, Proximity) * Influence;
			InfluenceSum += Influence;

			if (ClosedSamples[PointIndex])
			{
				const float Angle = Interpolate(Params, Proximity) * UE_TWO_PI;
				ClosedParamSum += FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Influence;
				ClosedInfluence += Influence;
			}
			else
			{
				OpenParamSum += Interpolate(Params, Proximity) * Influence;
				OpenInfluence += Influence;
			}
		}

		if (InfluenceSum <= 0.0f)
		{
			// One curve, sitting at the edge of its own blend, so the weighting cancelled it out.
			// It is still the answer: the blend tends to exactly this as everything else drops away,
			// which is what makes the handover continuous rather than a step down to the fallback.
			const FCurveProximity* const Nearest = FindNearestDirectional();
			if (!Nearest)
			{
				return Sample;
			}

			Sample.Weight = Interpolate(Weights, *Nearest);
			Sample.Param = Interpolate(Params, *Nearest);
			Sample.Length = Interpolate(Lengths, *Nearest);
			Sample.Direction = LayAgainstSurface(*Nearest).GetSafeNormal();
			Sample.bValid = true;

			return Sample;
		}

		const float InverseInfluence = 1.0f / InfluenceSum;
		Sample.Weight = WeightSum * InverseInfluence;
		Sample.Length = LengthSum * InverseInfluence;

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

		// The mean of unit tangents is as long as the curves agree: one where they all point the same
		// way, nothing where they cancel. So its length says how much the blend is worth believing.
		const FVector3f Mean = DirectionSum * InverseInfluence;
		const float Coherence = Mean.Size();

		// Normalized before flattening rather than after, so the two ways a direction can come to
		// nothing stay apart: curves that disagreed too much to average, and a direction that only
		// flattening removed. The first has to be decided another way, the second is already right.
		FVector3f Blended;
		if (Coherence >= Private::MinDirectionCoherence)
		{
			Blended = Mean / Coherence;
		}
		else
		{
			// Curves meeting head on, as they do in the space between two groups drawn flowing
			// different ways. Averaging them lands on whatever is left over once they have cancelled,
			// which is noise pointed anywhere, and normalizing it to full length hands that noise to
			// a strand. The nearest curve is an answer the artist drew, so take that instead.
			//
			// A step rather than a fade, because there is nothing to fade towards: below this the
			// mean has no direction left in it worth blending with.
			const FCurveProximity* const Nearest = FindNearestDirectional();
			Blended = Nearest ? LayAgainstSurface(*Nearest).GetSafeNormal() : FVector3f::ZeroVector;
		}

		if (Blended.IsNearlyZero())
		{
			// Nothing has a direction at all, which takes a curve whose points all sit on each other.
			// The pressure and arc length they agreed on still stand.
			return Sample;
		}

		// Already laid against the surface, curve by curve, on the way into the average.
		Sample.Direction = Blended;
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

		return Bounds.IsValid ? Bounds.ExpandBy(MaxReach) : FBox(FVector(-50.0), FVector(50.0));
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

	ParallelFor(NumSamples, [this, &Positions, &OutValues](int32 Index)
		{
			const UE::Dataflow::StrokeCurves::FCurveFieldSample FieldSample = Evaluator->SampleAt(Positions[Index]);

			switch (OutputType)
			{
			case EDataflowStrokeCurveFloatOutput::Weight:
				OutValues[Index] = FieldSample.Weight;
				break;

			case EDataflowStrokeCurveFloatOutput::Param:
				OutValues[Index] = FieldSample.Param;
				break;

			case EDataflowStrokeCurveFloatOutput::Length:
				OutValues[Index] = FieldSample.Length;
				break;
			}
		},
		UE::Dataflow::StrokeCurves::Private::GetCurveParallelForFlags(NumSamples));
}

FBox FDataflowStrokeCurveFloatSampler::GetRenderBounds() const
{
	return Evaluator ? Evaluator->GetRenderBounds() : FDataflowFloatSamplerBase::GetRenderBounds();
}
