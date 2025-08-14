// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PCGPolygon2DProcessingHelpers.h"

#include "PCGModule.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGPolygon2DData.h"
#include "Data/PCGSplineData.h"
#include "Metadata/PCGMetadata.h"

namespace PCGPolygon2DProcessingHelpers
{

void ForAllVertices(UE::Geometry::FGeneralPolygon2d& InPoly, TFunctionRef<bool(const FVector2D&, int /*VertexIndex*/, int /*SegmentIndex*/, int /*HoleIndex*/)> InFunc)
{
	bool bExit = false;
	int Offset = 0;

	auto ProcessPoly = [&InFunc, &Offset](const UE::Geometry::FPolygon2d& Poly, int HoleIndex) -> bool
	{
		const TArray<FVector2D>& Vertices = Poly.GetVertices();
		for (int VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
		{
			if (!InFunc(Vertices[VertexIndex], Offset + VertexIndex, VertexIndex, HoleIndex))
			{
				return false;
			}
		}

		Offset += Vertices.Num();
		return true;
	};

	if (!ProcessPoly(InPoly.GetOuter(), -1))
	{
		return;
	}

	int HoleIndex = 0;
	for (const UE::Geometry::FPolygon2d& Hole : InPoly.GetHoles())
	{
		if (!ProcessPoly(Hole, HoleIndex++))
		{
			return;
		}
	}
}

bool DistanceSquaredToPolygons(const FVector2D& InVertex,
	TArrayView<const UE::Geometry::FGeneralPolygon2d> InPolys,
	double Tolerance,
	int& OutPolyIndex,
	int& OutSegmentIndex,
	int& OutHoleIndex,
	double& OutT,
	double& OutMinDistance,
	double InitMinDistance)
{
	int MinPolyIndex = -1;
	int MinSegmentIndex = -1;
	int MinHoleIndex = -1;
	double MinT = 0.0;
	double MinDistance = InitMinDistance;

	for(int PolyIndex = 0; PolyIndex < InPolys.Num(); ++PolyIndex)
	{
		int HoleIndex = -1;
		int SegmentIndex = -1;
		double T = 0.0;
		const double Distance = InPolys[PolyIndex].DistanceSquared(InVertex, HoleIndex, SegmentIndex, T);
		if (Distance < MinDistance)
		{
			MinDistance = Distance;
			MinPolyIndex = PolyIndex;
			MinSegmentIndex = SegmentIndex;
			MinHoleIndex = HoleIndex;
			MinT = T;

			if (Distance < Tolerance)
			{
				break;
			}
		}
	}

	if (MinPolyIndex >= 0)
	{
		OutPolyIndex = MinPolyIndex;
		OutSegmentIndex = MinSegmentIndex;
		OutHoleIndex = MinHoleIndex;
		OutT = MinT;
		OutMinDistance = MinDistance;
	}

	return MinDistance < Tolerance;
}

// Matches the vertices from the Polys to either vertices or edges on the Primary/Secondary polygons.
TArray<PolygonVertexMapping> BuildVertexMapping(TArray<UE::Geometry::FGeneralPolygon2d>& Polys, TConstArrayView<UE::Geometry::FGeneralPolygon2d> PrimaryPolygons, TConstArrayView<UE::Geometry::FGeneralPolygon2d> SecondaryPolygons)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PCGPolygon2DProcessingHelpers::BuildVertexMapping);
	TArray<PolygonVertexMapping> VertexMappings;
	VertexMappings.SetNum(Polys.Num());

