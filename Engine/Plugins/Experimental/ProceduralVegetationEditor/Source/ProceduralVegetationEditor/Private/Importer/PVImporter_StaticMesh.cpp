// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVImporter_StaticMesh.h"
#include "ProceduralVegetationEditorModule.h"

#include "ProceduralVegetationPreset.h"
#include "PVPlantDescription.h"
#include "Helpers/PVUtilities.h"
#include "PVImportHelpers.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/StaticMesh.h"
#include "Parameterization/MeshDijkstra.h"
#include "SphereTypes.h"
#include "ConversionUtils/SceneComponentToDynamicMesh.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Selections/MeshConnectedComponents.h"

namespace PV::Import::StaticMesh::Internal
{
	const static FName PScaleAttributeName = TEXT("pscale");
	const static FName FuseToAttributeName = TEXT("fuseTo");
	const static FName StartGroupAttributeName = TEXT("End_Grp");
	const static FName EndGroupAttributeName = TEXT("Start_Grp");
	const static FName SeedAttributeName = TEXT("seed");
	const static FName SeedZPosAttributeName = TEXT("seed_Z_pos");
	const static FName DistAttributeName = TEXT("dist");

	typedef UE::Geometry::TDynamicMeshVertexAttribute<float, 1> FPScaleAttribute;
	typedef UE::Geometry::TDynamicMeshVertexAttribute<int32, 1> FFuseToAttribute;
	typedef UE::Geometry::TDynamicMeshVertexAttribute<bool, 1> FStartGroupAttribute;
	typedef UE::Geometry::TDynamicMeshVertexAttribute<bool, 1> FEndGroupAttribute;
	typedef UE::Geometry::TDynamicMeshVertexAttribute<bool, 1> FSeedAttribute;
	typedef UE::Geometry::TDynamicMeshVertexAttribute<float, 1> FSeedZPosAttribute;
	typedef UE::Geometry::TDynamicMeshVertexAttribute<float, 1> FDistAttribute;

