// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/PCGPolygon2DData.h"

#include "PCGContext.h"
#include "PCGCustomVersion.h"
#include "Data/PCGPointData.h"
#include "Data/PCGPointArrayData.h"

#include "SegmentTypes.h"
#include "Serialization/ArchiveCrc32.h"
#include "UObject/Package.h"

namespace PCGPolygon2DData
{
	// @todo_pcg : could suggest to move this to the polygon implementation
	void SerializePolygon(UE::Geometry::FGeneralPolygon2d& Polygon, FArchive& Archive)
	{
		if (Archive.IsLoading())
		{
			Polygon.ClearHoles();

			TArray<FVector2d> OuterVertices;
			Archive << OuterVertices;
			Polygon.SetOuter(UE::Geometry::FPolygon2d(MoveTemp(OuterVertices)));

			int32 NumHoles = 0;
			Archive << NumHoles;

			for (int HoleIndex = 0; HoleIndex < NumHoles; ++HoleIndex)
			{
				TArray<FVector2d> HoleVertices;
				Archive << HoleVertices;
				Polygon.AddHole(UE::Geometry::FPolygon2d(MoveTemp(HoleVertices)), /*bCheckContainment=*/false, /*bCheckOrientation=*/false);
			}
		}
		else
		{
			const UE::Geometry::FPolygon2d& Outer = Polygon.GetOuter();
			const TArray<FVector2d>& OuterVertices = Outer.GetVertices();
			Archive << const_cast<TArray<FVector2d>&>(OuterVertices);

			const TArray<UE::Geometry::FPolygon2d>& Holes = Polygon.GetHoles();
			int32 NumHoles = Holes.Num();
			Archive << NumHoles;

			for (const UE::Geometry::FPolygon2d& Hole : Holes)
			{
				const TArray<FVector2d>& HoleVertices = Hole.GetVertices();
				Archive << const_cast<TArray<FVector2d>&>(HoleVertices);
			}
		}
	}
}

void UPCGPolygon2DData::Serialize(FArchive& InArchive)
{
	Super::Serialize(InArchive);

	InArchive.UsingCustomVersion(FPCGCustomVersion::GUID);

	PCGPolygon2DData::SerializePolygon(Polygon, InArchive);
	InArchive << Transform;
}

void UPCGPolygon2DData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	// The code below has non-trivial cost...
	if (!bFullDataCrc)
	{
		// Fallback to UID
		AddUIDToCrc(Ar);
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGPolygon2DData::AddToCrc);

	FString ClassName = StaticClass()->GetPathName();
	Ar << ClassName;
	PCGPolygon2DData::SerializePolygon(const_cast<UE::Geometry::FGeneralPolygon2d&>(Polygon), Ar);
	Ar << const_cast<FTransform&>(Transform);

	if (Metadata)
	{
		Metadata->AddToCrc(Ar, bFullDataCrc);
	}
}

