// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVImporter_StaticMesh.h"

#include "PVPlantDescription.h"
#include "PVImportHelpers.h"

#include "Engine/StaticMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicVertexAttribute.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/MeshNormals.h"
#include "ConversionUtils/SceneComponentToDynamicMesh.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Selections/MeshConnectedComponents.h"

template<typename AttribValueType, int AttribDimension>
class TDynamicMeshVertexAttributeExt 
	: public UE::Geometry::TDynamicMeshVertexAttribute<AttribValueType, AttribDimension>
{
public:
	using Super = UE::Geometry::TDynamicMeshVertexAttribute<AttribValueType, AttribDimension>;

	TDynamicMeshVertexAttributeExt() : Super() {}
	TDynamicMeshVertexAttributeExt(UE::Geometry::FDynamicMesh3* ParentIn, bool bAutoInit = true) : Super(ParentIn, bAutoInit) {}

	inline AttribValueType GetValue(int32 VertexID) const
	{
		AttribValueType Value = (AttribValueType)0;
		Super::GetValue(VertexID, &Value);
		return Value;
	}

	inline void SetValue(int32 VertexID, const AttribValueType& NewValue)
	{
		Super::SetValue(VertexID, &NewValue);
	}

	template <typename Predicate>
	TArray<int32> FindAllByPredicate(Predicate Pred) const
	{
		TArray<int32> Result;

		if (Super::Parent)
		{
			Result.Reserve(Super::Parent->VertexCount());

			for (int32 VertexID : Super::Parent->VertexIndicesItr())
			{
				const AttribValueType Value = GetValue(VertexID);
				if (Pred(Value))
				{
					Result.Add(VertexID);
				}
			}
		}

		return Result;
	}

	TArray<int32> FindAllNonZero() const
	{
		return FindAllByPredicate([](const auto& Value) { return Value != (AttribValueType)0; });
	}

	TArray<int32> FindAllZero() const
	{
		return FindAllByPredicate([](const auto& Value) { return Value == (AttribValueType)0; });
	}
};

template<typename T>
class TDynamicMeshVertexAttributeDefinition
{
public:
	using FAttributeType = TDynamicMeshVertexAttributeExt<T, 1>;

	const FName AttributeName;

	TDynamicMeshVertexAttributeDefinition(FName InAttributeName)
		: AttributeName(InAttributeName)
	{
	}

	const FAttributeType* GetAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) const
	{
		if (DynamicMesh.HasAttributes() && DynamicMesh.Attributes()->HasAttachedAttribute(AttributeName))
		{
			return static_cast<const FAttributeType*>(DynamicMesh.Attributes()->GetAttachedAttribute(AttributeName));
		}
		return nullptr;
	}

	FAttributeType* GetAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) const
	{
		if (DynamicMesh.HasAttributes() && DynamicMesh.Attributes()->HasAttachedAttribute(AttributeName))
		{
			return static_cast<FAttributeType*>(DynamicMesh.Attributes()->GetAttachedAttribute(AttributeName));
		}
		return nullptr;
	}

	const FAttributeType& GetAttributeChecked(const UE::Geometry::FDynamicMesh3& DynamicMesh) const
	{
		const FAttributeType* Attribute = GetAttribute(DynamicMesh);
		check(Attribute != nullptr);
		return *Attribute;
	}

	FAttributeType& GetAttributeChecked(UE::Geometry::FDynamicMesh3& DynamicMesh) const
	{
		FAttributeType* Attribute = GetAttribute(DynamicMesh);
		check(Attribute != nullptr);
		return *Attribute;
	}

	void AttachAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) const
	{
		if (!DynamicMesh.HasAttributes())
		{
			DynamicMesh.EnableAttributes();
		}

		check(!DynamicMesh.Attributes()->HasAttachedAttribute(AttributeName));

		auto* Attribute = new FAttributeType(&DynamicMesh);
		Attribute->Initialize();
		DynamicMesh.Attributes()->AttachAttribute(AttributeName, Attribute);
	}

	void CopyAttributeToCollection(const UE::Geometry::FDynamicMesh3& DynamicMesh, FManagedArrayCollection& OutCollection) const
	{
		const FAttributeType* AttachedAttribute = GetAttribute(DynamicMesh);
		if (!AttachedAttribute)
		{
			return;
		}

		const static FName DebugVertexGroup = *FString::Printf(TEXT("%s_Debug"), *FGeometryCollection::VerticesGroup.ToString());

		if (!OutCollection.HasGroup(DebugVertexGroup))
		{
			OutCollection.AddGroup(DebugVertexGroup);
			OutCollection.AddElements(DynamicMesh.MaxVertexID(), DebugVertexGroup);

			auto& DebugVertexPositionAttribute = OutCollection.AddAttribute<FVector3f>(FGeometryCollection::VertexPositionAttribute, DebugVertexGroup);
			for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
			{
				DebugVertexPositionAttribute[VertexIndex] = FVector3f(DynamicMesh.GetVertex(VertexIndex));
			}
		}

		TManagedArray<T>& CollectionAttribute = OutCollection.AddAttribute<T>(AttributeName, DebugVertexGroup);
		for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
		{
			CollectionAttribute[VertexIndex] = AttachedAttribute->GetValue(VertexIndex);
		}
	}
};

