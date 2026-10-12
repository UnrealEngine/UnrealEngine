// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoStroke.h"
#include "Algo/Reverse.h"
#include "CircleTypes.h"
#include "ConstrainedDelaunay2.h"
#include "Curve/PolygonIntersectionUtils.h"
#include "Curve/PolygonOffsetUtils.h"
#include "DoodleLog.h"
#include "IndexTypes.h"
#include "LineTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "Polygon2.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Distance under which disks are considered the same */
constexpr double DiskTolerance = 1e-3;

/** Returns the number of segments for a join arc with the given angle */
int32 GetJoinArcSegmentCount(float InAngle, float InRadius)
{
	return FMath::CeilToInt32(GetSemiCircleSegmentCount(InRadius) * InAngle * UE_INV_PI);
}

/** Normals the offset edges of each segment run along. A segment with no length inherits its nearest neighbor's. */
void ComputePolylineSegmentNormals(TArray<FVector2f>& OutNormals, TConstArrayView<FVector2f> InPoints)
{
	const int32 SegmentCount = InPoints.Num() - 1;

	OutNormals.Reset(SegmentCount);
	for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		const FVector2f Direction = (InPoints[SegmentIndex + 1] - InPoints[SegmentIndex]).GetSafeNormal();
		OutNormals.Add(FVector2f(-Direction.Y, Direction.X));
	}

	// A repeated point would otherwise leave a zero normal, and a join reading one sweeps a right angle out of nowhere
	for (int32 SegmentIndex = 1; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		if (OutNormals[SegmentIndex].IsNearlyZero())
		{
			OutNormals[SegmentIndex] = OutNormals[SegmentIndex - 1];
		}
	}
	for (int32 SegmentIndex = SegmentCount - 2; SegmentIndex >= 0; --SegmentIndex)
	{
		if (OutNormals[SegmentIndex].IsNearlyZero())
		{
			OutNormals[SegmentIndex] = OutNormals[SegmentIndex + 1];
		}
	}

	// Every point repeated leaves no direction to inherit, so fall back the way a single point stroke does
	if (SegmentCount > 0 && OutNormals[0].IsNearlyZero())
	{
		for (FVector2f& Normal : OutNormals)
		{
			Normal = FVector2f(0.f, 1.f);
		}
	}
}

/** Returns true if the two given disks are the same */
bool EqualsDisk(const Geometry::FCircle2d& InA, const Geometry::FCircle2d& InB)
{
	return InA.Center.Equals(InB.Center, DiskTolerance)
		&& FMath::IsNearlyEqual(InA.Radius, InB.Radius, DiskTolerance);
}

/** Determines whether the outer disk covers the whole inner disk completely */
bool ContainsDisk(const Geometry::FCircle2d& InOuter, const Geometry::FCircle2d& InInner)
{
	return FVector2d::Distance(InOuter.Center, InInner.Center) + InInner.Radius <= InOuter.Radius + DiskTolerance;
}

/** Gets the counter-clockwise angle from the source to the target vector in range [0, 2pi) */
double GetAngleCCW(const FVector2d& InSource, const FVector2d& InTarget)
{
	const double Angle = FMath::Atan2(InSource.X * InTarget.Y - InSource.Y * InTarget.X, InSource.Dot(InTarget));
	return Angle < 0.0 ? Angle + UE_DOUBLE_TWO_PI : Angle;
}

/** Arc segments per radian at the given radius, matching the round joins of PolygonsOffset */
double GetRoundStepsPerRadian(double InRadius)
{
	constexpr double StepsPerRadianMultiplier = 3.0;

	const double ArcTolerance = FMath::LogX(10.0, 2.0 + InRadius) * 0.25; // empirically derived
	const double StepAngle = 2.0 * FMath::Acos(FMath::Clamp(1.0 - ArcTolerance / InRadius, -1.0, 1.0));

	return FMath::Min(StepsPerRadianMultiplier / StepAngle, OffsetMaxStepsPerRadian);
}

/** Appends the points strictly inside the arc around the disk that sweeps counter-clockwise from the given direction */
void AppendArcInterior(TArray<FVector2d>& OutPath, const Geometry::FCircle2d& InDisk, const FVector2d& InFromDirection, double InSweep)
{
	const int32 SegmentCount = FMath::Max(1, FMath::CeilToInt32(InSweep * GetRoundStepsPerRadian(InDisk.Radius)));
	const double StepAngle = InSweep / SegmentCount;

	for (int32 SegmentIndex = 1; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		double Sin, Cos;
		FMath::SinCos(&Sin, &Cos, StepAngle * SegmentIndex);

		const FVector2d Direction(InFromDirection.X * Cos - InFromDirection.Y * Sin, InFromDirection.X * Sin + InFromDirection.Y * Cos);
		OutPath.Add(InDisk.Center + Direction * InDisk.Radius);
	}
}

/**
 * Gets the unit normals of the two lines tangent to both disks on either side, running from source to target.
 * The disks are required to not contain one another.
 */
void GetTangentNormals(const Geometry::FCircle2d& InSource, const Geometry::FCircle2d& InTarget, FVector2d& OutRight, FVector2d& OutLeft)
{
	const FVector2d Delta = InTarget.Center - InSource.Center;
	const double InvDistance = 1.0 / Delta.Length();

	const FVector2d Direction = Delta * InvDistance;
	const FVector2d Right(Direction.Y, -Direction.X);

	const double Sin = (InSource.Radius - InTarget.Radius) * InvDistance;
	const double Cos = FMath::Sqrt(FMath::Max(0.0, 1.0 - Sin * Sin));

	OutRight = Right * Cos + Direction * Sin;
	OutLeft = -Right * Cos + Direction * Sin;
}

