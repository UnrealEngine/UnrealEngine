// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVImporter_StaticMesh.h"

#include "Helpers/PVImportHelpers.h"
#include "Helpers/PVDynamicMeshHelpers.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

#include "Engine/StaticMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/MeshNormals.h"
#include "ConversionUtils/SceneComponentToDynamicMesh.h"
#include "Selections/MeshConnectedComponents.h"

namespace PV::StaticMeshImport
{
using FBooleanVertexAttribute = PV::ImportHelper::FBooleanVertexAttribute;
using FIntVertexAttribute = PV::ImportHelper::FIntVertexAttribute;
using FFloatVertexAttribute = PV::ImportHelper::FFloatVertexAttribute;

using FIndex2i = UE::Geometry::FIndex2i;
using FIndex3i = UE::Geometry::FIndex3i;
using FDynamicMesh3 = UE::Geometry::FDynamicMesh3;
using FAxisAlignedBox3d = UE::Geometry::FAxisAlignedBox3d;
using FDynamicMeshAABBTree3 = UE::Geometry::FDynamicMeshAABBTree3;
using FMeshConnectedComponents = UE::Geometry::FMeshConnectedComponents;
using FDynamicMeshQueries3 = UE::Geometry::TMeshQueries<FDynamicMesh3>;
using FDistPoint3Triangle3d = UE::Geometry::FDistPoint3Triangle3d;

const static PV::TDynamicMeshVertexAttributeDefinition<bool> FillerVertexAttributeDefinition(TEXT("FillerVertex"));
const static PV::TDynamicMeshVertexAttributeDefinition<int32> FuseToAttributeDefinition(TEXT("FuseTo"));

static FVector GenerateFillerVertex(const FVector& Pos1, const FVector& Pos2)
{
	// Since we don't have edges for the DynamicMesh we add a new vertex at the center (offset by 0.1mm) whenever we need to represent a line
	return ((Pos1 + Pos2) * 0.5)  + (Pos1 - Pos2).GetSafeNormal().Cross(FVector::ForwardVector).Cross(FVector::UpVector)/* * 0.01*/;
}

static void RemoveUnusedVertices(FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(OrphanRemoval);

	DynamicMesh.RemoveUnusedVertices();
	DynamicMesh.CompactInPlace();
}

static bool FilterTrianglesUsingMaterials(FDynamicMesh3& DynamicMesh, const UStaticMesh* StaticMesh, const TArray<FName>& MaterialsToKeep)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(KeepMaterial);

	TSet<int32> MaterialIDs;
	MaterialIDs.Reserve(MaterialsToKeep.Num());

	for (FName MaterialName : MaterialsToKeep)
	{
		const int32 MaterialIndexToKeep = StaticMesh->GetMaterialIndex(MaterialName);
		if (MaterialIndexToKeep != INDEX_NONE)
		{
			MaterialIDs.Add(MaterialIndexToKeep);
		}
	}

	if (MaterialIDs.Num() == 0)
	{
		return false;
	}

	UE::Geometry::FDynamicMeshAttributeSet* MeshAttributeSet = DynamicMesh.Attributes();
	UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDAttribute = MeshAttributeSet ? MeshAttributeSet->GetMaterialID() : nullptr;
		
	if (!MaterialIDAttribute)
	{
		return false;
	}

	for (int32 TriangleID : DynamicMesh.TriangleIndicesItr())
	{
		const int32 MaterialID = MaterialIDAttribute->GetValue(TriangleID);
		if (!MaterialIDs.Contains(MaterialID))
		{
			DynamicMesh.RemoveTriangle(TriangleID);
		}
	}

	RemoveUnusedVertices(DynamicMesh);

	return true;
}

static void ComputeNormals(FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ComputeNormals);

	if (!DynamicMesh.HasVertexNormals())
	{
		DynamicMesh.EnableVertexNormals(FVector3f::UnitX());
	}

	if (DynamicMesh.Attributes() && DynamicMesh.Attributes()->NumNormalLayers() > 0)
	{
		UE::Geometry::FDynamicMeshNormalOverlay* Overlay = DynamicMesh.Attributes()->GetNormalLayer(0);
		for (int32 EID : Overlay->ElementIndicesItr())
		{
			int32 ParentVID = Overlay->GetParentVertex(EID);
			if (ParentVID != INDEX_NONE)
			{
				DynamicMesh.SetVertexNormal(ParentVID, Overlay->GetElement(EID));
			}
		}
	}
	else
	{
		UE::Geometry::FMeshNormals::QuickComputeVertexNormals(DynamicMesh);
	}
}