const static TDynamicMeshVertexAttributeDefinition<float> VertexScaleAttributeDefinition(TEXT("VertexScale"));
const static TDynamicMeshVertexAttributeDefinition<int32> FuseToAttributeDefinition(TEXT("FuseTo"));
const static TDynamicMeshVertexAttributeDefinition<bool> FillerVertexAttributeDefinition(TEXT("FillerVertex"));
const static TDynamicMeshVertexAttributeDefinition<bool> EndPointAttributeDefinition(TEXT("EndPoint"));
const static TDynamicMeshVertexAttributeDefinition<bool> RootPointAttributeDefinition(TEXT("RootPoint"));
const static TDynamicMeshVertexAttributeDefinition<float> LengthFromRootAttributeDefinition(TEXT("LengthFromRoot"));

static FVector GenerateFillerVertex(const FVector& Pos1, const FVector& Pos2)
{
	// Since we don't have edges for the DynamicMesh we add a new vertex at the center (offset by 0.1mm) whenever we need to represent a line
	return ((Pos1 + Pos2) * 0.5)  + (Pos1 - Pos2).GetSafeNormal().Cross(FVector::ForwardVector).Cross(FVector::UpVector)/* * 0.01*/;
}

static TArray<int32> GetUniqueVertexIndices(const UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds)
{
	TSet<int32> UniqueVertexIndices;
	UniqueVertexIndices.Reserve(TriangleIds.Num() * 3);
	for (int32 tid : TriangleIds)
	{
		const UE::Geometry::FIndex3i VertexIndices = DynamicMesh.GetTriangle(tid);
		UniqueVertexIndices.Add(VertexIndices[0]);
		UniqueVertexIndices.Add(VertexIndices[1]);
		UniqueVertexIndices.Add(VertexIndices[2]);
	}

	return UniqueVertexIndices.Array();
}

static TArray<int32> GetVertexNeighbours(const UE::Geometry::FDynamicMesh3& DynamicMesh, int32 VertexID)
{
	TArray<int32> OutNeighbours;
	OutNeighbours.Reserve(DynamicMesh.GetVtxEdgeCount(VertexID));
	for (int32 EdgeID : DynamicMesh.VtxEdgesItr(VertexID))
	{
		const UE::Geometry::FIndex2i VertexIDs = DynamicMesh.GetEdgeV(EdgeID);
		const int32 OtherVertexID = VertexIDs.A == VertexID ? VertexIDs.B : VertexIDs.A;
		OutNeighbours.Add(OtherVertexID);
	}
	return OutNeighbours;
}

static TArray<int32> FindVerticesInRadius(const UE::Geometry::FDynamicMeshAABBTree3& DynamicMeshAABBTree, const FVector& Pos, float Radius)
{
	TArray<int32> OutVertexIndices;

	const UE::Geometry::FDynamicMesh3* DynamicMesh = DynamicMeshAABBTree.GetMesh();
	if (DynamicMesh == nullptr)
	{
		return OutVertexIndices;
	}

	OutVertexIndices.Reserve(DynamicMesh->VertexCount());

	const double RadiusSqr = Radius * Radius;

	UE::Geometry::FDynamicMeshAABBTree3::FTreeTraversal TreeTraversal;

	TreeTraversal.NextBoxF = [&](const UE::Geometry::FAxisAlignedBox3d& Box, int32 Depth)->bool
	{
		return Box.DistanceSquared(Pos) <= RadiusSqr;
	};

	TreeTraversal.NextTriangleF = [&](int32 TID)
	{
		const UE::Geometry::FIndex3i Triangle = DynamicMesh->GetTriangle(TID);
		for (int32 j = 0; j < 3; ++j)
		{
			const double VertexDistSqr = (DynamicMesh->GetVertex(Triangle[j]) - Pos).SizeSquared();
			if (VertexDistSqr <= RadiusSqr)
			{
				OutVertexIndices.AddUnique(Triangle[j]);
			}
		}
	};

	DynamicMeshAABBTree.DoTraversal(TreeTraversal);

	return OutVertexIndices;
}