/** Appends the right side of the outline around a disk, from the tangent arriving at it to the tangent leaving it */
void AppendSideJoin(TArray<FVector2d>& OutPath, const Geometry::FCircle2d& InDisk, const FVector2d& InArrivingRight, const FVector2d& InLeavingRight, const FVector2d& InLeavingLeft)
{
	constexpr double StraightTolerance = 1e-4;

	OutPath.Add(InDisk.Center + InArrivingRight * InDisk.Radius);

	// A turn direction test alone gets tapering reversals wrong
	const double Sweep = GetAngleCCW(InLeavingLeft, InLeavingRight) - GetAngleCCW(InLeavingLeft, InArrivingRight);
	if (Sweep > StraightTolerance)
	{
		AppendArcInterior(OutPath, InDisk, InArrivingRight, Sweep);
	}
	else if (Sweep < -StraightTolerance)
	{
		OutPath.Add(InDisk.Center);
	}

	OutPath.Add(InDisk.Center + InLeavingRight * InDisk.Radius);
}

/** Appends the right side of an open stroke from its first disk to its last, capping the last disk round to its left side */
void AppendOpenStrokeSide(TArray<FVector2d>& OutPath, TConstArrayView<Geometry::FCircle2d> InDisks)
{
	FVector2d ArrivingRight, ArrivingLeft;
	GetTangentNormals(InDisks[0], InDisks[1], ArrivingRight, ArrivingLeft);

	OutPath.Add(InDisks[0].Center + ArrivingRight * InDisks[0].Radius);

	for (int32 DiskIndex = 1; DiskIndex < InDisks.Num() - 1; ++DiskIndex)
	{
		FVector2d LeavingRight, LeavingLeft;
		GetTangentNormals(InDisks[DiskIndex], InDisks[DiskIndex + 1], LeavingRight, LeavingLeft);

		AppendSideJoin(OutPath, InDisks[DiskIndex], ArrivingRight, LeavingRight, LeavingLeft);

		ArrivingRight = LeavingRight;
		ArrivingLeft = LeavingLeft;
	}

	const Geometry::FCircle2d& LastDisk = InDisks.Last();

	OutPath.Add(LastDisk.Center + ArrivingRight * LastDisk.Radius);
	AppendArcInterior(OutPath, LastDisk, ArrivingRight, GetAngleCCW(ArrivingRight, ArrivingLeft));
}

/** Appends the ring on the right side of a closed stroke, joining its last disk back onto its first */
void AppendClosedStrokeSide(TArray<FVector2d>& OutPath, TConstArrayView<Geometry::FCircle2d> InDisks)
{
	const int32 DiskCount = InDisks.Num();

	FVector2d ClosingRight, ClosingLeft;
	GetTangentNormals(InDisks.Last(), InDisks[0], ClosingRight, ClosingLeft);

	FVector2d ArrivingRight = ClosingRight;
	for (int32 DiskIndex = 0; DiskIndex < DiskCount; ++DiskIndex)
	{
		// The last disk leaves along the segment closing the loop
		FVector2d LeavingRight = ClosingRight;
		FVector2d LeavingLeft = ClosingLeft;
		if (DiskIndex + 1 < DiskCount)
		{
			GetTangentNormals(InDisks[DiskIndex], InDisks[DiskIndex + 1], LeavingRight, LeavingLeft);
		}

		AppendSideJoin(OutPath, InDisks[DiskIndex], ArrivingRight, LeavingRight, LeavingLeft);
		ArrivingRight = LeavingRight;
	}
}

/** The disks of a stroke's points, in runs along which no disk contains its neighbor */
struct FStrokeRuns
{
	TArray<Geometry::FCircle2d> Disks;

	/** Index of the disk each run starts at */
	TArray<int32> RunStarts;

	/** Whether the whole loop is one run, its last disk joining its first */
	bool bUnbrokenLoop = false;

	int32 Num() const
	{
		return RunStarts.Num();
	}

	TConstArrayView<Geometry::FCircle2d> GetRunChecked(int32 InRunIndex) const
	{
		const int32 RunStart = RunStarts[InRunIndex];
		const int32 RunEnd = RunStarts.IsValidIndex(InRunIndex + 1)
			? RunStarts[InRunIndex + 1]
			: Disks.Num();

		return TConstArrayView<Geometry::FCircle2d>(Disks).Slice(RunStart, RunEnd - RunStart);
	}
};