	template<typename T> 
	T* GetAttachedAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh, FName AttributeName)
	{
		if (DynamicMesh.HasAttributes() && DynamicMesh.Attributes()->HasAttachedAttribute(AttributeName))
		{
			return static_cast<T*>(DynamicMesh.Attributes()->GetAttachedAttribute(AttributeName));
		}
		return nullptr;
	}

	template<typename T>
	const T* GetAttachedAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh, FName AttributeName)
	{
		if (DynamicMesh.HasAttributes() && DynamicMesh.Attributes()->HasAttachedAttribute(AttributeName))
		{
			return static_cast<const T*>(DynamicMesh.Attributes()->GetAttachedAttribute(AttributeName));
		}
		return nullptr;
	}

	template<typename AttribType>
	void AttachVertexAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh, FName AttributeName)
	{
		using namespace UE::Geometry;

		if (!DynamicMesh.HasAttributes())
		{
			DynamicMesh.EnableAttributes();
		}

		check(!DynamicMesh.Attributes()->HasAttachedAttribute(AttributeName));

		auto* Attribute = new AttribType(&DynamicMesh);
		Attribute->Initialize();
		DynamicMesh.Attributes()->AttachAttribute(AttributeName, Attribute);
	}

	template<typename T>
	void CopyAttachedVertexAttributeToCollection(const UE::Geometry::FDynamicMesh3& DynamicMesh, FManagedArrayCollection& OutCollection, FName AttributeName)
	{
		if (!DynamicMesh.HasAttributes() || !DynamicMesh.Attributes()->HasAttachedAttribute(AttributeName))
		{
			return;
		}

		const static FName DebugVertexGroup = *FString::Printf(TEXT("%s_Debug"), *FGeometryCollection::VerticesGroup.ToString());

		if (!OutCollection.HasGroup(DebugVertexGroup))
		{
			OutCollection.AddGroup(DebugVertexGroup);
			OutCollection.AddElements(DynamicMesh.VertexCount(), DebugVertexGroup);

			auto& DebugVertexPositionAttribute = OutCollection.AddAttribute<FVector3f>(FGeometryCollection::VertexPositionAttribute, DebugVertexGroup);
			for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
			{
				DebugVertexPositionAttribute[VertexIndex] = FVector3f(DynamicMesh.GetVertex(VertexIndex));
			}
		}

		auto* AttachedAttribute = Internal::GetAttachedAttribute<UE::Geometry::TDynamicMeshVertexAttribute<T, 1>>(DynamicMesh, AttributeName);

		TManagedArray<T>& CollectionAttribute = OutCollection.AddAttribute<T>(AttributeName, DebugVertexGroup);
		for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
		{
			T Value;
			AttachedAttribute->GetValue(VertexIndex, &Value);
			CollectionAttribute[VertexIndex] = Value;
		}
	}

	FPScaleAttribute* GetPScaleAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<FPScaleAttribute>(DynamicMesh, PScaleAttributeName); }
	const FPScaleAttribute* GetPScaleAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<const FPScaleAttribute>(DynamicMesh, PScaleAttributeName); }
	
	FFuseToAttribute* GetFuseToAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<FFuseToAttribute>(DynamicMesh, FuseToAttributeName); }
	const FFuseToAttribute* GetFuseToAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<const FFuseToAttribute>(DynamicMesh, FuseToAttributeName); }
	
	FStartGroupAttribute* GetStartGroupAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<FStartGroupAttribute>(DynamicMesh, StartGroupAttributeName); }
	const FStartGroupAttribute* GetStartGroupAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<const FStartGroupAttribute>(DynamicMesh, StartGroupAttributeName); }
	
	FEndGroupAttribute* GetEndGroupAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<FEndGroupAttribute>(DynamicMesh, EndGroupAttributeName); }
	const FEndGroupAttribute* GetEndGroupAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<const FEndGroupAttribute>(DynamicMesh, EndGroupAttributeName); }
	
	FSeedAttribute* GetSeedAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<FSeedAttribute>(DynamicMesh, SeedAttributeName); }
	const FSeedAttribute* GetSeedAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<const FSeedAttribute>(DynamicMesh, SeedAttributeName); }
	
	FSeedZPosAttribute* GetSeedZPosAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<FSeedZPosAttribute>(DynamicMesh, SeedZPosAttributeName); }
	const FSeedZPosAttribute* GetSeedZPosAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<const FSeedZPosAttribute>(DynamicMesh, SeedZPosAttributeName); }
	
	FDistAttribute* GetDistAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<FDistAttribute>(DynamicMesh, DistAttributeName); }
	const FDistAttribute* GetDistAttribute(const UE::Geometry::FDynamicMesh3& DynamicMesh) { return GetAttachedAttribute<const FDistAttribute>(DynamicMesh, DistAttributeName); }

	void AttachPScaleAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { AttachVertexAttribute<FPScaleAttribute>(DynamicMesh, PScaleAttributeName); }
	void AttachFuseToAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { AttachVertexAttribute<FFuseToAttribute>(DynamicMesh, FuseToAttributeName); }
	void AttachStartGroupAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { AttachVertexAttribute<FStartGroupAttribute>(DynamicMesh, StartGroupAttributeName); }
	void AttachEndGroupAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { AttachVertexAttribute<FEndGroupAttribute>(DynamicMesh, EndGroupAttributeName); }
	void AttachSeedAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { AttachVertexAttribute<FSeedAttribute>(DynamicMesh, SeedAttributeName); }
	void AttachSeedZPosAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { AttachVertexAttribute<FSeedZPosAttribute>(DynamicMesh, SeedZPosAttributeName); }
	void AttachDistAttribute(UE::Geometry::FDynamicMesh3& DynamicMesh) { AttachVertexAttribute<FDistAttribute>(DynamicMesh, DistAttributeName); }

	void RemoveUnusedVertices(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::OrphanRemoval);

		DynamicMesh.RemoveUnusedVertices();
		DynamicMesh.CompactInPlace();
	}

	void KeepMaterial(UE::Geometry::FDynamicMesh3& DynamicMesh, int32 MaterialIndexToKeep)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::KeepMaterial);

		if (MaterialIndexToKeep == INDEX_NONE)
		{
			return;
		}

		UE::Geometry::FDynamicMeshAttributeSet* MeshAttributeSet = DynamicMesh.Attributes();
		UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDAttribute = MeshAttributeSet ? MeshAttributeSet->GetMaterialID() : nullptr;
		
		if (!MaterialIDAttribute)
		{
			return;
		}

		for (int32 TriangleID : DynamicMesh.TriangleIndicesItr())
		{
			const int32 MaterialID = MaterialIDAttribute->GetValue(TriangleID);
			if (MaterialID != MaterialIndexToKeep)
			{
				DynamicMesh.RemoveTriangle(TriangleID);
			}
		}

		RemoveUnusedVertices(DynamicMesh);
	}

	void ComputeNormals(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::ComputeNormals);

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

	void AverageNormals(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		// This takes the normals of each vertex instance and averages them onto the vertex (or point as it's called in Houdini)
		// This one seems more important than the rest for getting any good results

		// TODO: Not super important for now, do later
	}

	void SmoothNormalsWithLengthPreservation(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		// TODO: Has minimal impact on the final result, can wait with this
	}

	void GetSpherical_Internal(UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::GetSpherical_Internal);

		using namespace UE::Geometry;

		TSet<int32> UniqueVertexIndices;
		UniqueVertexIndices.Reserve(TriangleIds.Num() * 3);
		for (int32 tid : TriangleIds)
		{
			const FIndex3i VertexIndices = DynamicMesh.GetTriangle(tid);
			UniqueVertexIndices.Add(VertexIndices[0]);
			UniqueVertexIndices.Add(VertexIndices[1]);
			UniqueVertexIndices.Add(VertexIndices[2]);
		}

		const TArray<int32> ComponentVertexIndices = UniqueVertexIndices.Array();

		FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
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

		TArray<float> PScales;
		PScales.SetNum(ComponentVertexIndices.Num());

		for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
		{
			const int32 VertexIndex = ComponentVertexIndices[i];
			const FVector& VertexPosition = DynamicMesh.GetVertex(VertexIndex);
			const FVector VertexNormal = FVector(DynamicMesh.GetVertexNormal(VertexIndex));

			NewVertexPositions[i] = VertexPosition;
			PScales[i] = 0.5;

			/*if (VertexNormal.Size() < 0.5) // TODO: Re-visit once we avg normals
			{
				continue;
			}
			
			VertexNormal.Normalize();
			*/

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

			const FDistPoint3Triangle3d Query = TMeshQueries<FDynamicMesh3>::TriangleDistance(DynamicMesh, NearTriID, SphereCenter);
			const FVector& ClosestTrianglePoint = Query.ClosestTrianglePoint;
			const FVector ClosestTrianglePointNormal = DynamicMesh.GetTriBaryNormal(NearTriID, Query.TriangleBaryCoords[0], Query.TriangleBaryCoords[1], Query.TriangleBaryCoords[2]);

			const FVector CenterDir = (SphereCenter - ClosestTrianglePoint).GetSafeNormal();
			const double CenterDot = ClosestTrianglePointNormal.Dot(CenterDir);
			if (CenterDot > 0) 
			{ 
				continue; 
			}

			PScales[i] = FMath::Max(Radius, 0.01);
			NewVertexPositions[i] = SphereCenter;
		}

		FPScaleAttribute* PScaleAttribute = GetPScaleAttribute(DynamicMesh);
		check(PScaleAttribute != nullptr);

		for (int32 i = 0; i < ComponentVertexIndices.Num(); ++i)
		{
			const int32 VertexIndex = ComponentVertexIndices[i];
			DynamicMesh.SetVertex(VertexIndex, NewVertexPositions[i]);
			PScaleAttribute->SetValue(VertexIndex, &PScales[i]);
		}
	}

	void GetSpherical(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::GetSpherical);

		UE::Geometry::FMeshConnectedComponents ConnectedComponents(&DynamicMesh);
		ConnectedComponents.FindConnectedTriangles();

		ParallelFor(ConnectedComponents.Num(), [&](int32 Index)
		{
			Internal::GetSpherical_Internal(DynamicMesh, ConnectedComponents.GetComponent(Index).Indices);
		});
	}

	void BlurRadius(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		// TODO: Has smaller impact on the final result, can wait with this
	}
	
	void ExtractReductionCloud(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::ExtractReductionCloud);

		using namespace UE::Geometry;

		FPScaleAttribute* PScaleAttribute = GetPScaleAttribute(DynamicMesh);
		FFuseToAttribute* FuseToAttribute = GetFuseToAttribute(DynamicMesh);
		check(PScaleAttribute != nullptr);
		check(FuseToAttribute != nullptr);
		
		FDynamicMeshAABBTree3 DynamicMeshAABBTree(&DynamicMesh, false);
		DynamicMeshAABBTree.Build();

		const auto FindOverlappingVertices = [&](const FVector& Pos, float Radius)->TArray<int32>
		{
			TArray<int32> OutVertexIndices;
			OutVertexIndices.Reserve(DynamicMesh.VertexCount());

			const double RadiusSqr = Radius * Radius;

			FDynamicMeshAABBTree3::FTreeTraversal TreeTraversal;

			TreeTraversal.NextBoxF = [&](const FAxisAlignedBox3d& Box, int Depth)->bool
			{
				return Box.DistanceSquared(Pos) <= RadiusSqr;
			};

			TreeTraversal.NextTriangleF = [&](int32 TID)
			{
				const FIndex3i Triangle = DynamicMesh.GetTriangle(TID);
				for (int j = 0; j < 3; ++j)
				{
					double VertexDistSqr = DistanceSquared(DynamicMesh.GetVertex(Triangle[j]), Pos);
					if (VertexDistSqr <= RadiusSqr)
					{
						OutVertexIndices.AddUnique(Triangle[j]);
					}
				}
			};

			DynamicMeshAABBTree.DoTraversal(TreeTraversal);

			return OutVertexIndices;
		};

		TArray<int32> VertexIndices;
		VertexIndices.Reserve(DynamicMesh.VertexCount());
		for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
		{
			VertexIndices.Add(VertexIndex);
		}
		
		TArray<bool> Removed; 
		Removed.SetNumZeroed(DynamicMesh.MaxVertexID());
		
		TArray<bool> Checked;
		Checked.SetNumZeroed(DynamicMesh.MaxVertexID());
		
		TArray<float> Radii;
		Radii.SetNumUninitialized(DynamicMesh.MaxVertexID());
		
		for (int32 i = 0; i < VertexIndices.Num(); i++)
		{
			PScaleAttribute->GetValue(VertexIndices[i], &Radii[VertexIndices[i]]);
			Radii[VertexIndices[i]] *= 2.0;
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SortByRadius);
			VertexIndices.Sort([&](int32 A, int32 B) { return Radii[A] > Radii[B]; });
		}

		for (int i = 0; i < VertexIndices.Num(); i++)
		{
			const int32 VertexIndex = VertexIndices[i];

			if (Removed[VertexIndex])
			{ 
				continue; 
			}

			Checked[VertexIndex] = true;

			const FVector VertexPosition = DynamicMesh.GetVertex(VertexIndex);
			const float VertexRadius = Radii[VertexIndex];

			const TArray<int32> OverlappingVertices = FindOverlappingVertices(VertexPosition, VertexRadius);
			for (int j = 0; j < OverlappingVertices.Num(); j++)
			{
				const int32 OverlappingVertexIndex = OverlappingVertices[j];
				if (OverlappingVertexIndex == VertexIndex || Removed[OverlappingVertexIndex] || Checked[OverlappingVertexIndex])
				{
					continue;
				}

				const FVector OverlappingVertexPosition = DynamicMesh.GetVertex(OverlappingVertexIndex);
				const float OverlappingVertexRadius = Radii[OverlappingVertexIndex];
				const float OverBounds = OverlappingVertexRadius + VertexRadius;

				const FVector Dist = (OverlappingVertexPosition - VertexPosition).GetAbs() - OverBounds;
				if (Dist.X > 0 || Dist.Y > 0 || Dist.Z > 0)
				{
					continue;
				}

				Removed[OverlappingVertexIndex] = true;
				FuseToAttribute->SetValue(OverlappingVertexIndex, &VertexIndex);
			}

			PScaleAttribute->SetValue(VertexIndex, &VertexRadius);
			FuseToAttribute->SetValue(VertexIndex, &VertexIndex);
		}
	}
	
	void RadialFuse(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::RadialFuse);

		FFuseToAttribute* FuseToAttribute = GetFuseToAttribute(DynamicMesh);
		check(FuseToAttribute != nullptr);

		TArray<int32> TriangleIndices;
		TriangleIndices.Reserve(DynamicMesh.TriangleCount());
		for (int32 TID : DynamicMesh.TriangleIndicesItr())
		{
			TriangleIndices.Add(TID);
		}

		for (int i = 0; i < TriangleIndices.Num(); i++)
		{
			const int32 TriangleIndex = TriangleIndices[i];

			const UE::Geometry::FIndex3i VertexIndices = DynamicMesh.GetTriangle(TriangleIndex);
			
			TArray<int, TInlineAllocator<3>> NewTriangleIndices;
			for (int j = 0; j < 3; j++) 
			{
				int fuse_to;
				FuseToAttribute->GetValue(VertexIndices[j], &fuse_to);
				NewTriangleIndices.AddUnique(fuse_to);
			}

			DynamicMesh.RemoveTriangle(TriangleIndex, false);
			
			if (NewTriangleIndices.Num() == 2)
			{ 
				const FVector P1 = DynamicMesh.GetVertex(NewTriangleIndices[0]);
				const FVector P2 = DynamicMesh.GetVertex(NewTriangleIndices[1]);

				// Since we don't have edges for the Dynamic mesh we add a new vertex at the center of the edge, offset by a random vector
				const FVector P3 = ((P1 + P2) / 2) + (P1 - P2).GetSafeNormal().Cross(FVector::ForwardVector).Cross(FVector::UpVector);
				
				const int32 P3Index = DynamicMesh.AppendVertex(P3);
				DynamicMesh.AppendTriangle(NewTriangleIndices[0], NewTriangleIndices[1], P3Index);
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

		Internal::RemoveUnusedVertices(DynamicMesh);
	}
	
	void GroupPathPoints(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::GroupPathPoints);

		FStartGroupAttribute* StartGroupAttribute = GetStartGroupAttribute(DynamicMesh);
		FEndGroupAttribute* EndGroupAttribute = GetEndGroupAttribute(DynamicMesh);
		FSeedAttribute* SeedAttribute = GetSeedAttribute(DynamicMesh);
		FSeedZPosAttribute* SeedZPosAttribute = GetSeedZPosAttribute(DynamicMesh);
		check(StartGroupAttribute != nullptr);
		check(EndGroupAttribute != nullptr);
		check(SeedAttribute != nullptr);
		check(SeedZPosAttribute != nullptr);

		const UE::Geometry::FAxisAlignedBox3d BoxBounds = DynamicMesh.GetBounds();

		TArray<double> xComps;
		TArray<double> yComps;
		TArray<double> zComps;
		for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
		{
			const FVector VertexPosition = DynamicMesh.GetVertex(VertexIndex);
			
			const int32 EdgeCount = DynamicMesh.GetVtxEdgeCount(VertexIndex);
			check(EdgeCount > 0);

			xComps.Reset(EdgeCount);
			yComps.Reset(EdgeCount);
			zComps.Reset(EdgeCount);

			for (int32 EdgeID : DynamicMesh.VtxEdgesItr(VertexIndex))
			{
				const UE::Geometry::FIndex2i VertexIDs = DynamicMesh.GetEdgeV(EdgeID);
				const int32 OtherVertexID = VertexIDs.A == VertexIndex ? VertexIDs.B : VertexIDs.A;

				const FVector NeighbourVertexPosition = DynamicMesh.GetVertex(OtherVertexID);
				const FVector Dir = (NeighbourVertexPosition - VertexPosition).GetSafeNormal();
				xComps.Add(Dir.X);
				yComps.Add(Dir.Y);
				zComps.Add(Dir.Z);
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

			if (MaxDiff > 1.0)
			{
				continue;
			}

			const float Z = FMath::GetMappedRangeValueClamped(FVector2D(BoxBounds.Min.Z, BoxBounds.Max.Z), FVector2D(0, 1), VertexPosition.Z);
			const bool bIsEndGroup = Z > 0.1;
			const bool bIsStartGroup = !bIsEndGroup;

			StartGroupAttribute->SetValue(VertexIndex, &bIsStartGroup);
			EndGroupAttribute->SetValue(VertexIndex, &bIsEndGroup);
			SeedAttribute->SetValue(VertexIndex, &bIsStartGroup);
			SeedZPosAttribute->SetValue(VertexIndex, &Z);
		}
	}
	
	void ComputeDist(UE::Geometry::FDynamicMesh3& DynamicMesh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::ComputeDist);

		FStartGroupAttribute* StartGroupAttribute = GetStartGroupAttribute(DynamicMesh);
		FEndGroupAttribute* EndGroupAttribute = GetEndGroupAttribute(DynamicMesh);
		FDistAttribute* DistAttribute = GetDistAttribute(DynamicMesh);
		check(StartGroupAttribute != nullptr);
		check(EndGroupAttribute != nullptr);
		check(DistAttribute != nullptr);

		typedef UE::Geometry::TMeshDijkstra<UE::Geometry::FDynamicMesh3> FMeshDijkstra;
		FMeshDijkstra MeshDijkstra(&DynamicMesh);

		TArray<FMeshDijkstra::FSeedPoint> SeedPoints;

		for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
		{
			bool bIsStart = false;
			StartGroupAttribute->GetValue(VertexIndex, &bIsStart);

			if (bIsStart)
			{
				FMeshDijkstra::FSeedPoint& Seed = SeedPoints.AddDefaulted_GetRef();
				Seed.PointID = VertexIndex;
			}
		}

		for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
		{
			float Dist = 0;

			MeshDijkstra.ComputeToTargetPoint(SeedPoints, VertexIndex);

			TArray<int32> VertexPath;
			if (!MeshDijkstra.FindPathToNearestSeed(VertexIndex, VertexPath))
			{
				const bool FalseValue = false;
				EndGroupAttribute->SetValue(VertexIndex, &FalseValue);
			}
			else
			{
				// TODO: Is there a built-in function in TMeshDijkstra for this? Feels expensive to have to compute this for each point...
				for (int32 i = 0; i < VertexPath.Num() - 1; ++i)
				{
					int32 Vertex0ID = VertexPath[i];
					int32 Vertex1ID = VertexPath[i + 1];
					Dist += (DynamicMesh.GetVertex(Vertex0ID) - DynamicMesh.GetVertex(Vertex1ID)).Size();
				}
			}

			DistAttribute->SetValue(VertexIndex, &Dist);
		}
	}

	void DrawBranches(const UE::Geometry::FDynamicMesh3& DynamicMesh, TArray<TArray<int32>>& OutBranchCurves)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::DrawBranches);

		const FStartGroupAttribute* StartGroupAttribute = GetStartGroupAttribute(DynamicMesh);
		const FEndGroupAttribute* EndGroupAttribute = GetEndGroupAttribute(DynamicMesh);
		const FDistAttribute* DistAttribute = GetDistAttribute(DynamicMesh);
		check(StartGroupAttribute != nullptr);
		check(EndGroupAttribute != nullptr);
		check(DistAttribute != nullptr);

		const auto GetVertexNeighbours = [&](int32 VertexID)->TArray<int32>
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
		};

		const auto FindNextPoint = [&](int32 PointIndex, float MinDist)->int32
		{
			int32 OutNextPointIndex = INDEX_NONE;
			const TArray<int32> Neighbours = GetVertexNeighbours(PointIndex);
			for (int32 Neighbour : Neighbours)
			{
				float Dist = 0;
				DistAttribute->GetValue(Neighbour, &Dist);
				if (Dist > MinDist)
				{ 
					continue; 
				}
				MinDist = Dist;
				OutNextPointIndex = Neighbour;
			}
			return OutNextPointIndex;
		};

		const auto ExpandPointGroup = [&](const UE::Geometry::TDynamicMeshVertexAttribute<bool, 1>* GroupAttribute)->TArray<int32>
		{
			TArray<int32> OutVertexIndices;
			OutVertexIndices.Reserve(DynamicMesh.VertexCount());
			if (GroupAttribute == nullptr)
			{
				for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
				{
					OutVertexIndices.Add(VertexIndex);
				}
			}
			else
			{
				for (int32 VertexIndex : DynamicMesh.VertexIndicesItr())
				{
					bool bIsInGroup = false;
					GroupAttribute->GetValue(VertexIndex, &bIsInGroup);

					if (bIsInGroup)
					{
						OutVertexIndices.Add(VertexIndex);
					}
				}
			}

			return OutVertexIndices;
		};

		const TArray<int32> EndPoints = ExpandPointGroup(EndGroupAttribute);
		const TArray<int32> EtartPoints = ExpandPointGroup(StartGroupAttribute);
		
		for (int32 i = 0; i < EndPoints.Num(); i++)
		{
			int32 CurrentPointIndex = EndPoints[i];
			
			float MinDist = 0;
			DistAttribute->GetValue(CurrentPointIndex, &MinDist);
			
			TArray<int32> CurvePoints = { CurrentPointIndex };

			for (int j = 0; j < DynamicMesh.VertexCount(); j++)
			{
				const int32 NextPointIndex = FindNextPoint(CurrentPointIndex, MinDist);
				if (NextPointIndex == INDEX_NONE)
				{ 
					break; 
				}

				CurvePoints.Add(NextPointIndex);

				bool bIsStart = false;
				StartGroupAttribute->GetValue(NextPointIndex, &bIsStart);
				if (bIsStart)
				{ 
					break; 
				}

				CurrentPointIndex = NextPointIndex;
			}

			if (CurvePoints.Num() > 1)
			{
				OutBranchCurves.Add(MoveTemp(CurvePoints));
			}
		}
	}

	void RemoveOverlaps(const UE::Geometry::FDynamicMesh3& DynamicMesh, TArray<TArray<int32>>& InOutBranchCurves)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::RemoveOverlaps);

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
};