static void RemoveUnusedVertices(UE::Geometry::FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(OrphanRemoval);

	DynamicMesh.RemoveUnusedVertices();
	DynamicMesh.CompactInPlace();
}

static bool FilterTrianglesUsingMaterials(UE::Geometry::FDynamicMesh3& DynamicMesh, const UStaticMesh* StaticMesh, const TArray<FName>& MaterialsToKeep)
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

static void ComputeNormals(UE::Geometry::FDynamicMesh3& DynamicMesh)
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

static void ComputeVerticesCenterAndRadius_Internal_V1(UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds)
{
	// This function tries to find the center point of the branch/trunk for each vertex, it then moves the vertex to said center point and stores the
	// branch radius in the VertexScale attribute
	//
	// The algorithm will perform a sphere overlap with a radius of 50cm, at 50cm behind the vertex normal. If it overlaps a vertex it will try to move the
	// center point to lay between the current vertex, and the found vertex. It then performs another overlap, and repeats the process until it no longer overlaps any vertices.
	// Once an opposing vertex has been found, an extra check is performed to make sure the normal of the closest triangle is facing away from the center point.
	
	const TArray<int32> ComponentVertexIndices = GetUniqueVertexIndices(DynamicMesh, TriangleIds);

	UE::Geometry::FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
	DynamicMeshAABBTree.Build(TriangleIds);

	const static auto ComputeRadius = [](const FVector& Point, const FVector& Normal, const FVector& QueryPosition)->double
	{
		// Compute radius of the ball that touches points p and q and whose center falls on the normal n from p
		const FVector Delta = Point - QueryPosition;
		const double Dist = Delta.Size();
		const double CosTheta = Normal.Dot(Delta) / Dist;
		return Dist / (2 * CosTheta);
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

		const UE::Geometry::FDistPoint3Triangle3d Query = UE::Geometry::TMeshQueries<UE::Geometry::FDynamicMesh3>::TriangleDistance(DynamicMesh, NearTriID, SphereCenter);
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

	auto& VertexScaleAttribute = VertexScaleAttributeDefinition.GetAttributeChecked(DynamicMesh);

	for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
	{
		const int32 VertexIndex = ComponentVertexIndices[i];
		DynamicMesh.SetVertex(VertexIndex, NewVertexPositions[i]);
		VertexScaleAttribute.SetValue(VertexIndex, Scales[i]);
	}
}

static void ComputeVerticesCenterAndRadius_Internal_V2(UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds)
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

	const TArray<int32> ComponentVertexIndices = GetUniqueVertexIndices(DynamicMesh, TriangleIds);

	UE::Geometry::FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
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
		UE::Geometry::FDynamicMeshAABBTree3::FQueryOptions QueryOptions;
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

	auto& VertexScaleAttribute = VertexScaleAttributeDefinition.GetAttributeChecked(DynamicMesh);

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

static void ComputeVerticesCenterAndRadius_Internal(UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ComputeVerticesCenterAndRadius_Internal);

	const int32 UseVersion = ComputeVerticesCenterVersion.GetValueOnAnyThread();
	if (UseVersion == 1)
	{
		ComputeVerticesCenterAndRadius_Internal_V1(DynamicMesh, TriangleIds);
	}
	else
	{
		ComputeVerticesCenterAndRadius_Internal_V2(DynamicMesh, TriangleIds);
	}
}

static void ComputeVerticesCenterAndRadius(UE::Geometry::FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ComputeVerticesCenterAndRadius);

	// We execute this per component (detached mesh) as that often correlates to individual branches which significantly improves
	// the results as we won't accidentally find an opposing vertex in a different branch from the one we're currently operating on. 
	UE::Geometry::FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
	ConnectedComponents.FindConnectedTriangles(); 

	ParallelFor(ConnectedComponents.Num(), [&](int32 Index)
	{
		ComputeVerticesCenterAndRadius_Internal(DynamicMesh, ConnectedComponents.GetComponent(Index).Indices);
	});
}

static void ExtractReductionCloud_Internal(UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds, float SearchRadiusInflate)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ExtractReductionCloud_Internal);

	const auto& VertexScaleAttribute = VertexScaleAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& FuseToAttribute = FuseToAttributeDefinition.GetAttributeChecked(DynamicMesh);
		
	UE::Geometry::FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
	DynamicMeshAABBTree.Build(TriangleIds);

	TArray<int32> VertexIndices = GetUniqueVertexIndices(DynamicMesh, TriangleIds);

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
		const TArray<int32> OverlappingVertices = FindVerticesInRadius(DynamicMeshAABBTree, VertexPosition, SearchRadius);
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
	
static void FuseVerticesUsingFuseAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FuseVerticesUsingFuseAttribute);

	auto& FuseToAttribute = FuseToAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& FillerVertexAttribute = FillerVertexAttributeDefinition.GetAttributeChecked(DynamicMesh);

	TArray<int32> TriangleIndices;
	TriangleIndices.Reserve(DynamicMesh.TriangleCount());
	for (int32 TID : DynamicMesh.TriangleIndicesItr())
	{
		TriangleIndices.Add(TID);
	}

	for (int32 i = 0; i < TriangleIndices.Num(); i++)
	{
		const int32 TriangleIndex = TriangleIndices[i];
		const UE::Geometry::FIndex3i VertexIndices = DynamicMesh.GetTriangle(TriangleIndex);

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

static void CollapseBranchesToLine(UE::Geometry::FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CollapseBranchesToLine);

	UE::Geometry::FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
	ConnectedComponents.FindConnectedTriangles();

	ParallelFor(ConnectedComponents.Num(), [&](int32 Index)
	{
		ExtractReductionCloud_Internal(DynamicMesh, ConnectedComponents.GetComponent(Index).Indices, 2.f);
	});

	FuseVerticesUsingFuseAttribute(DynamicMesh);
}

static void FindEndPoints(UE::Geometry::FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FindEndPoints);
	
	auto& EndPointAttribute = EndPointAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& FillerVertexAttribute = FillerVertexAttributeDefinition.GetAttributeChecked(DynamicMesh);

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
			const UE::Geometry::FIndex2i VertexIDs = DynamicMesh.GetEdgeV(EdgeID);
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
		
		check(xComps.Num() > 0);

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