/** Converts the points into runs of disks */
void GatherStrokeRuns(TConstArrayView<FVector2f> InPoints, double InBrushSize, TConstArrayView<float> InStrokeScales, bool bInClosedPath, FStrokeRuns& OutRuns)
{
	OutRuns.Disks.Reset(InPoints.Num() + 1);
	OutRuns.RunStarts.Reset();
	OutRuns.bUnbrokenLoop = false;

	bool bSplit = false;

	// A run of a single disk adds nothing if the disk before or after it covers it
	auto DropCoveredLastRun = [&OutRuns](bool bInCoveredByNext)
		{
			const int32 LastRunStart = OutRuns.RunStarts.IsEmpty() ? INDEX_NONE : OutRuns.RunStarts.Last();
			const bool bSingleDiskRun = LastRunStart != INDEX_NONE && LastRunStart == OutRuns.Disks.Num() - 1;
			if (bSingleDiskRun && (bInCoveredByNext || (LastRunStart > 0 && ContainsDisk(OutRuns.Disks[LastRunStart - 1], OutRuns.Disks.Last()))))
			{
				OutRuns.Disks.Pop(EAllowShrinking::No);
				OutRuns.RunStarts.Pop(EAllowShrinking::No);
			}
		};

	auto AddDisk =
		[&OutRuns, &bSplit, &DropCoveredLastRun](const Geometry::FCircle2d& InDisk)
		{
			if (!OutRuns.Disks.IsEmpty())
			{
				if (EqualsDisk(InDisk, OutRuns.Disks.Last()))
				{
					return;
				}

				const bool bInsidePrevious = ContainsDisk(OutRuns.Disks.Last(), InDisk);
				const bool bContainsPrevious = ContainsDisk(InDisk, OutRuns.Disks.Last());
				if (!bInsidePrevious && !bContainsPrevious)
				{
					OutRuns.Disks.Add(InDisk);
					return;
				}

				bSplit = true;
				DropCoveredLastRun(bContainsPrevious);
			}

			OutRuns.RunStarts.Add(OutRuns.Disks.Num());
			OutRuns.Disks.Add(InDisk);
		};

	for (int32 PointIndex = 0; PointIndex < InPoints.Num(); ++PointIndex)
	{
		AddDisk(Geometry::FCircle2d(FVector2d(InPoints[PointIndex]), InBrushSize * InStrokeScales[PointIndex] * 0.5));
	}

	if (bInClosedPath)
	{
		// The loop closes between the disks kept at either end, which can split it
		DropCoveredLastRun(/*bInCoveredByNext*/false);
		const Geometry::FCircle2d FirstDisk = OutRuns.Disks[0];
		AddDisk(FirstDisk);

		// An unsplit loop joins its last disk to its first, so drop the copy at the end
		if (!bSplit && OutRuns.Disks.Num() > 2)
		{
			OutRuns.Disks.Pop(EAllowShrinking::No);

			// Dropping the copy leaves a new closing pair to check
			if (ContainsDisk(OutRuns.Disks.Last(), OutRuns.Disks[0]) || ContainsDisk(OutRuns.Disks[0], OutRuns.Disks.Last()))
			{
				AddDisk(FirstDisk);
			}
			else
			{
				OutRuns.bUnbrokenLoop = OutRuns.Disks.Num() >= 3;
			}
		}
	}

	DropCoveredLastRun(/*bInCoveredByNext*/false);
}

/** Number of segments around a whole circle of the given radius */
int32 GetCircleSegmentCount(double InRadius)
{
	return FMath::Max(8, FMath::CeilToInt32(UE_DOUBLE_TWO_PI * GetRoundStepsPerRadian(InRadius)));
}

Geometry::FPolygon2d MakeDiskPolygon(const Geometry::FCircle2d& InDisk)
{
	Geometry::FPolygon2d Circle = Geometry::FPolygon2d::MakeCircle(InDisk.Radius, GetCircleSegmentCount(InDisk.Radius));
	Circle.Translate(InDisk.Center);
	return Circle;
}

void AddTriangleFan(const FGeometryBuilder& InBuilder, TConstArrayView<int32> InVertices)
{
	for (int32 Index = 1; Index + 1 < InVertices.Num(); ++Index)
	{
		InBuilder.AddTriangle(InVertices[0], InVertices[Index + 1], InVertices[Index]);
	}
}

/** Upper bound of what BuildVariableWidthPolylineGeometry builds for the given stroke scales */
FGeometrySize GetVariableWidthPolylineGeometrySize(double InBrushSize, TConstArrayView<float> InStrokeScales)
{
	FGeometrySize Size;
	Size.Bound = EGeometrySizeBound::UpperBound;

	// A join's arcs sweep at most its disk's full circle, plus the chord crossing. A run end or lone disk costs no more.
	const int32 PointCount = InStrokeScales.Num();
	int32 MaxCircleSegmentCount = 0;

	for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
	{
		const int32 CircleSegmentCount = GetCircleSegmentCount(InBrushSize * InStrokeScales[PointIndex] * 0.5);
		MaxCircleSegmentCount = FMath::Max(MaxCircleSegmentCount, CircleSegmentCount);

		if (PointIndex == 0 || PointIndex == PointCount - 1)
		{
			Size.VertexCount += CircleSegmentCount;
			Size.TriangleCount += CircleSegmentCount;
		}
		else
		{
			Size.VertexCount += CircleSegmentCount + 1;
			Size.TriangleCount += CircleSegmentCount + 2;
		}
	}

	// Each segment has its own four vertices
	const int32 SegmentCount = PointCount - 1;
	Size.VertexCount += SegmentCount * 4;
	Size.TriangleCount += SegmentCount * 2;

	// All disks but one can be inside another, leaving one circle
	Size.VertexCount = FMath::Max(Size.VertexCount, MaxCircleSegmentCount);
	Size.TriangleCount = FMath::Max(Size.TriangleCount, MaxCircleSegmentCount);
	return Size;
}

/** A corner of a segment's quad, on the disk at that end of the segment */
struct FJoinCorner
{
	int32 Vertex = INDEX_NONE;

	/** Direction from the disk's center to the corner */
	FVector2d Direction = FVector2d::ZeroVector;

	/** Whether the corner belongs to the leaving quad */
	bool bOnLeavingChord = false;
};

/** The corners of the two quads meeting at a join's disk */
struct FJoinCorners
{
	FJoinCorner ArrivingLeft;
	FJoinCorner ArrivingRight;
	FJoinCorner LeavingLeft;
	FJoinCorner LeavingRight;
};

/** An arc of a join's disk that neither quad covers, counter-clockwise between two corners */
struct FJoinArc
{
	const FJoinCorner* Start = nullptr;
	const FJoinCorner* End = nullptr;
	double Sweep = 0.0;
};

/** Arrays the preview reuses from one polygon to the next */
struct FPolygonScratch
{
	TArray<FVector2d> ArcPoints;
	TArray<int32> Vertices;
};

