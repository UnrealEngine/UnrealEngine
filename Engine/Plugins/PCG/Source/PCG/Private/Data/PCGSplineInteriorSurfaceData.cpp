// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Data/PCGSplineInteriorSurfaceData.h"

#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGPointData.h"
#include "Data/PCGSplineData.h"
#include "Elements/PCGSplineSampler.h"
#include "Utils/PCGLogErrors.h"

#include "Serialization/ArchiveCrc32.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSplineInteriorSurfaceData)

void UPCGSplineInteriorSurfaceData::Initialize(FPCGContext* Context, const UPCGSplineData* InSplineData, EPCGSplineInteriorSurfaceProjectionMethod InProjectionMethod)
{
	check(InSplineData);

	InitializeFromData(InSplineData);
	SplineStruct = InSplineData->SplineStruct;
	ProjectionMethod = InProjectionMethod;

	CacheData(Context);

	// Built here and not on the first query, so that a surface that could not be solved is reported on the node creating the data.
	GetSurface(Context);
}

void UPCGSplineInteriorSurfaceData::PostLoad()
{
	Super::PostLoad();
	CacheData(nullptr);
}

void UPCGSplineInteriorSurfaceData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (Metadata)
	{
		Metadata->AddToCrc(Ar, bFullDataCrc);
	}

	FString ClassName = StaticClass()->GetPathName();
	Ar << ClassName;

	Ar << SplineStruct;
	Ar << const_cast<EPCGSplineInteriorSurfaceProjectionMethod&>(ProjectionMethod);
}

bool UPCGSplineInteriorSurfaceData::SamplePoint(const FTransform& InTransform, const FBox& InBounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const
{
	if (!PointInsidePolygon(InTransform, InBounds))
	{
		return false;
	}

	const FVector InLocation = InTransform.GetLocation();

	// Project the sampled point onto the approximate spline surface.
	const FVector::FReal ProjectionHeight = GetSurface().GetHeight(InLocation);
	const FVector::FReal SampleMinHeight = InLocation.Z + InBounds.Min.Z;
	const FVector::FReal SampleMaxHeight = InLocation.Z + InBounds.Max.Z;

	// Discard if the sample point lies above/below the spline surface.
	if (SampleMinHeight > ProjectionHeight || SampleMaxHeight < ProjectionHeight)
	{
		return false;
	}

	new(&OutPoint) FPCGPoint(InTransform, /*Density=*/1.0f, /*Seed=*/0);
	OutPoint.SetLocalBounds(InBounds);

	return true;
}

bool UPCGSplineInteriorSurfaceData::ProjectPoint(const FTransform& InTransform, const FBox& InBounds, const FPCGProjectionParams& InParams, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const
{
	if (!PointInsidePolygon(InTransform, InBounds))
	{
		return false;
	}

	FTransform ProjectedTransform = InTransform;
	const FVector InLocation = InTransform.GetLocation();
	const FVector::FReal ProjectionHeight = (InParams.bProjectPositions || InParams.bProjectRotations) ? GetSurface().GetHeight(InLocation) : 0.0f;

	if (InParams.bProjectPositions)
	{
		// Project the sampled point onto the approximate spline surface.
		ProjectedTransform.SetLocation(FVector(InLocation.X, InLocation.Y, ProjectionHeight));
	}

	if (InParams.bProjectRotations)
	{
		// Project rotation by sampling the rotation of the nearest point on the spline.
		float OutDistanceSquared, OutSegment;
		const float NearestSplineKey = SplineStruct.GetSplinePointsPosition().FindNearest(FVector(InLocation.X, InLocation.Y, ProjectionHeight), OutDistanceSquared, OutSegment);
		ProjectedTransform.SetRotation(SplineStruct.GetQuaternionAtSplineInputKey(NearestSplineKey, ESplineCoordinateSpace::Local));
	}

	new(&OutPoint) FPCGPoint(ProjectedTransform, /*Density=*/1.0f, /*Seed=*/0);
	OutPoint.SetLocalBounds(InBounds);

	return true;
}

const UPCGPointData* UPCGSplineInteriorSurfaceData::CreatePointData(FPCGContext* Context) const
{
	return CastChecked<UPCGPointData>(CreateBasePointData(Context, UPCGPointData::StaticClass()));
}

const UPCGPointArrayData* UPCGSplineInteriorSurfaceData::CreatePointArrayData(FPCGContext* Context, const FBox& InBounds) const
{
	return CastChecked<UPCGPointArrayData>(CreateBasePointData(Context, UPCGPointArrayData::StaticClass()));
}

const UPCGBasePointData* UPCGSplineInteriorSurfaceData::CreateBasePointData(FPCGContext* Context, TSubclassOf<UPCGBasePointData> PointDataClass) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSplineData::CreatePointData);

	UPCGBasePointData* Data = FPCGContext::NewObject_AnyThread<UPCGBasePointData>(Context, GetTransientPackage(), PointDataClass);
	Data->InitializeFromData(this);

	FPCGSplineSamplerParams SamplerParams;
	SamplerParams.Dimension = EPCGSplineSamplingDimension::OnInterior;
	SamplerParams.bProjectOntoSurface = true;
	SamplerParams.InteriorSurfaceProjectionMethod = ProjectionMethod;

	UPCGSplineData* SplineData = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
	SplineData->Initialize(SplineStruct);

	// TODO: Ideally SampleInteriorData could just consume a UPCGSplineInteriorSurfaceData or FPCGSplineStruct, to avoid the extra copy on the spline struct.
	PCGSplineSamplerHelpers::SampleInteriorData(Context, SplineData, /*InBoundingShape=*/nullptr, /*InProjectionTarget=*/nullptr, /*InProjectionParams=*/{}, SamplerParams, Data);
	UE_LOGF(LogPCG, Verbose, "SplineInteriorSurface generated %d points.", Data->GetNumPoints());

	return Data;
}