static void ConnectBranchesToParent(UE::Geometry::FDynamicMesh3& DynamicMesh)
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

	const auto& VertexScaleAttribute = VertexScaleAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& EndPointAttribute = EndPointAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& FillerVertexAttribute = FillerVertexAttributeDefinition.GetAttributeChecked(DynamicMesh);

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
		const TArray<int32> OverlappingVertices = FindVerticesInRadius(DynamicMeshAABBTree, VertexPosition, SearchRadius);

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
		
		const TArray<int32> Neighbours = GetVertexNeighbours(DynamicMesh, EndPointVertexIndex);
		for (int32 Neighbour : Neighbours)
		{
			if (FillerVertexAttribute.GetValue(Neighbour))
			{
				const TArray<int32> FillerNeighbours = GetVertexNeighbours(DynamicMesh, Neighbour);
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

static void FindRootPoints(UE::Geometry::FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FindRootPoints);

	// This function currently just finds all the end points that are close to the bottom of the plant bounding box and converts them to root points.
	// This could result in issues if a plant has multiple points touching the floor. 
	
	auto& RootPointAttribute = RootPointAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& EndPointAttribute = EndPointAttributeDefinition.GetAttributeChecked(DynamicMesh);

	const UE::Geometry::FAxisAlignedBox3d BoxBounds = DynamicMesh.GetBounds();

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

static void ComputeLengthFromRoot(UE::Geometry::FDynamicMesh3& DynamicMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ComputeLengthFromRoot);

	// This algorithm starts at the root point and walks along every vertex, keeping track of its distance to the root point and stores that distance
	// in the LengthFromRootAttribute. This distance is used to find the closest path between the root point and the tips in DrawBranchCurves.

	auto& RootPointsAttribute = RootPointAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& LengthFromRootAttribute = LengthFromRootAttributeDefinition.GetAttributeChecked(DynamicMesh);
	auto& FillerVertexAttribute = FillerVertexAttributeDefinition.GetAttributeChecked(DynamicMesh);

	for (int32 VertexID : DynamicMesh.VertexIndicesItr())
	{
		LengthFromRootAttribute.SetValue(VertexID, -1);
	}
	
	TArray<bool> bHasComputedVertex;
	bHasComputedVertex.SetNumZeroed(DynamicMesh.MaxVertexID());
	const TFunction<void(int32, const FVector&, float)> ComputeLengthFromRootRecursive = [&](int32 VertexIndex, const FVector& PrevVertexLocation, float PrevVertexLengthFromRoot)
	{
		if (FillerVertexAttribute.GetValue(VertexIndex))
		{
			return;
		}
			
		if (bHasComputedVertex[VertexIndex])
		{
			return;
		}

		bHasComputedVertex[VertexIndex] = true;
			
		const FVector VertexPosition = DynamicMesh.GetVertex(VertexIndex);
		const float VertexLengthFromRoot = PrevVertexLengthFromRoot + (VertexPosition - PrevVertexLocation).Size();
		LengthFromRootAttribute.SetValue(VertexIndex, VertexLengthFromRoot);
		
		const TArray<int32> Neighbours = GetVertexNeighbours(DynamicMesh, VertexIndex);
		for (int32 Neighbour : Neighbours)
		{
			ComputeLengthFromRootRecursive(Neighbour, VertexPosition, VertexLengthFromRoot);
		}
	};

	for (int32 VertexIndex : RootPointsAttribute.FindAllNonZero())
	{
		const FVector VertexPosition = DynamicMesh.GetVertex(VertexIndex);
		ComputeLengthFromRootRecursive(VertexIndex, VertexPosition, 0.0);
	}
}

static void DrawBranchCurves(const UE::Geometry::FDynamicMesh3& DynamicMesh, TArray<TArray<int32>>& OutBranchCurves)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DrawBranchCurves);

	// This algorithm finds the shortest path from all the end points (tips) to the root point and stores that in OutBranchCurves

	const auto& RootPointAttribute = RootPointAttributeDefinition.GetAttributeChecked(DynamicMesh);
	const auto& EndPointAttribute = EndPointAttributeDefinition.GetAttributeChecked(DynamicMesh);
	const auto& LengthFromRootAttribute = LengthFromRootAttributeDefinition.GetAttributeChecked(DynamicMesh);
	const auto& FillerVertexAttribute = FillerVertexAttributeDefinition.GetAttributeChecked(DynamicMesh);

	const auto FindNextPoint = [&](int32 PointIndex, float MinLengthFromRoot)->int32
	{
		int32 OutNextPointIndex = INDEX_NONE;
		const TArray<int32> Neighbours = GetVertexNeighbours(DynamicMesh, PointIndex);
		for (int32 Neighbour : Neighbours)
		{
			if (FillerVertexAttribute.GetValue(Neighbour))
			{
				continue;
			}

			const float LengthFromRoot = LengthFromRootAttribute.GetValue(Neighbour);
			check(LengthFromRoot >= 0);
			
			if (LengthFromRoot >= MinLengthFromRoot)
			{ 
				continue; 
			}
			MinLengthFromRoot = LengthFromRoot;
			OutNextPointIndex = Neighbour;
		}
		return OutNextPointIndex;
	};

	const TArray<int32> EndPoints = EndPointAttribute.FindAllNonZero();

	TArray<bool> bHasProcessedVertex;
	for (int32 i = 0; i < EndPoints.Num(); i++)
	{
		int32 CurrentPointIndex = EndPoints[i];
			
		float MinLengthFromRoot = LengthFromRootAttribute.GetValue(CurrentPointIndex);
		if (MinLengthFromRoot < 0)
		{
			continue; // This end point was unable to trace down to a root point, perhaps log a warning?
		}
			
		TArray<int32> CurvePoints = { CurrentPointIndex };

		bHasProcessedVertex.Reset();
		bHasProcessedVertex.SetNumZeroed(DynamicMesh.MaxVertexID());
		
		while (true)
		{
			const int32 NextPointIndex = FindNextPoint(CurrentPointIndex, MinLengthFromRoot);
			if (NextPointIndex == INDEX_NONE)
			{ 
				break; 
			}

			if (!ensureMsgf(!bHasProcessedVertex[NextPointIndex], TEXT("Infinite loop detected")))
			{
				CurvePoints.Empty();
				break;
			}
			
			bHasProcessedVertex[NextPointIndex] = true;

			CurvePoints.Add(NextPointIndex);

			if (RootPointAttribute.GetValue(NextPointIndex))
			{
				break; 
			}

			CurrentPointIndex = NextPointIndex;
			MinLengthFromRoot = LengthFromRootAttribute.GetValue(CurrentPointIndex);
		}

		if (CurvePoints.Num() > 1)
		{
			OutBranchCurves.Add(MoveTemp(CurvePoints));
		}
	}
}