/** Adds the vertices strictly inside the arc around the disk to the polygon being built */
void AddArcInteriorVertices(const FGeometryBuilder& InBuilder, const Geometry::FCircle2d& InDisk, const FVector2d& InFromDirection, double InSweep, FPolygonScratch& InOutScratch)
{
	InOutScratch.ArcPoints.Reset();
	AppendArcInterior(InOutScratch.ArcPoints, InDisk, InFromDirection, InSweep);
	for (const FVector2d& ArcPoint : InOutScratch.ArcPoints)
	{
		InOutScratch.Vertices.Add(InBuilder.AddVertex(FVector2f(ArcPoint)));
	}
}

void BuildDiskGeometry(const FGeometryBuilder& InBuilder, const Geometry::FCircle2d& InDisk, FPolygonScratch& InOutScratch)
{
	const Geometry::FPolygon2d Disk = MakeDiskPolygon(InDisk);

	InOutScratch.Vertices.Reset();
	for (const FVector2d& DiskVertex : Disk.GetVertices())
	{
		InOutScratch.Vertices.Add(InBuilder.AddVertex(FVector2f(DiskVertex)));
	}
	AddTriangleFan(InBuilder, InOutScratch.Vertices);
}

/** Adds the cap at the end of a run, counter-clockwise between its quad's corners */
void BuildCapGeometry(const FGeometryBuilder& InBuilder, const Geometry::FCircle2d& InDisk, const FJoinCorner& InFrom, const FJoinCorner& InTo, FPolygonScratch& InOutScratch)
{
	InOutScratch.Vertices.Reset();
	InOutScratch.Vertices.Add(InFrom.Vertex);
	AddArcInteriorVertices(InBuilder, InDisk, InFrom.Direction, GetAngleCCW(InFrom.Direction, InTo.Direction), InOutScratch);
	InOutScratch.Vertices.Add(InTo.Vertex);
	AddTriangleFan(InBuilder, InOutScratch.Vertices);
}

/**
 * Fills what neither quad covers of a join's disk.
 * Counter-clockwise from the arriving right corner, that is up to two arcs, joined across the quads' end chords.
 */
void AddJoinFillGeometry(const FGeometryBuilder& InBuilder, const Geometry::FCircle2d& InDisk, const FJoinCorners& InCorners, FPolygonScratch& InOutScratch)
{
	const double ArrivingLeftAngle = GetAngleCCW(InCorners.ArrivingRight.Direction, InCorners.ArrivingLeft.Direction);
	const double LeavingRightAngle = GetAngleCCW(InCorners.ArrivingRight.Direction, InCorners.LeavingRight.Direction);
	const double LeavingLeftAngle = LeavingRightAngle + GetAngleCCW(InCorners.LeavingRight.Direction, InCorners.LeavingLeft.Direction);

	// The first gap ends at whichever quad comes first
	const bool bLeavingFirst = LeavingRightAngle < ArrivingLeftAngle;
	const double FirstEndAngle = bLeavingFirst ? LeavingRightAngle : ArrivingLeftAngle;
	const FJoinCorner& FirstEnd = bLeavingFirst ? InCorners.LeavingRight : InCorners.ArrivingLeft;

	FJoinArc UncoveredArcs[2];
	int32 UncoveredArcCount = 0;

	auto AddUncoveredArc =
		[&UncoveredArcs, &UncoveredArcCount](const FJoinCorner& InStart, double InStartAngle, const FJoinCorner& InEnd, double InEndAngle)
		{
			constexpr double StraightTolerance = 1e-4;
			if (InEndAngle - InStartAngle > StraightTolerance)
			{
				UncoveredArcs[UncoveredArcCount++] = FJoinArc{ .Start = &InStart, .End = &InEnd, .Sweep = InEndAngle - InStartAngle };
			}
		};

	if (LeavingLeftAngle <= UE_DOUBLE_TWO_PI)
	{
		AddUncoveredArc(InCorners.ArrivingRight, 0.0, FirstEnd, FirstEndAngle);
		if (LeavingLeftAngle < ArrivingLeftAngle)
		{
			AddUncoveredArc(InCorners.LeavingLeft, LeavingLeftAngle, InCorners.ArrivingLeft, ArrivingLeftAngle);
		}
	}
	else
	{
		// The leaving quad wraps around past the arriving quad's right corner
		AddUncoveredArc(InCorners.LeavingLeft, LeavingLeftAngle - UE_DOUBLE_TWO_PI, FirstEnd, FirstEndAngle);
	}

	if (UncoveredArcCount == 0)
	{
		return;
	}

	// Where two chords of the disk cross, or its center if they are parallel
	auto GetChordCrossing =
		[](const Geometry::FCircle2d& InDisk, const FVector2d& InFromA, const FVector2d& InToA, const FVector2d& InFromB, const FVector2d& InToB)->FVector2d
		{
			const Geometry::FLine2d ChordA = Geometry::FLine2d::FromPoints(InDisk.Center + InFromA * InDisk.Radius, InDisk.Center + InToA * InDisk.Radius);
			const Geometry::FLine2d ChordB = Geometry::FLine2d::FromPoints(InDisk.Center + InFromB * InDisk.Radius, InDisk.Center + InToB * InDisk.Radius);

			FVector2d Crossing;
			return ChordA.IntersectionPoint(ChordB, Crossing)
				? Crossing
				: InDisk.Center;
		};

	InOutScratch.Vertices.Reset();
	for (int32 ArcIndex = 0; ArcIndex < UncoveredArcCount; ++ArcIndex)
	{
		const FJoinArc& Arc = UncoveredArcs[ArcIndex];
		InOutScratch.Vertices.Add(Arc.Start->Vertex);
		AddArcInteriorVertices(InBuilder, InDisk, Arc.Start->Direction, Arc.Sweep, InOutScratch);
		InOutScratch.Vertices.Add(Arc.End->Vertex);

		// Switching chords passes through their crossing
		const FJoinArc& NextArc = UncoveredArcs[ArcIndex + 1 < UncoveredArcCount ? ArcIndex + 1 : 0];
		if (Arc.End->bOnLeavingChord != NextArc.Start->bOnLeavingChord)
		{
			const FVector2d ChordCrossing = GetChordCrossing(InDisk
				, InCorners.ArrivingLeft.Direction
				, InCorners.ArrivingRight.Direction
				, InCorners.LeavingLeft.Direction
				, InCorners.LeavingRight.Direction);

			InOutScratch.Vertices.Add(InBuilder.AddVertex(FVector2f(ChordCrossing)));
		}
	}

	AddTriangleFan(InBuilder, InOutScratch.Vertices);
}