static void ComputeVerticesCenterAndRadius_Internal_V1(
	FDynamicMesh3& DynamicMesh, 
	const TArray<int32>& TriangleIds,
	FFloatVertexAttribute& VertexScaleAttribute
)
{	
	// This function tries to find the center point of the branch/trunk for each vertex, it then moves the vertex to said center point and stores the
	// branch radius in the VertexScale attribute
	//
	// The algorithm will perform a sphere overlap with a radius of 50cm, at 50cm behind the vertex normal. If it overlaps a vertex it will try to move the
	// center point to lay between the current vertex, and the found vertex. It then performs another overlap, and repeats the process until it no longer overlaps any vertices.
	// Once an opposing vertex has been found, an extra check is performed to make sure the normal of the closest triangle is facing away from the center point.
	
	const TArray<int32> ComponentVertexIndices = PV::DynamicMeshHelper::GetUniqueVertexIndices(DynamicMesh, TriangleIds);

	FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
	DynamicMeshAABBTree.Build(TriangleIds);

	const static auto ComputeRadius = [](const FVector& Point, const FVector& Normal, const FVector& QueryPosition)->double
	{
		// Compute radius of the ball that touches points p and q and whose center falls on the normal n from p
		const FVector Delta = Point - QueryPosition;
		const double Dist = Delta.Size();
		const double CosTheta = Dist > 0 ? Normal.Dot(Delta) / Dist : 0;
		return CosTheta > 0 ? Dist / (2 * CosTheta) : 0;
	};

	double NearestDistSqr = 0.f;

	TArray<FVector> NewVertexPositions;
	NewVertexPositions.SetNum(ComponentVertexIndices.Num());

	TArray<float> Scales;
	Scales.SetNum(ComponentVertexIndices.Num());

	for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
	{
		const int32 VertexIndex = ComponentVertexIndices[i];
		const FVector& VertexPosition = DynamicMesh.GetVertex(VertexIndex);
		const FVector VertexNormal = FVector(DynamicMesh.GetVertexNormal(VertexIndex));

		NewVertexPositions[i] = VertexPosition;
		Scales[i] = 0.5;

		float Radius = 50; // 50cm
		int32 OldPoint = INDEX_NONE;
		FVector SphereCenter = VertexPosition - (FVector(VertexNormal) * Radius);
			
		int32 NearPoint = DynamicMeshAABBTree.FindNearestVertex(SphereCenter, NearestDistSqr, Radius);
		while (NearPoint != INDEX_NONE)
		{
			// Get the position of the nearest point of the previous near point.
			const FVector point_position = DynamicMesh.GetVertex(NearPoint);

			// Computes the radius of a sphere that would fit spherically between these two positions
			const float NewRadius = ComputeRadius(VertexPosition, VertexNormal, point_position);

			Radius = FMath::Min(Radius, FMath::Max(NewRadius, 0));
			// Sets the center of the lookup shere to be at the positions of the orignal position, minus the offset of the new found radius
			SphereCenter = VertexPosition - VertexNormal * Radius;

			// Stores the current near point as the old point for comparison
			OldPoint = NearPoint;
			NearPoint = DynamicMeshAABBTree.FindNearestVertex(SphereCenter, NearestDistSqr, Radius);

			if (NearPoint == VertexIndex || OldPoint == NearPoint)
			{ 
				break; 
			}
		}

		const int32 NearTriID = DynamicMeshAABBTree.FindNearestTriangle(SphereCenter, NearestDistSqr);
		if (NearTriID == INDEX_NONE)
		{
			continue;
		}

		const FDistPoint3Triangle3d Query = FDynamicMeshQueries3::TriangleDistance(DynamicMesh, NearTriID, SphereCenter);
		const FVector& ClosestTrianglePoint = Query.ClosestTrianglePoint;
		const FVector ClosestTrianglePointNormal = DynamicMesh.GetTriBaryNormal(NearTriID, Query.TriangleBaryCoords[0], Query.TriangleBaryCoords[1], Query.TriangleBaryCoords[2]);

		const FVector CenterDir = (SphereCenter - ClosestTrianglePoint).GetSafeNormal();
		const double CenterDot = ClosestTrianglePointNormal.Dot(CenterDir);
		if (CenterDot > 0) 
		{
			continue; 
		}

		Scales[i] = FMath::Max(Radius, 0.01);
		NewVertexPositions[i] = SphereCenter;
	}

	for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
	{
		const int32 VertexIndex = ComponentVertexIndices[i];
		DynamicMesh.SetVertex(VertexIndex, NewVertexPositions[i]);
		VertexScaleAttribute.SetValue(VertexIndex, Scales[i]);
	}
}