namespace PV::Import::StaticMesh::Internal2
{
	void ExtractBranchesFromBranchCurves(const UE::Geometry::FDynamicMesh3& DynamicMesh, 
		const TArray<TArray<int32>>& InBranchCurves, 
		TArray<FVector3f>& OutPoints, 
		TArray<float>& OutPointsRadii, 
		TArray<TArray<int32>>& OutBranchPointIndices
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::ExtractBranchesFromBranchCurves);

		const PV::Import::StaticMesh::Internal::FPScaleAttribute* PScaleAttribute = PV::Import::StaticMesh::Internal::GetPScaleAttribute(DynamicMesh);
		const PV::Import::StaticMesh::Internal::FStartGroupAttribute* EndGroupAttribute = PV::Import::StaticMesh::Internal::GetEndGroupAttribute(DynamicMesh);
		check(PScaleAttribute != nullptr);
		check(EndGroupAttribute != nullptr);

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
					
					bool bIsInEndGroup = false;
					EndGroupAttribute->GetValue(VertexIndex, &bIsInEndGroup);

					if (bIsInEndGroup)
					{
						OutPointsRadii.Add(0.01f);
					}
					else
					{
						float VertexRadius = 0;
						PScaleAttribute->GetValue(VertexIndex, &VertexRadius);
						OutPointsRadii.Add(VertexRadius);
					}