/**
 * Builds the area OffsetVariableWidthPath outlines for an open path, as overlapping triangles.
 * A quad per segment, a fill per join and a cap per end.
 */
void BuildVariableWidthPolylineGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<FVector2f> InPoints, double InBrushSize, TConstArrayView<float> InStrokeScales)
{
	FStrokeRuns Runs;
	GatherStrokeRuns(InPoints, InBrushSize, InStrokeScales, /*bInClosedPath*/false, Runs);

	FPolygonScratch Scratch;
	TArray<FVector2d> RightNormals;
	TArray<FVector2d> LeftNormals;

	auto AddPoint = [&InBuilder](const FVector2d& InPoint)
		{
			return InBuilder.AddVertex(FVector2f(InPoint));
		};

	for (int32 RunIndex = 0; RunIndex < Runs.Num(); ++RunIndex)
	{
		const TConstArrayView<Geometry::FCircle2d> Disks = Runs.GetRunChecked(RunIndex);
		if (Disks.Num() == 1)
		{
			BuildDiskGeometry(InBuilder, Disks[0], Scratch);
			continue;
		}

		const int32 SegmentCount = Disks.Num() - 1;
		RightNormals.SetNum(SegmentCount);
		LeftNormals.SetNum(SegmentCount);

		// Keeps track of the first vertex index that got added to treat that as the relative index 0.
		int32 VertexOffset = INDEX_NONE;

		// A quad per segment, between its tangent points
		for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
		{
			const Geometry::FCircle2d& Start = Disks[SegmentIndex];
			const Geometry::FCircle2d& End = Disks[SegmentIndex + 1];

			FVector2d& Right = RightNormals[SegmentIndex];
			FVector2d& Left = LeftNormals[SegmentIndex];
			GetTangentNormals(Start, End, Right, Left);

			const int32 StartLeftVertex = AddPoint(Start.Center + Left * Start.Radius);
			AddPoint(Start.Center + Right * Start.Radius);
			AddPoint(End.Center + Left * End.Radius);
			AddPoint(End.Center + Right * End.Radius);

			if (VertexOffset == INDEX_NONE)
			{
				VertexOffset = StartLeftVertex;
			}
		}

		for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
		{
			const int32 StartLeftVertex  = VertexOffset + 4 * SegmentIndex;
			const int32 StartRightVertex = StartLeftVertex + 1;
			const int32 EndLeftVertex    = StartLeftVertex + 2;
			const int32 EndRightVertex   = StartLeftVertex + 3;

			InBuilder.AddTriangle(StartLeftVertex, EndLeftVertex, EndRightVertex);
			InBuilder.AddTriangle(StartLeftVertex, EndRightVertex, StartRightVertex);
		}

		for (int32 DiskIndex = 1; DiskIndex < SegmentCount; ++DiskIndex)
		{
			const int32 ArrivingLeftVertex = VertexOffset + 4 * (DiskIndex - 1) + 2;
			const int32 LeavingLeftVertex  = VertexOffset + 4 * DiskIndex;

			const FJoinCorners Corners
				{
					.ArrivingLeft  = { .Vertex = ArrivingLeftVertex,     .Direction = LeftNormals[DiskIndex - 1],  .bOnLeavingChord = false },
					.ArrivingRight = { .Vertex = ArrivingLeftVertex + 1, .Direction = RightNormals[DiskIndex - 1], .bOnLeavingChord = false },
					.LeavingLeft   = { .Vertex = LeavingLeftVertex,      .Direction = LeftNormals[DiskIndex],      .bOnLeavingChord = true },
					.LeavingRight  = { .Vertex = LeavingLeftVertex + 1,  .Direction = RightNormals[DiskIndex],     .bOnLeavingChord = true },
				};
			AddJoinFillGeometry(InBuilder, Disks[DiskIndex], Corners, Scratch);
		}

		const int32 LastEndLeftVertex = VertexOffset + 4 * (SegmentCount - 1) + 2;

		BuildCapGeometry(InBuilder, Disks[0],
			{
				.Vertex = VertexOffset,
				.Direction = LeftNormals[0]
			},
			{
				.Vertex = VertexOffset + 1,
				.Direction = RightNormals[0]
			}, Scratch);

		BuildCapGeometry(InBuilder, Disks.Last(),
			{
				.Vertex = LastEndLeftVertex + 1,
				.Direction = RightNormals.Last()
			},
			{
				.Vertex = LastEndLeftVertex,
				.Direction = LeftNormals.Last()
			}, Scratch);
	}
}

/**
 * Builds a geometry that 'thickens' the given points in a path.
 * @param InPoints the points forming the path to thicken
 * @param InThickness the amount of thickness to apply
 * @param bInClosedPath whether the points should be in a closed loop. If false, the open ends will have round end caps
 * @param OutPolygons the resulting polygons.
 * @return true if the offset succeeded.
 */