static void ComputeVerticesCenterAndRadius_Internal_V2(
	FDynamicMesh3& DynamicMesh, 
	const TArray<int32>& TriangleIds,
	FFloatVertexAttribute& VertexScaleAttribute
)
{
	// This is a second attempt at creating an algorithm that can walk along each vertex on a tree mesh and find the corresponding center point and
	// radius of the branch at the point of the vertex.
	//
	// This algorithm will iterate the vertices and perform a ray-cast in the opposite direction of the vertex normal.
	// If it hits another triangle then it will check whether the normal of said triangle is opposing to the current vertex (e.g. the dot of the
	// vertex normal and the triangle normal is < -0.5). If the ray-cast fails to find a triangle with an opposing normal, then a second algorithm
	// is employed to try and find an opposing vertex. This second algorithm finds the closest vertex to a position 100cm from the vertex in the
	// opposite direction of the vertex normal, it then checks if the normal of this vertex is opposing. If this check fails, then it moves the
	// query point closer and repeats the check. This is repeated 3 times before the algorithm gives up and the vertex is left with a scale if 0 which
	// indicates that at radius/center point was not found.

	// Issues with this algorithm:
	// 1. This algorithm only works if the branch mesh is fully enclosed. If there are holes then the ray may exit through those holes and hit parts
	// of the branch we do not desire for it to hit.
	// 2. This algorithm does not handle intersection geometry well as it cannot differentiate between hitting an intersection branch and the opposite
	// side of the current branch. This is partially handled by running this algorithm per detached mesh (which for most meshes will mean per branch)
	// 3. It also not work well if the mesh is built up using only faces (e.g flat geometry instead of a tube for the branches)
	// 4. The normal of the vertex may not point directly towards the opposite side (see "Remove extreme radius values" section below for more information)

	const TArray<int32> ComponentVertexIndices = PV::DynamicMeshHelper::GetUniqueVertexIndices(DynamicMesh, TriangleIds);

	FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
	DynamicMeshAABBTree.Build(TriangleIds);

	TArray<FVector> NewVertexPositions;
	NewVertexPositions.SetNum(ComponentVertexIndices.Num());

	TArray<float> Scales;
	Scales.SetNumZeroed(ComponentVertexIndices.Num());

	TArray<int32> ThisVertexTriangleIDs;
	for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
	{
		const int32 VertexIndex = ComponentVertexIndices[i];

		const FVector VertexNormal = FVector(DynamicMesh.GetVertexNormal(VertexIndex));
		const FVector& VertexPosition = DynamicMesh.GetVertex(VertexIndex);

		const FRay3d Ray(VertexPosition, -VertexNormal);

		ThisVertexTriangleIDs.Reset();
		DynamicMesh.GetVtxTriangles(VertexIndex, ThisVertexTriangleIDs);
		
		double HitTriangleDistance = 0;
		int HitTriangleID = INDEX_NONE;
		FVector3d HitBaryCoords = FVector3d::Zero();
		FDynamicMeshAABBTree3::FQueryOptions QueryOptions;
		QueryOptions.TriangleFilterF = [&](int32 TriangleID) { return !ThisVertexTriangleIDs.Contains(TriangleID); }; // Make sure to ignore triangles which includes this vertex, otherise we will instantly get a hit on ourselves
		DynamicMeshAABBTree.FindNearestHitTriangle(Ray, HitTriangleDistance, HitTriangleID, HitBaryCoords, QueryOptions);

		const float CollinearLimit = -0.5;

		if (HitTriangleID != INDEX_NONE)
		{
			const FVector HitNormal = DynamicMesh.GetTriBaryNormal(HitTriangleID, HitBaryCoords[0], HitBaryCoords[1], HitBaryCoords[2]);
			const FVector HitLocation = DynamicMesh.GetTriBaryPoint(HitTriangleID, HitBaryCoords[0], HitBaryCoords[1], HitBaryCoords[2]);

			const float Dot = HitNormal.Dot(VertexNormal);
			const bool bIsOpposingAndCollinear = Dot < CollinearLimit;
			if (bIsOpposingAndCollinear)
			{
				const FVector Center = (HitLocation + VertexPosition) * 0.5;
				Scales[i] = (VertexPosition - Center).Size();
				NewVertexPositions[i] = Center;
			}
		}

		if (Scales[i] == 0)
		{
			// Could not find opposing point using ray intersection, try using FindNearestVertex instead.
			const int32 MaxNumSamples = 3;
			for (int32 j = 1; j <= MaxNumSamples; ++j)
			{
				double NearestDistSqr = 0.f;
				const float MaxSampleDist = 100; // Value is arbitrary, should probably be based on the bounds of the mesh
				const FVector SamplePosition = VertexPosition - VertexNormal * MaxSampleDist / j;
				const int32 NearestVertexID = DynamicMeshAABBTree.FindNearestVertex(SamplePosition, NearestDistSqr, MaxSampleDist);
				if (NearestVertexID == INDEX_NONE)
				{
					continue;
				}

				const FVector OtherVertexPosition = DynamicMesh.GetVertex(NearestVertexID);
				const FVector OtherVertexNormal = FVector(DynamicMesh.GetVertexNormal(NearestVertexID));

				const float Dot = OtherVertexNormal.Dot(VertexNormal);
				const bool bIsOpposingAndCollinear = Dot < CollinearLimit;
				if (!bIsOpposingAndCollinear)
				{
					continue;
				}

				const FVector OpposingPosition = FVector::PointPlaneProject(VertexPosition, OtherVertexPosition, -VertexNormal);
				const FVector Center = (VertexPosition + OpposingPosition) * 0.5;
				Scales[i] = (VertexPosition - Center).Size();
				NewVertexPositions[i] = Center;
				break;
			}
		}
	}

	// Remove extreme radius values
	{
		// In the below example, point "a" may have a normal which causes the ray to hit point "b" which is not the outcome we would expect.
		// We solve this by taking the average radius of all vertices and removing any radius which lies way outside the average.
		// This works well as long as the branches we're operating on have a fairly uniform size.
		//
		//       /    /
		//      /  b*/
		//     /    /
		//    /    /
		//    \*a /
		//   /   /
		//  /    \
		// /    /
		 
		int32 RadiiNum = 0;
		float AvgRadius = 0;
		for (float Scale : Scales)
		{
			if (Scale > 0)
			{
				RadiiNum++;
				AvgRadius += Scale;
			}
		}

		if (RadiiNum > 0)
		{
			AvgRadius /= RadiiNum;
				
			for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
			{
				const float Scale = Scales[i];
				if (Scale > 0)
				{
					const float Ratio = Scale / AvgRadius;
					if (Ratio > 3)
					{
						Scales[i] = 0;
					}
				}
			}
		}
	}

	for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
	{
		if (Scales[i] > 0)
		{
			const int32 VertexIndex = ComponentVertexIndices[i];
			DynamicMesh.SetVertex(VertexIndex, NewVertexPositions[i]);
			VertexScaleAttribute.SetValue(VertexIndex, Scales[i]);
		}
	}
}