UPCGSpatialData* UPCGSplineInteriorSurfaceData::CopyInternal(FPCGContext* Context) const
{
	UPCGSplineInteriorSurfaceData* NewData = FPCGContext::NewObject_AnyThread<UPCGSplineInteriorSurfaceData>(Context);

	CopyBaseSurfaceData(NewData);
	NewData->SplineStruct = SplineStruct;
	NewData->ProjectionMethod = ProjectionMethod;
	NewData->CachedBounds = CachedBounds;
	NewData->CachedSplinePoints = CachedSplinePoints;
	NewData->CachedPolygon2D = CachedPolygon2D;
	NewData->CachedPolygonBands = CachedPolygonBands;

	// A surface that is not built yet is left for the copy to build on its own first query.
	if (bCachedSurfaceIsBuilt)
	{
		NewData->CachedSurface = CachedSurface;
		NewData->bCachedSurfaceIsBuilt = true;
	}

#if WITH_EDITOR
	NewData->bNeedsToCache = false;
#endif

	return NewData;
}

void UPCGSplineInteriorSurfaceData::CacheData(FPCGContext* Context)
{
#if WITH_EDITOR
	bNeedsToCache = false;
#endif

	CachedBounds = SplineStruct.GetBounds();

	// Expand bounds by the radius of points, otherwise sections of the curve that are close
	// to the bounds will report an invalid density.
	FVector SplinePointsRadius = FVector::ZeroVector;
	const FInterpCurveVector& SplineScales = SplineStruct.GetSplinePointsScale();
	for (const FInterpCurvePoint<FVector>& SplineScale : SplineScales.Points)
	{
		SplinePointsRadius = FVector::Max(SplinePointsRadius, SplineScale.OutVal.GetAbs());
	}

	CachedBounds = CachedBounds.ExpandBy(SplinePointsRadius, SplinePointsRadius);
	CachedBounds = CachedBounds.TransformBy(SplineStruct.Transform);

	FPCGSplineSamplerParams SamplerParams;
	SamplerParams.Mode = EPCGSplineSamplingMode::Subdivision;
	SamplerParams.SubdivisionsPerSegment = 5;

	UPCGBasePointData* PointData = FPCGContext::NewPointData_AnyThread(Context);
	UPCGSplineData* SplineData = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
	SplineData->Initialize(SplineStruct);

	// TODO: Ideally SampleLineData could just consume a UPCGSplineInteriorSurfaceData or FPCGSplineStruct, to avoid the extra copy on the spline struct.
	// TODO: It might be preferable to directly sample the spline than use the spline sampler, since it does a lot of work we don't care about.
	PCGSplineSamplerHelpers::SampleLineData(Context, SplineData, /*InBoundingShape=*/nullptr, /*InProjectionTarget=*/nullptr, /*InProjectionParams=*/{}, SamplerParams, PointData);

	// Cache the points which describe the polygon of our spline.
	const TConstPCGValueRange<FTransform> TransformRange = PointData->GetConstTransformValueRange();
	
	TArray<FVector2D> SplinePoints2D;
	SplinePoints2D.Reserve(TransformRange.Num());
	CachedSplinePoints.Reserve(TransformRange.Num());
	
	for (const FTransform& PointTransform : TransformRange)
	{
		CachedSplinePoints.Add(PointTransform.GetLocation());
		SplinePoints2D.Add(FVector2D(PointTransform.GetLocation()));
	}

	CachedPolygon2D = UE::Geometry::FPolygon2d(MoveTemp(SplinePoints2D));
	if (CachedPolygon2D.IsClockwise())
	{
		CachedPolygon2D.Reverse();
	}

	// Group the edges of the polygon by the horizontal bands they overlap.
	const TArray<FVector2D>& Vertices = CachedPolygon2D.GetVertices();
	const int32 NumVertices = Vertices.Num();
	CachedPolygonBands = FPolygonBands();

	if (NumVertices >= 3)
	{
		double MinY = Vertices[0].Y;
		double MaxY = Vertices[0].Y;
		double SumHeights = 0.0;
		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			MinY = FMath::Min(MinY, Vertices[VertexIndex].Y);
			MaxY = FMath::Max(MaxY, Vertices[VertexIndex].Y);
			SumHeights += FMath::Abs(Vertices[VertexIndex].Y - Vertices[(VertexIndex + NumVertices - 1) % NumVertices].Y);
		}

		// As many bands as edges for a convex polygon, which goes up and down once. Fewer when the polygon goes up and down many times,
		// so that the bands list about twice as many edges as there are in total, however tall the edges are.
		const int32 NumBands = (SumHeights > 0.0) ? FMath::Clamp(FMath::FloorToInt32(2.0 * NumVertices * (MaxY - MinY) / SumHeights), 1, NumVertices) : 1;
		CachedPolygonBands.MinY = MinY;
		CachedPolygonBands.InvBandSize = (MaxY > MinY) ? (NumBands / (MaxY - MinY)) : 0.0;

		// The band of a height must be computed the same way here and when testing a location, so that an edge is always in the bands of the heights it spans.
		auto GetBand = [this, NumBands](double Y)
		{
			return FMath::Clamp(FMath::FloorToInt32((Y - CachedPolygonBands.MinY) * CachedPolygonBands.InvBandSize), 0, NumBands - 1);
		};

		CachedPolygonBands.Offsets.SetNumZeroed(NumBands + 1);
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				const double StartY = Vertices[(VertexIndex + NumVertices - 1) % NumVertices].Y;
				const double EndY = Vertices[VertexIndex].Y;
				for (int32 Band = GetBand(FMath::Min(StartY, EndY)); Band <= GetBand(FMath::Max(StartY, EndY)); ++Band)
				{
					if (Pass == 0)
					{
						++CachedPolygonBands.Offsets[Band + 1];
					}
					else
					{
						CachedPolygonBands.Edges[CachedPolygonBands.Offsets[Band]++] = VertexIndex;
					}
				}
			}

			if (Pass == 0)
			{
				// Count of every band to the start of every band.
				for (int32 Band = 0; Band < NumBands; ++Band)
				{
					CachedPolygonBands.Offsets[Band + 1] += CachedPolygonBands.Offsets[Band];
				}

				CachedPolygonBands.Edges.SetNumUninitialized(CachedPolygonBands.Offsets[NumBands]);
			}
			else
			{
				// Filling the bands moved every start to the start of the next band. Move them back.
				for (int32 Band = NumBands; Band > 0; --Band)
				{
					CachedPolygonBands.Offsets[Band] = CachedPolygonBands.Offsets[Band - 1];
				}

				CachedPolygonBands.Offsets[0] = 0;
			}
		}
	}
}