static void RemoveBranchCurveOverlaps(const UE::Geometry::FDynamicMesh3& DynamicMesh, TArray<TArray<int32>>& InOutBranchCurves)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RemoveBranchCurveOverlaps);

	// Since DrawBranchCurves finds the full path from all end points to the root point, there will be overlaps in the branch curves
	//
	// In the below example, the curves between a->root and b->root would overlap from c->root. This algorithm finds those overlapping sections
	// and only keeps that section on the longest curve (a->root in this case).
	//
	// a     
	//  \   b
	//   \ /
	//    |c
	//    |
	//    |
	//   root
	//
	// Issues with this algorithm: Using the length of the branch to determine the branch parent only works well on small trees. As the tree grows larger
	// the likelihood of a smaller branches have a longer distance to root gets bigger. A better value for selecting the parent would probably be the
	// branch radius.

	TArray<float> BranchLengths;
	BranchLengths.SetNum(InOutBranchCurves.Num());

	int32 MaxNumVertices = 0;
	for (int32 i = 0; i < InOutBranchCurves.Num(); ++i)
	{
		const TArray<int32>& BranchCurve = InOutBranchCurves[i];
		MaxNumVertices += BranchCurve.Num();
		for (int32 j = 0; j < BranchCurve.Num() - 1; ++j)
		{
			const FVector& Vertex0 = DynamicMesh.GetVertex(BranchCurve[j]);
			const FVector& Vertex1 = DynamicMesh.GetVertex(BranchCurve[j + 1]);
			BranchLengths[i] += (Vertex0 - Vertex1).Size();
		}
	}

	struct FVertexLongestBranch
	{
		int32 BranchIndex = INDEX_NONE;
		float BranchLength = 0;
	};

	TMap<int32, FVertexLongestBranch> VerticesLongestBranch;
	VerticesLongestBranch.Reserve(MaxNumVertices);

	for (int32 i = 0; i < InOutBranchCurves.Num(); ++i)
	{
		const TArray<int32>& BranchCurve = InOutBranchCurves[i];
		const float BranchLength = BranchLengths[i];
			
		for (int32 j = 0; j < BranchCurve.Num(); ++j)
		{
			const int32 VertexIndex = BranchCurve[j];
			FVertexLongestBranch& VertexLongestBranch = VerticesLongestBranch.FindOrAdd(VertexIndex);

			if (BranchLength > VertexLongestBranch.BranchLength)
			{
				VertexLongestBranch.BranchLength = BranchLength;
				VertexLongestBranch.BranchIndex = i;
			}
		}
	}

	for (int32 i = InOutBranchCurves.Num() - 1; i >= 0; --i)
	{
		TArray<int32>& BranchCurve = InOutBranchCurves[i];
			
		for (int32 j = BranchCurve.Num() - 1; j >= 0; --j)
		{
			const int32 ThisVertexIndex = BranchCurve[j];
			const int32 ThisLongestBranchIndex = VerticesLongestBranch[ThisVertexIndex].BranchIndex;
				
			if (ThisLongestBranchIndex != i)
			{
				if (j == 0)
				{
					BranchCurve.RemoveAt(j);
				}
				else
				{
					const int32 NextVertexIndex = BranchCurve[j - 1];
					const int32 NextLongestBranchIndex = VerticesLongestBranch[NextVertexIndex].BranchIndex;
					if (NextLongestBranchIndex != i)
					{
						BranchCurve.RemoveAt(j);
					}
				}
			}
		}

		if (BranchCurve.Num() < 2)
		{
			InOutBranchCurves.RemoveAtSwap(i);
		}
	}
}

static void ExtractBranchesFromBranchCurves(const UE::Geometry::FDynamicMesh3& DynamicMesh,
	const TArray<TArray<int32>>& InBranchCurves, 
	TArray<FVector3f>& OutPoints, 
	TArray<float>& OutPointsRadii, 
	TArray<TArray<int32>>& OutBranchPointIndices
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ExtractBranchesFromBranchCurves);

	const auto& VertexScaleAttribute = VertexScaleAttributeDefinition.GetAttributeChecked(DynamicMesh);
	const auto& EndPointAttribute = EndPointAttributeDefinition.GetAttributeChecked(DynamicMesh);

	int32 MaxNrOfPoints = 0;
	for (const TArray<int32>& BranchCurve : InBranchCurves)
	{
		MaxNrOfPoints += BranchCurve.Num();
	}

	OutPoints.Reserve(MaxNrOfPoints);
	OutPointsRadii.Reserve(MaxNrOfPoints);
	OutBranchPointIndices.Reserve(InBranchCurves.Num());

	TMap<int32, int32> VertexIndexToPointIndex;
	VertexIndexToPointIndex.Reserve(MaxNrOfPoints);

	TMap<int32, TArray<int32, TInlineAllocator<2>>> PointIndexToBranchIndices;
	PointIndexToBranchIndices.Reserve(MaxNrOfPoints);

	for (const TArray<int32>& BranchCurve : InBranchCurves)
	{
		TArray<int32>& Branch = OutBranchPointIndices.AddDefaulted_GetRef();
		Branch.Reserve(BranchCurve.Num());

		for (int32 i = BranchCurve.Num() - 1; i >= 0; --i) // Reverse since curves go from tip to base while branches to from base to tip
		{
			const int32 VertexIndex = BranchCurve[i];
			int32 PointIndex = INDEX_NONE;

			int32* ExistingPointIndex = VertexIndexToPointIndex.Find(VertexIndex);
			if (!ExistingPointIndex)
			{
				PointIndex = OutPoints.Add(FVector3f(DynamicMesh.GetVertex(VertexIndex)));
					
				const bool bIsEndPoint = EndPointAttribute.GetValue(VertexIndex);
				if (bIsEndPoint)
				{
					OutPointsRadii.Add(0.01f);
				}
				else
				{
					const float VertexRadius = VertexScaleAttribute.GetValue(VertexIndex);
					OutPointsRadii.Add(VertexRadius);
				}

				VertexIndexToPointIndex.Add(VertexIndex, PointIndex);
			}
			else
			{
				PointIndex = *ExistingPointIndex;
			}

			Branch.Add(PointIndex);
			PointIndexToBranchIndices.FindOrAdd(VertexIndex).Add(OutBranchPointIndices.Num() - 1);
		}
	}
}