static TAutoConsoleVariable<int32> ComputeVerticesCenterVersion(
	TEXT("PVE.Import.ComputeVerticesCenter"),
	2,
	TEXT("PVE.Import.ComputeVerticesCenter {VERSION}"),
	ECVF_Default
);

static void ComputeVerticesCenterAndRadius_Internal(
	FDynamicMesh3& DynamicMesh, 
	const TArray<int32>& TriangleIds,
	FFloatVertexAttribute& VertexScaleAttribute
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ComputeVerticesCenterAndRadius_Internal);

	const int32 UseVersion = ComputeVerticesCenterVersion.GetValueOnAnyThread();
	if (UseVersion == 1)
	{
		ComputeVerticesCenterAndRadius_Internal_V1(DynamicMesh, TriangleIds, VertexScaleAttribute);
	}
	else
	{
		ComputeVerticesCenterAndRadius_Internal_V2(DynamicMesh, TriangleIds, VertexScaleAttribute);
	}
}

static void ComputeVerticesCenterAndRadius(FDynamicMesh3& DynamicMesh, FFloatVertexAttribute& VertexScaleAttribute)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ComputeVerticesCenterAndRadius);

	// We execute this per component (detached mesh) as that often correlates to individual branches which significantly improves
	// the results as we won't accidentally find an opposing vertex in a different branch from the one we're currently operating on. 
	FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
	ConnectedComponents.FindConnectedTriangles(); 

	ParallelFor(ConnectedComponents.Num(), [&](int32 Index)
	{
		ComputeVerticesCenterAndRadius_Internal(DynamicMesh, ConnectedComponents.GetComponent(Index).Indices, VertexScaleAttribute);
	});
}