	for (int PolyIndex = 0; PolyIndex < Polys.Num(); ++PolyIndex)
	{
		UE::Geometry::FGeneralPolygon2d& Poly = Polys[PolyIndex];
		PolygonVertexMapping& PolyVertexMapping = VertexMappings[PolyIndex];

		ForAllVertices(Poly, [&PolyVertexMapping, &PrimaryPolygons, &SecondaryPolygons](const FVector2D& Vertex, int VertexIndex, int SegmentIndex, int HoleIndex)
		{
			check(VertexIndex == PolyVertexMapping.Num());
			VertexToSourcePolygonMapping& VertexMapping = PolyVertexMapping.Emplace_GetRef();

			double MinDistanceToPrimaryPolygons = DBL_MAX;
			int NearestPolyIndex = -1;
			double T = 0.0;

			// Test against primary polygons first
			bool bDone = DistanceSquaredToPolygons(Vertex, PrimaryPolygons, UE_SMALL_NUMBER, NearestPolyIndex, VertexMapping.SegmentIndex, VertexMapping.HoleIndex, T, MinDistanceToPrimaryPolygons, DBL_MAX);

			if (PrimaryPolygons.IsValidIndex(NearestPolyIndex))
			{
				VertexMapping.Poly = &PrimaryPolygons[NearestPolyIndex];
			}

			// Otherwise, test against secondary polygons
			if (!bDone)
			{
				double MinDistanceToSecondaryPolygons = DBL_MAX;
				NearestPolyIndex = -1;
				bDone = DistanceSquaredToPolygons(Vertex, SecondaryPolygons, UE_SMALL_NUMBER, NearestPolyIndex, VertexMapping.SegmentIndex, VertexMapping.HoleIndex, T, MinDistanceToSecondaryPolygons, MinDistanceToPrimaryPolygons);

				if (SecondaryPolygons.IsValidIndex(NearestPolyIndex))
				{
					VertexMapping.Poly = &SecondaryPolygons[NearestPolyIndex];
				}
			}

			// Temporarily, we'll want to ensure here, but if it happened, we might be fine with it, if the final distance is reasonable.
			if (ensure(VertexMapping.Poly))
			{
				VertexMapping.Ratio = VertexMapping.Poly->Segment(VertexMapping.SegmentIndex, VertexMapping.HoleIndex).ConvertToUnitRange(T);
				PCGPolygon2DData::GetStartEndVertexIndices(*VertexMapping.Poly, VertexMapping.SegmentIndex, VertexMapping.HoleIndex, VertexMapping.StartVertexIndex, VertexMapping.EndVertexIndex);
			}

			return true; // always process all vertices
		});
	}

	return VertexMappings;
}

void AddToPolyMetadataInfoMap(PolyToMetadataInfoMap& OutMap, const UE::Geometry::FGeneralPolygon2d& Poly, const UPCGMetadata* Metadata, const TArray<PCGMetadataEntryKey>& EntryKeys)
{
	OutMap.Add(&Poly, MetadataInfo(Metadata, &EntryKeys));
}

void AddToPolyMetadataInfoMap(PolyToMetadataInfoMap& OutMap, const TArray<UE::Geometry::FGeneralPolygon2d>& Polys, const TArray<const UPCGMetadata*>& Metadata, const TArray<TArray<PCGMetadataEntryKey>>& EntryKeys)
{
	check(Polys.Num() == Metadata.Num() && Polys.Num() == EntryKeys.Num());
	for (int i = 0; i < Polys.Num(); ++i)
	{
		OutMap.Add(&Polys[i], MetadataInfo(Metadata[i], &EntryKeys[i]));
	}
}

TArray<PCGMetadataEntryKey> ComputeEntryKeysAndInitializeAttributes(UPCGMetadata* OutMetadata, const PolygonVertexMapping& InVertexMapping, const PolyToMetadataInfoMap& InInfoMap)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PCGPolygon2DProcessingHelpers::ComputeEntryKeys);
	TArray<PCGMetadataEntryKey> EntryKeys;
	EntryKeys.Reserve(InVertexMapping.Num());

	TSet<const UPCGMetadata*> VisitedMetadata;

	for (int VertexIndex = 0; VertexIndex < InVertexMapping.Num(); ++VertexIndex)
	{
		const VertexToSourcePolygonMapping& VertexMapping = InVertexMapping[VertexIndex];
		PCGMetadataEntryKey& NewKey = EntryKeys.Add_GetRef(PCGInvalidEntryKey);

		const UE::Geometry::FGeneralPolygon2d* SourcePolygon = VertexMapping.Poly;
		if (!SourcePolygon)
		{
			continue;
		}

		const auto [SourceMetadata, SourceEntryKeys] = InInfoMap[SourcePolygon];

		// Propagate attributes from source metadata to out metadata
		if (!VisitedMetadata.Contains(SourceMetadata))
		{
			VisitedMetadata.Add(SourceMetadata);
			OutMetadata->AddAttributes(SourceMetadata);
		}

		if (SourceEntryKeys->IsEmpty())
		{
			continue;
		}

		OutMetadata->InitializeOnSet(NewKey);

		TStaticArray<TPair<PCGMetadataEntryKey, float>, 2> Coefficients;
		Coefficients[0] = { (*SourceEntryKeys)[VertexMapping.StartVertexIndex], 1.0f - VertexMapping.Ratio };
		Coefficients[1] = { (*SourceEntryKeys)[VertexMapping.EndVertexIndex], VertexMapping.Ratio };
		OutMetadata->ComputeWeightedAttribute(NewKey, Coefficients, SourceMetadata);
	}

	return EntryKeys;
}