bool OffsetUniformWidthPath(TConstArrayView<FVector2f> InPoints, double InThickness, bool bInClosedPath, TArray<Geometry::FGeneralPolygon2d>& OutPolygons)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::OffsetUniformWidthPath);

	// The offset works in double precision
	TArray<FVector2d> PathVertices;
	PathVertices.Reserve(InPoints.Num());
	for (const FVector2f& Point : InPoints)
	{
		PathVertices.Add(FVector2d(Point));
	}

	OutPolygons.Reset(1);
	OutPolygons.Add(Geometry::FGeneralPolygon2d(Geometry::FPolygon2d(MoveTemp(PathVertices))));

	constexpr bool bCopyInputOnFailure = false;
	constexpr double MiterLimit = 0.0; // Unused, as the join type is not miter
	constexpr Geometry::EPolygonOffsetJoinType JoinType = Geometry::EPolygonOffsetJoinType::Round;

	const Geometry::EPolygonOffsetEndType EndType = bInClosedPath
		? Geometry::EPolygonOffsetEndType::Joined
		: Geometry::EPolygonOffsetEndType::Round;

	return Geometry::PolygonsOffset(InThickness, OutPolygons, OutPolygons, bCopyInputOnFailure, MiterLimit, JoinType, EndType, OffsetMaxStepsPerRadian);
}

/**
 * Builds the area a varying width stroke covers. The variable width counterpart of OffsetUniformWidthPath.
 * @param InPoints the points forming the path to thicken
 * @param InBrushSize the width of the stroke where its stroke scale is 1
 * @param InStrokeScales the brush size multiple at each point
 * @param bInClosedPath whether the points should be in a closed loop. If false, the open ends will have round end caps
 * @param OutPolygons the resulting polygons.
 * @return true if the offset succeeded.
 */
bool OffsetVariableWidthPath(TConstArrayView<FVector2f> InPoints, double InBrushSize, TConstArrayView<float> InStrokeScales, bool bInClosedPath, TArray<Geometry::FGeneralPolygon2d>& OutPolygons)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::OffsetVariableWidthPath);

	OutPolygons.Reset();
	if (InPoints.IsEmpty() || !ensure(InPoints.Num() == InStrokeScales.Num()))
	{
		return false;
	}

	FStrokeRuns Runs;
	GatherStrokeRuns(InPoints, InBrushSize, InStrokeScales, bInClosedPath, Runs);

	// All outlines wind the same way, so their union resolves the overlaps
	TArray<Geometry::FGeneralPolygon2d> Outlines;
	if (Runs.bUnbrokenLoop)
	{
		// One ring per side. The enclosed area becomes a hole.
		TArray<FVector2d> RightRing;
		AppendClosedStrokeSide(RightRing, Runs.Disks);

		Algo::Reverse(Runs.Disks);

		TArray<FVector2d> LeftRing;
		AppendClosedStrokeSide(LeftRing, Runs.Disks);

		Outlines.Add(Geometry::FGeneralPolygon2d(Geometry::FPolygon2d(MoveTemp(RightRing))));
		Outlines.Add(Geometry::FGeneralPolygon2d(Geometry::FPolygon2d(MoveTemp(LeftRing))));
	}
	else
	{
		TArray<Geometry::FCircle2d> ReversedRun;
		for (int32 RunIndex = 0; RunIndex < Runs.Num(); ++RunIndex)
		{
			const TConstArrayView<Geometry::FCircle2d> Run = Runs.GetRunChecked(RunIndex);
			if (Run.Num() == 1)
			{
				Outlines.Add(Geometry::FGeneralPolygon2d(MakeDiskPolygon(Run[0])));
				continue;
			}

			// Out along the right side, back along the left, capping each end on the way
			TArray<FVector2d> Outline;
			AppendOpenStrokeSide(Outline, Run);

			ReversedRun = TArray<Geometry::FCircle2d>(Run);
			Algo::Reverse(ReversedRun);
			AppendOpenStrokeSide(Outline, ReversedRun);

			Outlines.Add(Geometry::FGeneralPolygon2d(Geometry::FPolygon2d(MoveTemp(Outline))));
		}
	}

	constexpr bool bCopyInputOnFailure = false;
	return Geometry::PolygonsUnion(Outlines, OutPolygons, bCopyInputOnFailure);
}

/** Returns the uniform width of a polyline stroke, or unset if the stroke's width varies throughout. */
TOptional<float> TryGetUniformWidth(const FPolylineStyle& InStyle, int32 InPointCount)
{
	if (InStyle.StrokeScales.IsEmpty() || InStyle.StrokeScales.Num() != InPointCount)
	{
		return InStyle.BrushSize;
	}

	const bool bInvalidScale = InStyle.StrokeScales.ContainsByPredicate(
		[](float InStrokeScale)
		{
			return InStrokeScale <= 0.f || !FMath::IsFinite(InStrokeScale);
		});

	if (bInvalidScale)
	{
		return InStyle.BrushSize;
	}

	const float StrokeScale0 = InStyle.StrokeScales[0];

	const bool bUniformScale = !InStyle.StrokeScales.ContainsByPredicate(
		[StrokeScale0](float InStrokeScale)
		{
			return !FMath::IsNearlyEqual(StrokeScale0, InStrokeScale, UE_SMALL_NUMBER);
		});

	if (bUniformScale)
	{
		return InStyle.BrushSize * StrokeScale0;
	}

	return TOptional<float>();
}

} // Anonymous namespace
} // Private

int32 GetTriangulationTriangleCount(int32 InVertexCount)
{
	// A triangulation of V points has 2V - 2 - H triangles, where H is the number of those points on its convex hull,
	// which is at least 3. Only the subset of those triangles that lands inside the polygons is kept.
	return FMath::Max(0, 2 * InVertexCount - 5);
}

bool HasValidPath(TConstArrayView<FVector2f> InPoints)
{
	if (InPoints.IsEmpty())
	{
		return false;
	}

	const FVector2f FirstPoint = InPoints[0];
	for (const FVector2f& Point : InPoints.RightChop(1))
	{
		if (!FirstPoint.Equals(Point))
		{
			return true;
		}
	}
	return false;
}