static void ExtractReductionCloud_Internal(
	const FDynamicMesh3& DynamicMesh, 
	const TArray<int32>& TriangleIds, 
	float SearchRadiusInflate,
	const FFloatVertexAttribute& VertexScaleAttribute,
	FIntVertexAttribute& FuseToAttribute
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ExtractReductionCloud_Internal);
		
	FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
	DynamicMeshAABBTree.Build(TriangleIds);

	TArray<int32> VertexIndices = PV::DynamicMeshHelper::GetUniqueVertexIndices(DynamicMesh, TriangleIds);

	const int32 MaxVertexID = DynamicMesh.MaxVertexID();
		
	TArray<bool> Removed; 
	Removed.SetNumZeroed(MaxVertexID);
		
	TArray<bool> Checked;
	Checked.SetNumZeroed(MaxVertexID);
		
	TArray<float> Radii;
	Radii.SetNumUninitialized(MaxVertexID);
	
	for (int32 i = 0; i < VertexIndices.Num(); i++)
	{
		const int32 VertexIndex = VertexIndices[i];
		Radii[VertexIndex] = VertexScaleAttribute.GetValue(VertexIndex);
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SortByRadius);
		VertexIndices.Sort([&](int32 A, int32 B) { return Radii[A] > Radii[B]; });
	}

	for (int32 i = 0; i < VertexIndices.Num(); i++)
	{
		const int32 VertexIndex = VertexIndices[i];

		if (Removed[VertexIndex])
		{ 
			continue; 
		}

		Checked[VertexIndex] = true;

		const FVector VertexPosition = DynamicMesh.GetVertex(VertexIndex);
		const float VertexRadius = Radii[VertexIndex];
		if (VertexRadius <= 0)
		{
			FuseToAttribute.SetValue(VertexIndex, VertexIndex);
			continue;
		}

		const float SearchRadius = VertexRadius * SearchRadiusInflate;
		const TArray<int32> OverlappingVertices = PV::DynamicMeshHelper::FindVerticesInRadius(DynamicMeshAABBTree, VertexPosition, SearchRadius);
		for (int32 j = 0; j < OverlappingVertices.Num(); j++)
		{
			const int32 OverlappingVertexIndex = OverlappingVertices[j];
				
			if (OverlappingVertexIndex == VertexIndex 
				|| Removed[OverlappingVertexIndex] 
				|| Checked[OverlappingVertexIndex])
			{
				continue;
			}

			const float OverlappingVertexRadius = Radii[OverlappingVertexIndex];

			if (OverlappingVertexRadius > 0)
			{
				const FVector OverlappingVertexPosition = DynamicMesh.GetVertex(OverlappingVertexIndex);
				const float CombinedRadius = OverlappingVertexRadius + VertexRadius;
				const float CombinedRadiusSqr = CombinedRadius * CombinedRadius;
				const float DistSquared = (OverlappingVertexPosition - VertexPosition).SizeSquared();
				if (DistSquared > CombinedRadiusSqr)
				{
					continue;
				}
			}

			Removed[OverlappingVertexIndex] = true;
			FuseToAttribute.SetValue(OverlappingVertexIndex, VertexIndex);
		}

		FuseToAttribute.SetValue(VertexIndex, VertexIndex);
	}
}
	
static void FuseVerticesUsingFuseAttribute(
	FDynamicMesh3& DynamicMesh,
	const FIntVertexAttribute& FuseToAttribute,
	FBooleanVertexAttribute& FillerVertexAttribute
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FuseVerticesUsingFuseAttribute);

	TArray<int32> TriangleIndices;
	TriangleIndices.Reserve(DynamicMesh.TriangleCount());
	for (int32 TID : DynamicMesh.TriangleIndicesItr())
	{
		TriangleIndices.Add(TID);
	}

	for (int32 i = 0; i < TriangleIndices.Num(); i++)
	{
		const int32 TriangleIndex = TriangleIndices[i];
		const FIndex3i VertexIndices = DynamicMesh.GetTriangle(TriangleIndex);

		TArray<int32, TInlineAllocator<3>> NewTriangleIndices;
		for (int32 j = 0; j < 3; j++) 
		{
			const int32 FuseTo = FuseToAttribute.GetValue(VertexIndices[j]);
			NewTriangleIndices.AddUnique(FuseTo);

			FillerVertexAttribute.SetValue(VertexIndices[j], false);
		}

		DynamicMesh.RemoveTriangle(TriangleIndex, false);

		if (NewTriangleIndices.Num() == 2)
		{ 
			const FVector P1 = DynamicMesh.GetVertex(NewTriangleIndices[0]);
			const FVector P2 = DynamicMesh.GetVertex(NewTriangleIndices[1]);

			const FVector P3 = GenerateFillerVertex(P1, P2);
			const int32 P3Index = DynamicMesh.AppendVertex(P3);
			DynamicMesh.AppendTriangle(NewTriangleIndices[0], NewTriangleIndices[1], P3Index);

			FillerVertexAttribute.SetValue(P3Index, true);
		}
		else if (NewTriangleIndices.Num() == 3)
		{
			DynamicMesh.AppendTriangle(NewTriangleIndices[0], NewTriangleIndices[1], NewTriangleIndices[2]);
		}
		else if (NewTriangleIndices.Num() > 3)
		{
			check(false); // This should not be able to happen
		}
	}

	RemoveUnusedVertices(DynamicMesh);
}

static void CollapseBranchesToLine(
	FDynamicMesh3& DynamicMesh,
	const FFloatVertexAttribute& VertexScaleAttribute,
	FIntVertexAttribute& FuseToAttribute,
	FBooleanVertexAttribute& FillerVertexAttribute
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CollapseBranchesToLine);

	FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
	ConnectedComponents.FindConnectedTriangles();

	ParallelFor(ConnectedComponents.Num(), [&](int32 Index)
	{
		ExtractReductionCloud_Internal(DynamicMesh, ConnectedComponents.GetComponent(Index).Indices, 2.f, VertexScaleAttribute, FuseToAttribute);
	});

	FuseVerticesUsingFuseAttribute(DynamicMesh, FuseToAttribute, FillerVertexAttribute);
}