const FPCGSplineInteriorSurface& UPCGSplineInteriorSurfaceData::GetSurface(const FPCGContext* Context) const
{
	if (!bCachedSurfaceIsBuilt)
	{
		BuildSurface(Context);
	}

	return CachedSurface;
}

void UPCGSplineInteriorSurfaceData::BuildSurface(const FPCGContext* Context) const
{
	bool bMethodChanged = false;

	{
		PCG::TScopeLock Lock(CachedSurfaceLock);
		if (!bCachedSurfaceIsBuilt)
		{
			CachedSurface.Initialize(CachedSplinePoints, ProjectionMethod);
			bMethodChanged = (CachedSurface.GetMethod() != ProjectionMethod);
			bCachedSurfaceIsBuilt = true;
		}
	}

	if (bMethodChanged)
	{
		FText Message = NSLOCTEXT("PCGSplineInteriorSurfaceData", "MinimalSurfaceNotSolved", "The minimal surface of the spline interior could not be solved, mean value coordinates are used instead. This happens when the spline is close to vertical in places, or too thin.");

		// Without a context the warning is not shown on a node, as when loaded data is queried outside of a graph. Name the data so that its spline can be found.
		if (!Context && !FPCGContext::GetContextForThread())
		{
			Message = FText::Format(NSLOCTEXT("PCGSplineInteriorSurfaceData", "MinimalSurfaceNotSolvedOnData", "{0} Data: {1}"), Message, FText::FromString(GetPathName()));
		}

		PCGLog::LogWarningOnGraph(Message, Context);
	}
}