bool OffsetPath(TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle, bool bInClosedPath, TArray<Geometry::FGeneralPolygon2d>& OutPolygons)
{
	const TOptional<float> UniformWidth = Private::TryGetUniformWidth(InStyle, InPoints.Num());

	return UniformWidth.IsSet()
		? Private::OffsetUniformWidthPath(InPoints, *UniformWidth, bInClosedPath, OutPolygons)
		: Private::OffsetVariableWidthPath(InPoints, InStyle.BrushSize, InStyle.StrokeScales, bInClosedPath, OutPolygons);
}

void AddPolygonsGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<Geometry::FGeneralPolygon2d> InPolygons, EVertexGroup InGroup, int32 InPrimitiveIndex, const TCHAR* InDebugName)
{
	if (InPolygons.IsEmpty())
	{
		return;
	}

	Geometry::FConstrainedDelaunay2d Delaunay;
	Delaunay.FillRule = Geometry::FConstrainedDelaunay2d::EFillRule::NonZero;
	for (const Geometry::FGeneralPolygon2d& Polygon : InPolygons)
	{
		Delaunay.AddWithIntersectionResolution(Polygon);
	}

	Delaunay.Triangulate();
	if (Delaunay.Triangles.IsEmpty())
	{
		UE_LOGF(LogDoodle, Verbose, "The %ls of the primitive at index %d was left undrawn as its polygons could not be triangulated", InDebugName, InPrimitiveIndex);
		return;
	}

	InBuilder.SetVertexGroup(InGroup);

	// Delaunay's fill rule drops every triangle outside the polygons,
	// so emitting the whole triangulation would leave unreferenced vertices, causing padding in the scene buffer.
	TArray<int32> VertexRemap;
	VertexRemap.Init(INDEX_NONE, Delaunay.Vertices.Num());

	auto MapVertex =
		[&InBuilder, &Delaunay, &VertexRemap](int32 InSourceIndex)->int32
		{
			int32& MappedIndex = VertexRemap[InSourceIndex];
			if (MappedIndex == INDEX_NONE)
			{
				MappedIndex = InBuilder.AddVertex(FVector2f(Delaunay.Vertices[InSourceIndex]));
			}
			return MappedIndex;
		};

	for (const Geometry::FIndex3i& Triangle : Delaunay.Triangles)
	{
		// Evaluation order is unspecified. Evaluate them as locals first.
		// https://en.cppreference.com/cpp/language/eval_order
		const int32 IndexA = MapVertex(Triangle.A);
		const int32 IndexB = MapVertex(Triangle.B);
		const int32 IndexC = MapVertex(Triangle.C);

		InBuilder.AddTriangle(IndexA, IndexB, IndexC);
	}
}

FGeometrySize GetPolylineGeometrySize(int32 InPointCount, const FPolylineStyle& InStyle)
{
	if (InPointCount <= 0 || InStyle.BrushSize <= 0.f)
	{
		return FGeometrySize();
	}

	const TOptional<float> UniformWidth = Private::TryGetUniformWidth(InStyle, InPointCount);
	if (!UniformWidth.IsSet())
	{
		return Private::GetVariableWidthPolylineGeometrySize(InStyle.BrushSize, InStyle.StrokeScales);
	}

	const float HalfWidth = *UniformWidth * 0.5f;

	FGeometrySize Size;

	// A single point has no segment to attach its two caps onto
	if (InPointCount == 1)
	{
		const FGeometrySize CapSize = GetRoundCapGeometrySize(HalfWidth);
		Size.VertexCount += CapSize.VertexCount * 2;
		Size.TriangleCount += CapSize.TriangleCount * 2;
		return Size;
	}

	const FGeometrySize CapSize = GetAttachedRoundCapGeometrySize(HalfWidth);
	Size.VertexCount += CapSize.VertexCount * 2;
	Size.TriangleCount += CapSize.TriangleCount * 2;

	const int32 SegmentCount    = InPointCount - 1;
	const int32 JoinCount       = InPointCount - 2; // every interior point joins two segments
	const int32 ArcSegmentCount = GetSemiCircleSegmentCount(HalfWidth);

	// Each segment carries its own normal, so it shares no vertices with its neighbors
	Size.VertexCount += SegmentCount * 4;
	Size.TriangleCount += SegmentCount * 2;

	// A join adds the arc's interior vertices, as the arc ends on the segments' own vertices and fans out of one of them.
	// It adds a triangle per arc segment, and one closing the wedge onto the outgoing segment.
	Size.VertexCount += JoinCount * (ArcSegmentCount - 1);
	Size.TriangleCount += JoinCount * (ArcSegmentCount + 1);

	// A join only spends the share of a half circle it sweeps, which the points alone do not say
	if (JoinCount > 0)
	{
		Size.Bound = EGeometrySizeBound::UpperBound;
	}

	return Size;
}

void BuildPolylineGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle)
{
	if (InPoints.IsEmpty() || InStyle.BrushSize <= 0.f)
	{
		return;
	}

	const TOptional<float> UniformWidth = Private::TryGetUniformWidth(InStyle, InPoints.Num());
	if (!UniformWidth.IsSet())
	{
		Private::BuildVariableWidthPolylineGeometry(InBuilder, InPoints, InStyle.BrushSize, InStyle.StrokeScales);
		return;
	}

	const float BrushHalfSize = *UniformWidth * 0.5f;

	// Single point is just two round caps joined together.
	if (InPoints.Num() == 1)
	{
		const FVector2f CapDirection = FVector2f(1.f, 0.f);
		BuildRoundCapGeometry(InBuilder, InPoints[0], CapDirection, BrushHalfSize);
		BuildRoundCapGeometry(InBuilder, InPoints[0], -CapDirection, BrushHalfSize);
		return;
	}

	const int32 SegmentCount = InPoints.Num() - 1;

	TArray<FVector2f> SegmentNormals;
	Private::ComputePolylineSegmentNormals(SegmentNormals, InPoints);

	// Keeps track of the first vertex index that got added to treat that as the relative index 0.
	int32 VertexOffset = INDEX_NONE;

	// Quad per segment
	for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		const FVector2f Start  = InPoints[SegmentIndex];
		const FVector2f End    = InPoints[SegmentIndex + 1];
		const FVector2f Offset = SegmentNormals[SegmentIndex] * BrushHalfSize;

		const int32 StartTopVertex = InBuilder.AddVertex(Start + Offset);
		InBuilder.AddVertex(Start - Offset);
		InBuilder.AddVertex(End + Offset);
		InBuilder.AddVertex(End - Offset);

		if (VertexOffset == INDEX_NONE)
		{
			VertexOffset = StartTopVertex;
		}
	}

	for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		const int32 StartTopVertex = VertexOffset + 4 * SegmentIndex;
		const int32 StartBotVertex = StartTopVertex + 1;
		const int32 EndTopVertex   = StartTopVertex + 2;
		const int32 EndBotVertex   = StartTopVertex + 3;

		InBuilder.AddTriangle(StartTopVertex, EndTopVertex, EndBotVertex);
		InBuilder.AddTriangle(StartTopVertex, EndBotVertex, StartBotVertex);
	}

	// Fill the wedge each turn opens on its outer side
	for (int32 JoinIndex = 1; JoinIndex < SegmentCount; ++JoinIndex)
	{
		const FVector2f Point = InPoints[JoinIndex];
		const FVector2f IncomingNormal = SegmentNormals[JoinIndex - 1];
		const FVector2f OutgoingNormal = SegmentNormals[JoinIndex];
		const float Angle = FMath::Acos(FMath::Clamp(FVector2f::DotProduct(IncomingNormal, OutgoingNormal), -1.f, 1.f));

		// A join that does not turn leaves the segments' own corners already touching, so it needs no wedge
		const int32 ArcSegmentCount = Private::GetJoinArcSegmentCount(Angle, BrushHalfSize);
		if (ArcSegmentCount <= 0)
		{
			continue;
		}

		const float Cross = FVector2f::CrossProduct(IncomingNormal, OutgoingNormal);
		const float TurnSign = FMath::IsNearlyZero(Cross) ? 1.f : FMath::Sign(Cross);

		const FVector2f OuterIncomingNormal = IncomingNormal * -TurnSign;
		const float SweepAngle = Angle * TurnSign;

		const int32 OuterVertexOffset = TurnSign < 0.f ? 0 : 1;
		const int32 IncomingEndVertex = VertexOffset + 4 * (JoinIndex - 1) + 2;
		const int32 OutgoingStartVertex = VertexOffset + 4 * JoinIndex;

		const int32 IncomingOuterVertex = IncomingEndVertex + OuterVertexOffset;
		const int32 OutgoingOuterVertex = OutgoingStartVertex + OuterVertexOffset;
		const int32 PivotVertex = IncomingEndVertex + (1 - OuterVertexOffset);

		int32 PreviousArcVertex = IncomingOuterVertex;
		for (int32 ArcSegmentIndex = 1; ArcSegmentIndex <= ArcSegmentCount; ++ArcSegmentIndex)
		{
			int32 CurrentArcVertex;
			if (ArcSegmentIndex == ArcSegmentCount)
			{
				CurrentArcVertex = OutgoingOuterVertex;
			}
			else
			{
				const float Theta = SweepAngle * (static_cast<float>(ArcSegmentIndex) / static_cast<float>(ArcSegmentCount));
				const float SinTheta = FMath::Sin(Theta);
				const float CosTheta = FMath::Cos(Theta);

				const FVector2f ArcDirection(
					OuterIncomingNormal.X * CosTheta - OuterIncomingNormal.Y * SinTheta,
					OuterIncomingNormal.X * SinTheta + OuterIncomingNormal.Y * CosTheta
				);
				CurrentArcVertex = InBuilder.AddVertex(Point + ArcDirection * BrushHalfSize);
			}

			// The arc sweeps with the turn, so mirror the order to wind the wedge like the quads
			if (TurnSign < 0.f)
			{
				InBuilder.AddTriangle(PivotVertex, PreviousArcVertex, CurrentArcVertex);
			}
			else
			{
				InBuilder.AddTriangle(PivotVertex, CurrentArcVertex, PreviousArcVertex);
			}

			PreviousArcVertex = CurrentArcVertex;
		}

		// Close the wedge onto the whole start edge of the outgoing segment, which the pivot lies ahead of
		InBuilder.AddTriangle(OutgoingStartVertex + 1, OutgoingStartVertex, PivotVertex);
	}

	// Add round cap on each end, attached onto the end edges of the first and last segments
	const int32 LastIndex = InPoints.Num() - 1;
	const FVector2f FirstNormal = SegmentNormals[0];
	const FVector2f LastNormal = SegmentNormals.Last();

	const int32 FirstStartTopVertex = VertexOffset;
	const int32 LastEndTopVertex    = VertexOffset + 4 * (SegmentCount - 1) + 2;

	BuildRoundCapGeometry(InBuilder, InPoints[0], FVector2f(-FirstNormal.Y, FirstNormal.X), BrushHalfSize
		, /*ArcStartVertex*/FirstStartTopVertex + 1
		, /*ArcEndVertex*/FirstStartTopVertex);

	BuildRoundCapGeometry(InBuilder, InPoints[LastIndex], FVector2f(LastNormal.Y, -LastNormal.X), BrushHalfSize
		, /*ArcStartVertex*/LastEndTopVertex
		, /*ArcEndVertex*/LastEndTopVertex + 1);
}

} // UE::Doodle