static void FindEndPoints(
	const FDynamicMesh3& DynamicMesh,
	FBooleanVertexAttribute& EndPointAttribute,
	const FBooleanVertexAttribute& FillerVertexAttribute
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FindEndPoints);
	
	TArray<double> xComps;
	TArray<double> yComps;
	TArray<double> zComps;
	for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
	{
		const FVector VertexPosition = DynamicMesh.GetVertex(VertexIndex);

		if (FillerVertexAttribute.GetValue(VertexIndex))
		{
			continue;
		}

		const int32 EdgeCount = DynamicMesh.GetVtxEdgeCount(VertexIndex);
		check(EdgeCount > 0);

		xComps.Reset(EdgeCount);
		yComps.Reset(EdgeCount);
		zComps.Reset(EdgeCount);

		for (int32 EdgeID : DynamicMesh.VtxEdgesItr(VertexIndex))
		{
			const FIndex2i VertexIDs = DynamicMesh.GetEdgeV(EdgeID);
			const int32 OtherVertexID = VertexIDs.A == VertexIndex ? VertexIDs.B : VertexIDs.A;

			if (FillerVertexAttribute.GetValue(OtherVertexID))
			{
				continue;
			}

			const FVector NeighbourVertexPosition = DynamicMesh.GetVertex(OtherVertexID);
			const FVector Dir = (NeighbourVertexPosition - VertexPosition).GetSafeNormal();
			xComps.Add(Dir.X);
			yComps.Add(Dir.Y);
			zComps.Add(Dir.Z);
		}
		
		if (!ensure(xComps.Num() > 0))
		{
			continue;
		}

		const double* MaxXComp = Algo::MaxElement(xComps);
		const double* MinXComp = Algo::MinElement(xComps);
		const double* MaxYComp = Algo::MaxElement(yComps);
		const double* MinYComp = Algo::MinElement(yComps);
		const double* MaxZComp = Algo::MaxElement(zComps);
		const double* MinZComp = Algo::MinElement(zComps);

		const double xDiff = *MaxXComp - *MinXComp;
		const double yDiff = *MaxYComp - *MinYComp;
		const double zDiff = *MaxZComp - *MinZComp;
		const double MaxDiff = FMath::Max3(xDiff, yDiff, zDiff);

		const bool bIsEndPoint = MaxDiff <= 1.0;
		EndPointAttribute.SetValue(VertexIndex, bIsEndPoint);
	}
}