bool UPCGSplineInteriorSurfaceData::PointInsidePolygon(const FTransform& InTransform, const FBox& InBounds) const
{
#if WITH_EDITOR
	check(!bNeedsToCache);
#endif

	FBox TransformedBounds;
	if (InTransform.IsRotationNormalized())
	{
		TransformedBounds = InBounds.TransformBy(InTransform);
	}
	else
	{
		FTransform TranslationAndScale = InTransform;
		TranslationAndScale.SetRotation(FQuat::Identity);
		TransformedBounds = InBounds.TransformBy(TranslationAndScale);
	}

	// Test point bounds against the spline bounds.
	if (CachedBounds.ComputeSquaredDistanceToBox(TransformedBounds) > 0.0)
	{
		return false;
	}

	const FVector PointLocation = InTransform.GetLocation();

	// Test sample location against spline interior.
	// TODO: This could also consume a transform + bounds to accept rotated bounds that overlap the polygon.
	// This is the winding test of FPolygon2d::Contains, on the edges of the band of the location only. No other edge can cross the horizontal line of the location.
	const int32 NumBands = CachedPolygonBands.Offsets.Num() - 1;
	if (NumBands < 1)
	{
		return false;
	}

	const TArray<FVector2D>& Vertices = CachedPolygon2D.GetVertices();
	const int32 NumVertices = Vertices.Num();
	const FVector2D QueryPoint(PointLocation);
	const int32 Band = FMath::Clamp(FMath::FloorToInt32((QueryPoint.Y - CachedPolygonBands.MinY) * CachedPolygonBands.InvBandSize), 0, NumBands - 1);

	int32 WindingNumber = 0;
	for (int32 EdgeIndex = CachedPolygonBands.Offsets[Band]; EdgeIndex < CachedPolygonBands.Offsets[Band + 1]; ++EdgeIndex)
	{
		const int32 VertexIndex = CachedPolygonBands.Edges[EdgeIndex];
		const FVector2D& Start = Vertices[(VertexIndex + NumVertices - 1) % NumVertices];
		const FVector2D& End = Vertices[VertexIndex];

		if (Start.Y <= QueryPoint.Y)
		{
			if (End.Y > QueryPoint.Y && UE::Geometry::Orient(Start, End, QueryPoint) > 0)
			{
				++WindingNumber;
			}
		}
		else if (End.Y <= QueryPoint.Y && UE::Geometry::Orient(Start, End, QueryPoint) < 0)
		{
			--WindingNumber;
		}
	}

	return WindingNumber != 0;
}