					VertexIndexToPointIndex.Add(VertexIndex, PointIndex);
				}
				else
				{
					PointIndex = *ExistingPointIndex;
				}

				Branch.Add(PointIndex);
			}
		}
	}
};

PV::Import::StaticMesh::EImportResult PV::Import::StaticMesh::ImportGrowthDataFromStaticMesh(const TSoftObjectPtr<UStaticMesh>& InSourceStaticMesh, FManagedArrayCollection& OutCollection, const FImportMeshOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::StaticMesh::ImportGrowthDataFromStaticMesh);

	UStaticMesh* StaticMesh = InSourceStaticMesh.LoadSynchronous();
	if (!StaticMesh)
	{
		return EImportResult::InvalidSourceMesh;
	}

	if (StaticMesh->IsCompiling())
	{
		return EImportResult::MeshNotReady;
	}

	UE::Geometry::FDynamicMesh3 DynamicMesh;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StaticMeshToDynamicMesh);

		FText OutErrorMessage;
		UE::Conversion::FStaticMeshConversionOptions Options;
		if (!UE::Conversion::StaticMeshToDynamicMesh(StaticMesh, DynamicMesh, OutErrorMessage, Options))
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

	if (InOptions.DebugState == FImportMeshOptions::EDebugState::InitialMesh)
	{
		return ReturnWithDebugMesh(DynamicMesh);
	}

	const int32 MaterialIndexToKeep = StaticMesh->GetMaterialIndex(InOptions.MaterialFilter);
	Internal::KeepMaterial(DynamicMesh, MaterialIndexToKeep); // For now we only allow filtering of one material. Could easily be extended to allow for multiple materials
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::KeepMaterial)
	{
		return ReturnWithDebugMesh(DynamicMesh);
	}

	Internal::ComputeNormals(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::ComputeNormals)
	{
		return ReturnWithDebugMesh(DynamicMesh);
	}

	const UE::Geometry::FDynamicMesh3 ReferenceMesh = DynamicMesh;
	Internal::AttachPScaleAttribute(DynamicMesh);
	Internal::AttachFuseToAttribute(DynamicMesh);
	Internal::AttachStartGroupAttribute(DynamicMesh);
	Internal::AttachEndGroupAttribute(DynamicMesh);
	Internal::AttachSeedAttribute(DynamicMesh);
	Internal::AttachSeedZPosAttribute(DynamicMesh);
	Internal::AttachDistAttribute(DynamicMesh);

	/*
	Internal::AverageNormals(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::AverageNormals)
	{
		return ReturnWithDebugMesh();
	}

	Internal::SmoothNormalsWithLengthPreservation(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::SmoothNormalsWithLengthPreservation)
	{
		return ReturnWithDebugMesh();
	}*/

	Internal::GetSpherical(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::GetSpherical)
	{
		Internal::CopyAttachedVertexAttributeToCollection<float>(DynamicMesh, OutCollection, Internal::PScaleAttributeName);
		return ReturnWithDebugMesh(DynamicMesh);
	}

	/*Internal::BlurRadius(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::BlurRadius)
	{
		return ReturnWithDebugMesh();
	}*/

	Internal::ExtractReductionCloud(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::ExtractReductionCloud)
	{
		Internal::CopyAttachedVertexAttributeToCollection<float>(DynamicMesh, OutCollection, Internal::PScaleAttributeName);
		Internal::CopyAttachedVertexAttributeToCollection<int32>(DynamicMesh, OutCollection, Internal::FuseToAttributeName);
		return ReturnWithDebugMesh(DynamicMesh);
	}

	Internal::RadialFuse(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::RadialFuse)
	{
		return ReturnWithDebugMesh(DynamicMesh);
	}

	Internal::GroupPathPoints(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::GroupPathPoints)
	{
		Internal::CopyAttachedVertexAttributeToCollection<bool>(DynamicMesh, OutCollection, Internal::StartGroupAttributeName);
		Internal::CopyAttachedVertexAttributeToCollection<bool>(DynamicMesh, OutCollection, Internal::EndGroupAttributeName);
		Internal::CopyAttachedVertexAttributeToCollection<bool>(DynamicMesh, OutCollection, Internal::SeedAttributeName);
		Internal::CopyAttachedVertexAttributeToCollection<float>(DynamicMesh, OutCollection, Internal::SeedZPosAttributeName);

		return ReturnWithDebugMesh(DynamicMesh);
	}
	
	Internal::ComputeDist(DynamicMesh);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::ComputeDist)
	{
		Internal::CopyAttachedVertexAttributeToCollection<float>(DynamicMesh, OutCollection, Internal::DistAttributeName);

		return ReturnWithDebugMesh(DynamicMesh);
	}

	const static auto AddBranchCurvesToCollecton = [](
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
	Internal::DrawBranches(DynamicMesh, BranchCurves);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::DrawBranches)
	{
		AddBranchCurvesToCollecton(OutCollection, BranchCurves, [&](int32 VertexIndex) { return FVector3f(DynamicMesh.GetVertex(VertexIndex)); });
		return ReturnWithDebugMesh(ReferenceMesh);
	}

	Internal::RemoveOverlaps(DynamicMesh, BranchCurves);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::RemoveOverlaps)
	{
		AddBranchCurvesToCollecton(OutCollection, BranchCurves, [&](int32 VertexIndex) { return FVector3f(DynamicMesh.GetVertex(VertexIndex)); });
		return ReturnWithDebugMesh(ReferenceMesh);
	}

	TArray<FVector3f> Points;
	TArray<float> PointsRadii;
	TArray<TArray<int32>> BranchPointIndices;
	Internal2::ExtractBranchesFromBranchCurves(DynamicMesh, BranchCurves, Points, PointsRadii, BranchPointIndices);
	if (InOptions.DebugState == FImportMeshOptions::EDebugState::ExtractBranches)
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

		AddBranchCurvesToCollecton(OutCollection, BranchPointIndices, [&](int32 VertexIndex) { return FVector3f(Points[VertexIndex]); });

		return ReturnWithDebugMesh(ReferenceMesh);
	}

	FPVPlantDescription PlantDescription;
	PlantDescription.BranchHierarchy = PV::Import::Helper::CreateBranchHierarchyFromPoints(Points, PointsRadii, BranchPointIndices);

	if (!PV::Import::Helper::GenerateGrowthDataFromPlantDescription(OutCollection, PlantDescription))
	{
		return PV::Import::StaticMesh::EImportResult::FailedToGenerateGrowthData;
	}

	return PV::Import::StaticMesh::EImportResult::Success;
}