TArray<PCGMetadataEntryKey> ComputeEntryKeysBySampling(const UPCGSpatialData* InputData, TConstArrayView<FVector> Positions, UPCGMetadata* OutMetadata)
{
	check(InputData);
	check(OutMetadata);

	TArray<PCGMetadataEntryKey> EntryKeys;
	EntryKeys.Reserve(Positions.Num());

	const FBox DefaultBox(FVector(-1, -1, -1), FVector(1, 1, 1));
	for (const FVector& Position : Positions)
	{
		FPCGPoint OutPoint;
		InputData->SamplePoint(FTransform(Position), DefaultBox, OutPoint, OutMetadata);
		EntryKeys.Add(OutPoint.MetadataEntry);
	}

	return EntryKeys;
}

TArray<PCGMetadataEntryKey> ComputeEntryKeysByNearestSegmentSampling(const UPCGSpatialData* InputData, double InSearchRadius, UE::Geometry::FGeneralPolygon2d& InPoly, const FTransform& InPolyTransform, UPCGMetadata* OutMetadata)
{
	check(InputData);
	check(OutMetadata);

	TArray<PCGMetadataEntryKey> EntryKeys;
	EntryKeys.Reserve(PCGPolygon2DData::PolygonVertexCount(InPoly));

	if (const UPCGSplineData* SplineData = Cast<UPCGSplineData>(InputData))
	{
		ForAllVertices(InPoly, [SplineData, &InPolyTransform, OutMetadata, &EntryKeys](const FVector2D& Vertex, int VertexIndex, int SegmentIndex, int HoleIndex)
		{
			FVector Position = InPolyTransform.TransformPosition(FVector(Vertex, 0.0));

			float InputKey = SplineData->SplineStruct.FindInputKeyClosestToWorldLocation(Position);

			PCGMetadataEntryKey& EntryKey = EntryKeys.Emplace_GetRef(PCGInvalidEntryKey);
			SplineData->WriteMetadataToEntry(InputKey, EntryKey, OutMetadata);

			return true; // always process all points
		});
	}
	else if (const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(InputData))
	{
		const PCGPointOctree::FPointOctree& Octree = PointData->GetPointOctree();
		const TConstPCGValueRange<FTransform> PointTransforms = PointData->GetConstTransformValueRange();
		const TConstPCGValueRange<PCGMetadataEntryKey> PointEntryKeys = PointData->GetConstMetadataEntryValueRange();
		const UPCGMetadata* SourceMetadata = PointData->ConstMetadata();

		ForAllVertices(InPoly, [&Octree, &PointTransforms, &PointEntryKeys, &InPolyTransform, OutMetadata, &EntryKeys, InSearchRadius, SourceMetadata](const FVector2D& Vertex, int VertexIndex, int SegmentIndex, int HoleIndex)
		{
			TArray<TPair<PCGMetadataEntryKey, float>> WeightedSourceEntries;
			FVector Position = InPolyTransform.TransformPosition(FVector(Vertex, 0.0));
			FBoxCenterAndExtent SearchBounds(Position, FVector(InSearchRadius, InSearchRadius, InSearchRadius));
			const double SqrSearchRadius = FMath::Square(InSearchRadius);

			Octree.FindElementsWithBoundsTest(SearchBounds, [&Position, &PointTransforms, &PointEntryKeys, &WeightedSourceEntries, SqrSearchRadius](const PCGPointOctree::FPointRef& PointRef)
			{
				const double SquaredDistance = FVector::DistSquared(Position, PointTransforms[PointRef.Index].GetLocation());
				if (SquaredDistance < SqrSearchRadius)
				{
					WeightedSourceEntries.Emplace(PointEntryKeys[PointRef.Index], 1.0f - (SquaredDistance / SqrSearchRadius));
				}
			});

			float TotalWeight = 0.0;
			for (TPair<PCGMetadataEntryKey, float>& WeightedEntry : WeightedSourceEntries)
			{
				TotalWeight += WeightedEntry.Value;
			}

			if (TotalWeight > 0)
			{
				for (TPair<PCGMetadataEntryKey, float>& WeightedEntry : WeightedSourceEntries)
				{
					WeightedEntry.Value /= TotalWeight;
				}
			}

			PCGMetadataEntryKey& EntryKey = EntryKeys.Emplace_GetRef(PCGInvalidEntryKey);
			OutMetadata->InitializeOnSet(EntryKey);
			OutMetadata->ComputeWeightedAttribute(EntryKey, WeightedSourceEntries, SourceMetadata);

			return true;
		});
	}
	else
	{
		UE_LOG(LogPCG, Error, TEXT("Unsupported type in PCGPolygon2DProcessingHelpers::ComputeEntryKeysByNearestSegmentSampling"));
	}

	return EntryKeys;
}

} // end namespace PCGPolygon2DProcessingHelpers