static void ConnectBranchesToParent(
	UE::Geometry::FDynamicMesh3& DynamicMesh,
	const FFloatVertexAttribute& VertexScaleAttribute,
	FBooleanVertexAttribute& EndPointAttribute,
	FBooleanVertexAttribute& FillerVertexAttribute
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ConnectBranchesToParent);

	// This algorithm takes the tips of all the branches which have been individually collapsed into a line, and tries to connect them to their parent.
	// This is done by performing an overlap query at the tip of each end point, and connecting that tip to the closest overlapping vertex which
	// is not part of the same mesh component.
	//
	// Issues with this algorithm:
	// 1. Since we do not know what is the "tip" and the "base" of the branch at this point, we perform the query for each
	// end point and just hope that the tips do not overlap any other vertex. They could however be overlapping, which would lead to the tips becoming
	// fused and for loops to be created in the tree.
	// 2. We only fuse the end point to the parent if the radii of the end point and the nearby vertex overlap. This may lead to endpoints not being
	// connected if the closest vertex is too far away (even if the end-point is very close to the parent mesh itself). This would lead to the entire
	// branch being excluded from the final tree.

	const UE::Geometry::FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh);
	UE::Geometry::FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
	ConnectedComponents.FindConnectedVertices();

	TMap<int32, int32> VertexComponentMap;
	VertexComponentMap.Reserve(DynamicMesh.VertexCount());

	for (int32 i = 0; i < ConnectedComponents.Components.Num(); ++i)
	{
		for (int32 VertexID : ConnectedComponents.Components[i].Indices)
		{
			VertexComponentMap.Add(VertexID, i);
		}
	}

	const TArray<int32> EndPoints = EndPointAttribute.FindAllNonZero();
	TArray<int32> MergeMap;
	MergeMap.SetNum(EndPoints.Num());
	for (int32 i = 0; i < EndPoints.Num(); ++i)
	{
		const int32 EndPointVertexIndex = EndPoints[i];
		
		const FVector VertexPosition = DynamicMesh.GetVertex(EndPointVertexIndex);
		const float VertexRadius = VertexScaleAttribute.GetValue(EndPointVertexIndex);
		const float SearchRadius = VertexRadius * 4.f;
		const TArray<int32> OverlappingVertices = PV::DynamicMeshHelper::FindVerticesInRadius(DynamicMeshAABBTree, VertexPosition, SearchRadius);

		float ClosestVertexDistSqr = MAX_flt;
		int32 VertexToMergeWith = INDEX_NONE;
		for (int32 OverlappingVertexIndex : OverlappingVertices)
		{
			if (EndPointAttribute.GetValue(OverlappingVertexIndex)
				|| FillerVertexAttribute.GetValue(OverlappingVertexIndex))
			{
				continue;
			}

			int32* ComponentIndex1 = VertexComponentMap.Find(EndPointVertexIndex);
			int32* ComponentIndex2 = VertexComponentMap.Find(OverlappingVertexIndex);
			check(ComponentIndex1 && ComponentIndex2);
			if (*ComponentIndex1 == *ComponentIndex2)
			{
				continue;
			}

			const float OverlappingVertexRadius = VertexScaleAttribute.GetValue(OverlappingVertexIndex);
			const FVector OverlappingVertexPosition = DynamicMesh.GetVertex(OverlappingVertexIndex);
			const float CombinedRadius = OverlappingVertexRadius + VertexRadius;
			const float CombinedRadiusSqr = CombinedRadius * CombinedRadius;
			const float DistSquared = (OverlappingVertexPosition - VertexPosition).SizeSquared();
			if (DistSquared > CombinedRadiusSqr)
			{
				continue;
			}

			const FVector OtherVertexPosition = DynamicMesh.GetVertex(OverlappingVertexIndex);
			const float DistSqr = (VertexPosition - OtherVertexPosition).SizeSquared();
			if (DistSqr < ClosestVertexDistSqr)
			{
				VertexToMergeWith = OverlappingVertexIndex;
				ClosestVertexDistSqr = DistSqr;
			}
		}

		MergeMap[i] = VertexToMergeWith;
	}

	for (int32 i = 0; i < EndPoints.Num(); ++i)
	{
		const int32 EndPointVertexIndex = EndPoints[i];
		const int32 VertexToMergeWith = MergeMap[i];

		if (VertexToMergeWith == INDEX_NONE)
		{
			continue;
		}
		const FVector VertexPosition = DynamicMesh.GetVertex(EndPointVertexIndex);
		const FVector OtherVertexPosition = DynamicMesh.GetVertex(VertexToMergeWith);

		const FVector Normal = (VertexPosition - OtherVertexPosition).GetSafeNormal();
		const FVector NewVertexPosition = OtherVertexPosition + (Normal * 0.1); // We want to keep this vertex to not lose the radius information, so just move it really close and connect it to the other vertex

		DynamicMesh.SetVertex(EndPointVertexIndex, NewVertexPosition);
		
		const TArray<int32> Neighbours = PV::DynamicMeshHelper::GetVertexNeighbours(DynamicMesh, EndPointVertexIndex);
		for (int32 Neighbour : Neighbours)
		{
			if (FillerVertexAttribute.GetValue(Neighbour))
			{
				const TArray<int32> FillerNeighbours = PV::DynamicMeshHelper::GetVertexNeighbours(DynamicMesh, Neighbour);
				const int32* AdjacentVertex = FillerNeighbours.FindByPredicate([&](const auto& Value) { return Value != EndPointVertexIndex && Value != Neighbour; });
				check(AdjacentVertex != nullptr);
				const FVector AdjacentVertexPosition = DynamicMesh.GetVertex(*AdjacentVertex);
				const FVector NewFillerVertex = GenerateFillerVertex(AdjacentVertexPosition, NewVertexPosition);
				
				DynamicMesh.SetVertex(Neighbour, NewFillerVertex);
			}
		}
		
		const FVector NewFillerVertex = GenerateFillerVertex(NewVertexPosition, OtherVertexPosition);
		const int32 NewFillerVertexIndex = DynamicMesh.AppendVertex(NewFillerVertex);
		DynamicMesh.AppendTriangle(EndPointVertexIndex, VertexToMergeWith, NewFillerVertexIndex);
		EndPointAttribute.SetValue(EndPointVertexIndex, false);
	}
}

static void FindRootPoints(
	const FDynamicMesh3& DynamicMesh,
	FBooleanVertexAttribute& RootPointAttribute,
	FBooleanVertexAttribute& EndPointAttribute
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FindRootPoints);

	// This function currently just finds all the end points that are close to the bottom of the plant bounding box and converts them to root points.
	// This could result in issues if a plant has multiple points touching the floor. 

	const FAxisAlignedBox3d BoxBounds = DynamicMesh.GetBounds();

	for (int32 VertexIndex : EndPointAttribute.FindAllNonZero())
	{
		const FVector VertexPosition = DynamicMesh.GetVertex(VertexIndex);

		const float Z = FMath::GetMappedRangeValueClamped(FVector2D(BoxBounds.Min.Z, BoxBounds.Max.Z), FVector2D(0, 1), VertexPosition.Z);
		const bool bIsRootPoint = Z <= 0.1;
		if (bIsRootPoint)
		{
			RootPointAttribute.SetValue(VertexIndex, true);
			EndPointAttribute.SetValue(VertexIndex, false);			
		}
	}
}

}