PV::StaticMeshImport::EImportResult PV::StaticMeshImport::ImportGrowthDataFromStaticMesh(const TObjectPtr<UStaticMesh>& InSourceStaticMesh, FManagedArrayCollection& OutCollection, const FImportOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::StaticMeshImport::ImportGrowthDataFromStaticMesh);
	
	if (!InSourceStaticMesh)
	{
		return EImportResult::InvalidSourceMesh;
	}

	if (InSourceStaticMesh->IsCompiling())
	{
		return EImportResult::MeshNotReady;
	}

	if (InOptions.MaterialsToKeep.Num() == 0)
	{
		return EImportResult::InvalidMaterialFilter;
	}

	UE::Geometry::FDynamicMesh3 DynamicMesh;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StaticMeshToDynamicMesh);

		FText OutErrorMessage;
		UE::Conversion::FStaticMeshConversionOptions Options;
		if (!UE::Conversion::StaticMeshToDynamicMesh(InSourceStaticMesh, DynamicMesh, OutErrorMessage, Options))
		{
			return EImportResult::InvalidMeshData;
		}
	}

	const auto ReturnWithDebugMesh = [&OutCollection](const UE::Geometry::FDynamicMesh3& DynamicMesh)->EImportResult
	{
		FGeometryCollection MeshGeomCollection;
		UE::Geometry::FGeometryCollectionToDynamicMeshes::FToCollectionOptions Options2;
		UE::Geometry::FGeometryCollectionToDynamicMeshes::AppendMeshToCollection(MeshGeomCollection, DynamicMesh, FTransform::Identity, Options2);

		FManagedArrayCollection MeshArrayCollection;
		MeshGeomCollection.CopyTo(&OutCollection);

		return EImportResult::Success;
	};

	if (InOptions.DebugState == FImportOptions::EDebugState::InitialMesh)
	{
		return ReturnWithDebugMesh(DynamicMesh);
	}
	
	if (!FilterTrianglesUsingMaterials(DynamicMesh, InSourceStaticMesh, InOptions.MaterialsToKeep))
	{
		return EImportResult::InvalidMaterialFilter;
	}
	
	if (InOptions.DebugState == FImportOptions::EDebugState::KeepMaterial)
	{
		return ReturnWithDebugMesh(DynamicMesh);
	}

	ComputeNormals(DynamicMesh);
	if (InOptions.DebugState == FImportOptions::EDebugState::ComputeNormals)
	{
		return ReturnWithDebugMesh(DynamicMesh);
	}

	const UE::Geometry::FDynamicMesh3 ReferenceMesh = DynamicMesh;
	VertexScaleAttributeDefinition.AttachAttribute(DynamicMesh);

	ComputeVerticesCenterAndRadius(DynamicMesh);
	if (InOptions.DebugState == FImportOptions::EDebugState::ComputeVerticesCenterAndRadius)
	{
		VertexScaleAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		return ReturnWithDebugMesh(DynamicMesh);
	}

	FuseToAttributeDefinition.AttachAttribute(DynamicMesh);
	FillerVertexAttributeDefinition.AttachAttribute(DynamicMesh);

	CollapseBranchesToLine(DynamicMesh);
	if (InOptions.DebugState == FImportOptions::EDebugState::CollapseBranchesToLine)
	{
		FuseToAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		VertexScaleAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		return ReturnWithDebugMesh(DynamicMesh);
	}

	EndPointAttributeDefinition.AttachAttribute(DynamicMesh);

	FindEndPoints(DynamicMesh);
	if (InOptions.DebugState == FImportOptions::EDebugState::FindEndPoints)
	{
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		return ReturnWithDebugMesh(DynamicMesh);
	}

	ConnectBranchesToParent(DynamicMesh);
	if (InOptions.DebugState == FImportOptions::EDebugState::ConnectBranchesToParent)
	{
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		return ReturnWithDebugMesh(DynamicMesh);	
	}

	RootPointAttributeDefinition.AttachAttribute(DynamicMesh);
	FindRootPoints(DynamicMesh);
	if (InOptions.DebugState == FImportOptions::EDebugState::FindRootPoints)
	{
		RootPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		EndPointAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		return ReturnWithDebugMesh(DynamicMesh);
	}
	
	LengthFromRootAttributeDefinition.AttachAttribute(DynamicMesh);

	ComputeLengthFromRoot(DynamicMesh);
	if (InOptions.DebugState == FImportOptions::EDebugState::ComputeLengthFromRoot)
	{
		LengthFromRootAttributeDefinition.CopyAttributeToCollection(DynamicMesh, OutCollection);
		return ReturnWithDebugMesh(DynamicMesh);
	}

	const static auto Debug_AddBranchCurvesToCollection = [](
		FManagedArrayCollection& InCollection, 
		const TArray<TArray<int32>>& BranchCurves, 
		const TFunction<FVector3f(int32)>& GetVertexPosFunc)
	{
		const static FName BranchCurveGroupName = TEXT("BranchCurves");
		const static FName CurveAttributeName = TEXT("Curve");

		InCollection.AddGroup(BranchCurveGroupName);
		InCollection.AddElements(BranchCurves.Num(), BranchCurveGroupName);

		TManagedArray<TArray<FVector3f>>& CurveAttribute = InCollection.AddAttribute<TArray<FVector3f>>(CurveAttributeName, BranchCurveGroupName);
		for (int32 i = 0; i < BranchCurves.Num(); ++i)
		{
			const TArray<int32>& BranchCurve = BranchCurves[i];
			CurveAttribute[i].Reserve(BranchCurve.Num());
			for (int32 VertexIndex : BranchCurve)
			{
				CurveAttribute[i].Add(GetVertexPosFunc(VertexIndex));
			}
		}
	};

	TArray<TArray<int32>> BranchCurves;
	DrawBranchCurves(DynamicMesh, BranchCurves);
	if (InOptions.DebugState == FImportOptions::EDebugState::DrawBranchCurves)
	{
		Debug_AddBranchCurvesToCollection(OutCollection, BranchCurves, [&](int32 VertexIndex) { return FVector3f(DynamicMesh.GetVertex(VertexIndex)); });
		return ReturnWithDebugMesh(ReferenceMesh);
	}

	RemoveBranchCurveOverlaps(DynamicMesh, BranchCurves);
	if (InOptions.DebugState == FImportOptions::EDebugState::RemoveBranchCurveOverlaps)
	{
		Debug_AddBranchCurvesToCollection(OutCollection, BranchCurves, [&](int32 VertexIndex) { return FVector3f(DynamicMesh.GetVertex(VertexIndex)); });
		return ReturnWithDebugMesh(ReferenceMesh);
	}

	TArray<FVector3f> Points;
	TArray<float> PointsRadii;
	TArray<TArray<int32>> BranchPointIndices;
	ExtractBranchesFromBranchCurves(DynamicMesh, BranchCurves, Points, PointsRadii, BranchPointIndices);
	if (InOptions.DebugState == FImportOptions::EDebugState::ExtractBranches)
	{
		const static FName PointsGroupName = TEXT("Points");
		const static FName PositionAttributeName = TEXT("Position");
		const static FName ScaleAttributeName = TEXT("Scale");

		OutCollection.AddGroup(PointsGroupName);
		OutCollection.AddElements(Points.Num(), PointsGroupName);

		TManagedArray<FVector3f>& PositionAttribute = OutCollection.AddAttribute<FVector3f>(PositionAttributeName, PointsGroupName);
		TManagedArray<float>& ScaleAttribute = OutCollection.AddAttribute<float>(ScaleAttributeName, PointsGroupName);
		for (int32 i = 0; i < Points.Num(); ++i)
		{
			PositionAttribute[i] = Points[i];
			ScaleAttribute[i] = PointsRadii[i];
		}

		Debug_AddBranchCurvesToCollection(OutCollection, BranchPointIndices, [&](int32 VertexIndex) { return FVector3f(Points[VertexIndex]); });

		return ReturnWithDebugMesh(ReferenceMesh);
	}

	FPVPlantDescription PlantDescription;
	PlantDescription.BranchHierarchy = PV::Import::Helper::CreateBranchHierarchyFromPoints(Points, PointsRadii, BranchPointIndices);
	
	if (!PV::Import::Helper::GenerateGrowthDataFromPlantDescription(OutCollection, PlantDescription))
	{
		return EImportResult::FailedToGenerateGrowthData;
	}

	return EImportResult::Success;
}