bool UPCGPolygon2DData::SamplePoint(const FTransform& InTransform, const FBox& InBounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const
{
	// Project point down to the 2d plane.
	const FTransform LocalSpaceTransform = InTransform.GetRelativeTransform(Transform);
	const FBox BoundsInLocalSpace = InBounds.TransformBy(LocalSpaceTransform);

	if(BoundsInLocalSpace.Min.Z > 0 || BoundsInLocalSpace.Max.Z < 0)
	{
		return false;
	}

	// @todo_pcg: Check if the bounds (as a polygon) overlap with the polygon.
	// Note that the polygon class has an overlap test, but not at the general polygon level
	// We'll test just the center until then.
	if (!Polygon.Contains(FVector2D(BoundsInLocalSpace.GetCenter())))
	{
		return false;
	}

	new(&OutPoint) FPCGPoint(InTransform, /*Density=*/1.0f, /*Seed=*/0);
	OutPoint.SetLocalBounds(InBounds);
	return true;
}

bool UPCGPolygon2DData::ProjectPoint(const FTransform& InTransform, const FBox& InBounds, const FPCGProjectionParams& InParams, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const
{
	// Project point down to the 2d plane.
	const FTransform LocalSpaceTransform = InTransform.GetRelativeTransform(Transform);
	const FBox BoundsInLocalSpace = InBounds.TransformBy(LocalSpaceTransform);

	// @todo_pcg: Check if the bounds (as a polygon) overlap with the polygon.
	// Note that the polygon class has an overlap test, but not at the general polygon level
	// We'll test just the center until then.
	const FVector Center = BoundsInLocalSpace.GetCenter();
	if (!Polygon.Contains(FVector2D(Center)))
	{
		return false;
	}

	new(&OutPoint) FPCGPoint(InTransform, /*Density=*/1.0f, /*Seed=*/0);

	if (InParams.bProjectPositions)
	{
		OutPoint.Transform.SetLocation(Transform.TransformPosition(FVector(Center.X, Center.Y, 0.0)));
	}

	if (InParams.bProjectRotations)
	{
		// Want to project the rotation so that the up vector aligns to the surface's up vector
		FQuat UpVectorRotation = FQuat::FindBetweenNormals(InTransform.GetRotation().GetUpVector(), Transform.GetRotation().GetUpVector());
		OutPoint.Transform.SetRotation(UpVectorRotation * InTransform.GetRotation());
	}

	// Implementation note - the polygon transform has always a unit scale, so there's nothing to project against.
	return true;
}

UPCGSpatialData* UPCGPolygon2DData::CopyInternal(FPCGContext* Context) const
{
	UPCGPolygon2DData* NewPolygonData = FPCGContext::NewObject_AnyThread<UPCGPolygon2DData>(Context);
	NewPolygonData->Polygon = Polygon;
	NewPolygonData->Transform = Transform;
	return NewPolygonData;
}

FBox UPCGPolygon2DData::GetBounds() const
{
	const UE::Geometry::TAxisAlignedBox2<double> Bounds2D = Polygon.Bounds();

	constexpr double FixedHalfHeight = 50.0;
	const FBox Bounds(FVector(Bounds2D.Min, -FixedHalfHeight), FVector(Bounds2D.Max, +FixedHalfHeight));
	return Bounds.TransformBy(Transform);
}

const UPCGPointData* UPCGPolygon2DData::CreatePointData(FPCGContext* Context) const
{
	return CastChecked<UPCGPointData>(CreateBasePointData(Context, UPCGPointData::StaticClass()), ECastCheckedType::NullAllowed);
}

const UPCGPointArrayData* UPCGPolygon2DData::CreatePointArrayData(FPCGContext* Context, const FBox& InBounds) const
{
	return CastChecked<UPCGPointArrayData>(CreateBasePointData(Context, UPCGPointArrayData::StaticClass()), ECastCheckedType::NullAllowed);
}

const UPCGBasePointData* UPCGPolygon2DData::CreateBasePointData(FPCGContext* Context, TSubclassOf<UPCGBasePointData> PointDataClass) const
{
	UPCGBasePointData* PointData = FPCGContext::NewObject_AnyThread<UPCGBasePointData>(Context, GetTransientPackage(), PointDataClass);

	FPCGInitializeFromDataParams InitializeFromDataParams(this);
	InitializeFromDataParams.bInheritSpatialData = false;

	PointData->InitializeFromDataWithParams(InitializeFromDataParams);

	// Allocate properties & points
	// @todo_pcg: add metadata entries if the vertices had entries
	const EPCGPointNativeProperties PropertiesToAllocate = EPCGPointNativeProperties::Transform;

	const int NumPoints = GetNumSegments();
	PointData->SetNumPoints(NumPoints);
	PointData->AllocateProperties(PropertiesToAllocate);

	FPCGPointValueRanges OutRanges(PointData, /*bAllocate=*/false);

	for (int PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
	{
		OutRanges.TransformRange[PointIndex] = GetTransformAtDistance(PointIndex, 0.0, /*bWorldSpace=*/true);
	}

	return PointData;
}

int UPCGPolygon2DData::GetNumSegments() const
{
	return SegmentCount;
}

double UPCGPolygon2DData::GetSegmentLength(int SegmentIndex) const
{
	if (SegmentIndex < 0 || SegmentIndex >= SegmentCount)
	{
		return 0.0;
	}

	// Implementation note - when we parse the polygon we build the transform such that the scale is always 1.
	const TPair<int, int> SegmentMapping = SegmentIndexToSegmentAndHoleIndices[SegmentIndex];
	return Polygon.Segment(SegmentMapping.Key, SegmentMapping.Value).Length();
}

FVector UPCGPolygon2DData::GetLocationAtAlpha(float Alpha) const
{
	return GetTransformAtAlpha(Alpha).GetLocation();
}

FTransform UPCGPolygon2DData::GetTransformAtAlpha(float InAlpha) const
{
	const double Alpha = FMath::Clamp(InAlpha, 0.0, 1.0 - UE_SMALL_NUMBER);

	// Note: alpha in splines is a value from 0 to 1, with each segment having the same relative value.
	const double SegmentKey = Alpha * SegmentCount;
	const int SegmentIndex = FMath::FloorToInt(SegmentKey);
	const double Ratio = FMath::Frac(SegmentKey);
	const TPair<int, int> SegmentMapping = SegmentIndexToSegmentAndHoleIndices[SegmentIndex];

	const FVector2D PointOnSegment = Polygon.Segment(SegmentMapping.Key, SegmentMapping.Value).PointBetween(Ratio);
	return Transform * FTransform(FVector(PointOnSegment, 0.0));
}

FTransform UPCGPolygon2DData::GetTransformAtDistance(int SegmentIndex, double Distance, bool bWorldSpace, FBox* OutBounds) const
{
	if (OutBounds)
	{
		*OutBounds = FBox::BuildAABB(FVector::ZeroVector, FVector::OneVector);
	}

	FTransform OutTransform;

	if (SegmentIndex < 0 || SegmentIndex >= SegmentCount)
	{
		return FTransform::Identity;
	}

	const TPair<int, int> SegmentMapping = SegmentIndexToSegmentAndHoleIndices[SegmentIndex];
	const UE::Geometry::FSegment2d Segment = Polygon.Segment(SegmentMapping.Key, SegmentMapping.Value);
	
	// @todo_pcg: should we normalize the distance by scale if the user is asking for world space coordinates?
	const FVector2D PointOnSegment = Segment.PointAt(Distance - Segment.Extent);

	OutTransform.SetLocation(FVector(PointOnSegment, 0.0));
	// @todo_pcg: check if Z sign has to be consequent with the polygon winding (likely)
	OutTransform.SetRotation(FRotationMatrix::MakeFromXZ(FVector(Segment.Direction, 0.0), FVector::UpVector).ToQuat()); // unclear z sign here, should depend on winding(?)
	OutTransform.SetScale3D(FVector::OneVector);

	if (bWorldSpace)
	{
		OutTransform = OutTransform * Transform;
	}

	return OutTransform;
}

float UPCGPolygon2DData::GetInputKeyAtDistance(int SegmentIndex, double Distance) const
{
	if (SegmentIndex < 0)
	{
		return 0;
	}
	else if (SegmentIndex >= SegmentCount)
	{
		return 1.0;
	}
	else
	{
		const TPair<int, int> SegmentMapping = SegmentIndexToSegmentAndHoleIndices[SegmentIndex];
		const UE::Geometry::FSegment2d Segment = Polygon.Segment(SegmentMapping.Key, SegmentMapping.Value);
		return (static_cast<double>(SegmentIndex) / SegmentCount) + (0.5 * Distance / Segment.Extent);
	}
}

double UPCGPolygon2DData::GetDistanceAtSegmentStart(int SegmentIndex) const
{
	SegmentIndex = FMath::Clamp(SegmentIndex, 0, SegmentCount);

	double Distance = 0;
	int CurrentSegmentIndex = 0;
	while (CurrentSegmentIndex < SegmentIndex && CurrentSegmentIndex < SegmentCount)
	{
		TPair<int, int> SegmentMapping = SegmentIndexToSegmentAndHoleIndices[CurrentSegmentIndex];
		UE::Geometry::FSegment2d Segment = Polygon.Segment(SegmentMapping.Key, SegmentMapping.Value);
		Distance += 2.0 * Segment.Extent;
		++CurrentSegmentIndex;
	}

	return Distance;
}

void UPCGPolygon2DData::SetPolygon(const UE::Geometry::FGeneralPolygon2d& InPolygon)
{
	Polygon = InPolygon;
	UpdateMappings();
}

void UPCGPolygon2DData::SetPolygon(UE::Geometry::FGeneralPolygon2d&& InPolygon)
{
	Polygon = MoveTemp(InPolygon);
	UpdateMappings();
}

void UPCGPolygon2DData::SetTransform(const FTransform& InTransform, bool bCheckWinding)
{
	bool bNeedsToReversePolygon = false;

	if (bCheckWinding)
	{
		bNeedsToReversePolygon = (FMath::Sign(InTransform.GetRotation().GetUpVector() | Transform.GetRotation().GetUpVector()) < 0);
	}

	Transform = InTransform;

	if (bNeedsToReversePolygon)
	{
		// @todo_pcg - check how that affects the polygon operations
		Polygon.Reverse();
	}
}

void UPCGPolygon2DData::UpdateMappings()
{
	SegmentIndexToSegmentAndHoleIndices.Reset();
	SegmentCount = 0;

	const UE::Geometry::FPolygon2d& Outer = Polygon.GetOuter();
	for (int VertexIndex = 0; VertexIndex < Outer.VertexCount(); ++VertexIndex)
	{
		SegmentIndexToSegmentAndHoleIndices.Add(SegmentCount++, TPair<int, int>(VertexIndex, -1));
	}

	const TArray<UE::Geometry::FPolygon2d>& Holes = Polygon.GetHoles();
	for (int HoleIndex = 0; HoleIndex < Holes.Num(); ++HoleIndex)
	{
		const UE::Geometry::FPolygon2d& Hole = Holes[HoleIndex];
		for (int VertexIndex = 0; VertexIndex < Hole.VertexCount(); ++VertexIndex)
		{
			SegmentIndexToSegmentAndHoleIndices.Add(SegmentCount++, TPair<int, int>(VertexIndex, HoleIndex));
		}
	}
}