PV::StaticMeshImport::EImportResult PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FPVImportStaticMeshOutput& Output)
{
	using namespace PV::ImportHelper;
	
	TRACE_CPUPROFILER_EVENT_SCOPE(ImportGrowthDataFromStaticMesh);
	
	if (!InParams.StaticMeshAsset)
	{
		return EImportResult::InvalidSourceMesh;
	}

	if (InParams.StaticMeshAsset->IsCompiling())
	{
		return EImportResult::MeshNotReady;
	}

	if (InParams.MaterialsToKeep.Num() == 0)
	{
		return EImportResult::InvalidMaterialFilter;
	}

	UE::Geometry::FDynamicMesh3 DynamicMesh;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StaticMeshToDynamicMesh);

		FText OutErrorMessage;
		UE::Conversion::FStaticMeshConversionOptions Options;
		if (!UE::Conversion::StaticMeshToDynamicMesh(InParams.StaticMeshAsset, DynamicMesh, OutErrorMessage, Options))
		{
			return EImportResult::InvalidMeshData;
		}
	}

	if (InParams.DebugState == EPVImportStaticMeshDebugState::InitialMesh)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
	}
	
	if (!FilterTrianglesUsingMaterials(DynamicMesh, InParams.StaticMeshAsset, InParams.MaterialsToKeep))
	{
		return EImportResult::InvalidMaterialFilter;
	}

	const FVector VisualizationOffset = FVector(0, DynamicMesh.GetBounds().Extents().Y * 2, 0);
	AddDynamicMeshToCollection(DynamicMesh, Output.VisualizationCollection, FTransform(VisualizationOffset));

	ComputeNormals(DynamicMesh);
	if (InParams.DebugState == EPVImportStaticMeshDebugState::ComputeNormals)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
	}

	ComputeVerticesCenterAndRadius(
		DynamicMesh,
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportStaticMeshDebugState::ComputeVerticesCenterAndRadius)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		VertexScaleAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	CollapseBranchesToLine(
		DynamicMesh,
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		FuseToAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		FillerVertexAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportStaticMeshDebugState::CollapseBranchesToLine)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		FuseToAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		VertexScaleAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	FindEndPoints(
		DynamicMesh,
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		FillerVertexAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportStaticMeshDebugState::FindEndPoints)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	ConnectBranchesToParent(
		DynamicMesh,
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		FillerVertexAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportStaticMeshDebugState::ConnectBranchesToParent)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	FindRootPoints(
		DynamicMesh,
		RootPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh)
	);
	if (InParams.DebugState == EPVImportStaticMeshDebugState::FindRootPoints)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		RootPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	auto& FillerVertexAttribute = FillerVertexAttributeDefinition.GetOrAttachAttribute(DynamicMesh);
	TArray<FMeshBranchHierarchy> DynamicMeshBranchHierarchies;
	ComputeDynamicMeshBranchHierarchies(
		DynamicMesh,
		RootPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		LengthFromRootAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		NextBranchPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		[&](int32 VertexID) { return !FillerVertexAttribute.GetValue(VertexID); },
		DynamicMeshBranchHierarchies
	);

	TArray<FPVBranchHierarchyDescription> BranchHierarchyDescriptions;
	ConvertDynamicMeshBranchHierarchiesToBranchDescription(
		DynamicMesh,
		VertexScaleAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
		DynamicMeshBranchHierarchies,
		BranchHierarchyDescriptions
	);

	if (InParams.DebugState == EPVImportStaticMeshDebugState::ComputeBranchHierarchies)
	{
		FManagedArrayCollection& DebugCollection = Output.DebugCollection.Emplace();
		AddDynamicMeshToCollection(DynamicMesh, DebugCollection);
		AddBranchHierarchiesToCollection(BranchHierarchyDescriptions, DebugCollection);
		RootPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		VertexScaleAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		LengthFromRootAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
		NextBranchPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, DebugCollection);
	}

	if (!PV::ImportHelper::GenerateGrowthDataFromBranchHierarchies(Output.GrowthDataCollection, BranchHierarchyDescriptions))
	{
		return EImportResult::FailedToGenerateGrowthData;
	}

	// Build visualization output
	{
		AddDynamicMeshVerticesToCollection(
			DynamicMesh,
			EndPointAttributeDefinition.GetOrAttachAttribute(DynamicMesh),
			VisualizationOffset,
			Output.VisualizationCollection,
			PVImportNames::TipVisualizationGroup,
			PVImportNames::TipVisualizationAttribute
		);

		AddBranchHierarchiesToCollection(BranchHierarchyDescriptions, Output.VisualizationCollection, VisualizationOffset);
	}

	return EImportResult::Success;
}

