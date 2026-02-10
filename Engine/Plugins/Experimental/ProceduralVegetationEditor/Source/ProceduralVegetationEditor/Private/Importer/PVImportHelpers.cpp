// Copyright Epic Games, Inc. All Rights Reserved.
#include "PVImportHelpers.h"

#include "ProceduralVegetationPreset.h"
#include "PVDynamicMeshVertexAttribute.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "GeometryCollection/GeometryCollection.h"

#include "Helpers/PVAttributesHelper.h"

#include "Engine/StaticMesh.h"

namespace PV::DynamicMeshHelper
{
	static void ComputeLengthFromRoot(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		const FBooleanVertexAttribute& RootPointsAttribute,
		const FBooleanVertexAttribute& EndPointsAttribute,
		FFloatVertexAttribute& LengthFromRootAttribute,
		const TFunction<bool(int32)>& VertexFilterPredicate
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ComputeLengthFromRoot);

		// This algorithm starts at the root point and walks along every vertex, keeping track of its distance to the root point and stores that distance
		// in the LengthFromRootAttribute.

		for (int32 VertexID : DynamicMesh.VertexIndicesItr())
		{
			LengthFromRootAttribute.SetValue(VertexID, -1);
		}

		TArray<int32> SearchQueue;
		SearchQueue.Reserve(DynamicMesh.VertexCount());
		for (int32 VertexID : RootPointsAttribute.FindAllNonZero())
		{
			SearchQueue.Add(VertexID);
			LengthFromRootAttribute.SetValue(VertexID, 0);
		}

		while (SearchQueue.Num() > 0)
		{
			const int32& VertexID = SearchQueue.Pop(EAllowShrinking::No);

			const float PrevLengthFromRoot = LengthFromRootAttribute.GetValue(VertexID);
			const FVector PrevVertexPosition = DynamicMesh.GetVertex(VertexID);

			const TArray<int32> Neighbours = GetVertexNeighbours(DynamicMesh, VertexID);
			for (int32 NeighbourVertexID : Neighbours)
			{
				if (!EndPointsAttribute.GetValue(NeighbourVertexID) // Ingore vertex filter for end points as that means we've reached the end of the branch
					&& !VertexFilterPredicate(NeighbourVertexID))
				{
					continue;
				}

				const FVector VertexPosition = DynamicMesh.GetVertex(NeighbourVertexID);
				const float NewLengthFromRoot = PrevLengthFromRoot + (VertexPosition - PrevVertexPosition).Size();
				const float ExistingLengthFromRoot = LengthFromRootAttribute.GetValue(NeighbourVertexID);

				if (ExistingLengthFromRoot >= 0 
					&& ExistingLengthFromRoot <= NewLengthFromRoot)
				{
					// If we find a shorter path then we should ideally remove vertices from the queue
					// which are computing the distance using old values. 
					// The current algorithm will still produce correct results, but may compute a large number
					// of unecessary distances which will later be over-written when a closer path is found.
					continue;
				}

				LengthFromRootAttribute.SetValue(NeighbourVertexID, NewLengthFromRoot);

				SearchQueue.Insert(NeighbourVertexID, 0);
			}
		}
	}

	static void TraceBranches(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		const FFloatVertexAttribute& LengthFromRootAttribute,
		const FBooleanVertexAttribute& RootPointAttribute,
		const FBooleanVertexAttribute& EndPointAttribute,
		FIntVertexAttribute& NextBranchPointAttribute,
		const TFunction<bool(int32)>& VertexFilterPredicate
	)
	{
		using namespace PV::DynamicMeshHelper;

		TRACE_CPUPROFILER_EVENT_SCOPE(TraceBranches);

		for (int32 VertexID : DynamicMesh.VertexIndicesItr())
		{
			NextBranchPointAttribute.SetValue(VertexID, INDEX_NONE);
		}

		const auto FindNextPoint = [&](int32 PointIndex, float MinLengthFromRoot)->int32
		{
			int32 OutNextPointIndex = INDEX_NONE;
			const TArray<int32> Neighbours = GetVertexNeighbours(DynamicMesh, PointIndex);
			for (int32 Neighbour : Neighbours)
			{
				if (RootPointAttribute.GetValue(Neighbour))
				{
					OutNextPointIndex = Neighbour;
					break;
				}

				if (!VertexFilterPredicate(Neighbour))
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

			bHasProcessedVertex.Reset();
			bHasProcessedVertex.SetNumZeroed(DynamicMesh.MaxVertexID());

			while (true)
			{
				const int32 NextPointIndex = FindNextPoint(CurrentPointIndex, MinLengthFromRoot);
				if (NextPointIndex == INDEX_NONE)
				{
					break;
				}
				
				NextBranchPointAttribute.SetValue(CurrentPointIndex, NextPointIndex);

				if (NextBranchPointAttribute.GetValue(NextPointIndex) != INDEX_NONE
					|| RootPointAttribute.GetValue(NextPointIndex))
				{
					break;
				}

				if (!ensureMsgf(!bHasProcessedVertex[NextPointIndex], TEXT("Infinite loop detected")))
				{
					break;
				}

				bHasProcessedVertex[NextPointIndex] = true;

				CurrentPointIndex = NextPointIndex;
				MinLengthFromRoot = LengthFromRootAttribute.GetValue(CurrentPointIndex);
			}
		}
	}

	static void ExtractBranchHierarchies(
		const UE::Geometry::FDynamicMesh3& DynamicMesh,
		const FBooleanVertexAttribute& RootPointAttribute,
		const FBooleanVertexAttribute& EndPointAttribute,
		const FIntVertexAttribute& NextBranchPointAttribute,
		TArray<FMeshBranchHierarchy>& OutMeshBranchHierarchies
	)
	{
		using namespace PV::DynamicMeshHelper;

		TRACE_CPUPROFILER_EVENT_SCOPE(ExtractBranchHierarchies);

		TArray<bool> bProcessedVertices;
		bProcessedVertices.SetNumZeroed(DynamicMesh.MaxVertexID());

		const auto FindBestParentPoint = [&](int32 PrevVertexID, int32 VertexID, const TArray<int32>& NextPoints)
		{
			if (NextPoints.Num() == 1)
			{
				return NextPoints[0];
			}

			check(NextPoints.Num() > 0);

			const FVector3d& VertexPos = DynamicMesh.GetVertex(VertexID);
			const FVector3d& PrevVertexPos = DynamicMesh.GetVertex(PrevVertexID);
			const FVector3d ApicalDirection = (VertexPos - PrevVertexPos).GetSafeNormal();

			float BestDot = -1;
			int32 BestDotIndex = INDEX_NONE;
			for (int32 NextVertexID : NextPoints)
			{
				const FVector3d& NextVertexPos = DynamicMesh.GetVertex(NextVertexID);
				const FVector3d NextApicalDirection = (NextVertexPos - VertexPos).GetSafeNormal();
				const float Dot = FVector3d::DotProduct(ApicalDirection, NextApicalDirection);
				if (Dot > BestDot)
				{
					BestDot = Dot;
					BestDotIndex = NextVertexID;
				}
			}

			check(BestDotIndex != INDEX_NONE);
			return BestDotIndex;
		};

		const auto FindNextBranchPoints = [&](int32 VertexID)
		{
			TArray<int32> NextBranchPoints;
			const TArray<int32> Neighbours = GetVertexNeighbours(DynamicMesh, VertexID);

			for (int32 Neighbour : Neighbours)
			{
				if (NextBranchPointAttribute.GetValue(Neighbour) == VertexID
					&& !bProcessedVertices[Neighbour])
				{
					NextBranchPoints.Add(Neighbour);
				}
			}
			return NextBranchPoints;
		};

		const TFunction<void(int32, TArray<FMeshBranchHierarchy::FBranch>&)> TraceBranchesRecursive = [&](
			int32 VertexID, 
			TArray<FMeshBranchHierarchy::FBranch>& OutBranches
		)
		{
			const int32 BranchIndex = OutBranches.Num() - 1;
			OutBranches[BranchIndex].BranchPoints.Add(VertexID);
			
			bProcessedVertices[VertexID] = true;

			if (EndPointAttribute.GetValue(VertexID))
			{
				return;
			}

			const TArray<int32> NextBranchPoints = FindNextBranchPoints(VertexID);
			check(NextBranchPoints.Num() > 0);

			for (int32 NextVertexID : NextBranchPoints)
			{
				bProcessedVertices[NextVertexID] = true;
			}

			const int32 PrevVertexID = OutBranches[BranchIndex].BranchPoints.Last(1);
			const int32 NextBranchPointsIndex = FindBestParentPoint(PrevVertexID, VertexID, NextBranchPoints);
			
			TraceBranchesRecursive(NextBranchPointsIndex, OutBranches);

			for (int32 NextVertexID : NextBranchPoints)
			{
				if (NextVertexID != NextBranchPointsIndex)
				{
					FMeshBranchHierarchy::FBranch& NextBranch = OutBranches.AddDefaulted_GetRef();
					NextBranch.BranchPoints.Add(VertexID);
					NextBranch.ParentBranch = BranchIndex;

					TraceBranchesRecursive(NextVertexID, OutBranches);
				}
			}
		};

		const TArray<int32> RootPoints = RootPointAttribute.FindAllNonZero();
		OutMeshBranchHierarchies.Reserve(RootPoints.Num());

		for (const int32 RootPointIndex : RootPoints)
		{
			TArray<TArray<FMeshBranchHierarchy::FBranch>> BranchHierarchies;

			const TArray<int32> NextBranchPoints = FindNextBranchPoints(RootPointIndex);
			for (int32 NextVertexID : NextBranchPoints)
			{
				bProcessedVertices[NextVertexID] = true;
			}

			for (int32 NextVertexID : NextBranchPoints)
			{
				TArray<FMeshBranchHierarchy::FBranch>& Branches = BranchHierarchies.AddDefaulted_GetRef();
				FMeshBranchHierarchy::FBranch& RootBranch = Branches.AddDefaulted_GetRef();
				RootBranch.BranchPoints.Add(RootPointIndex);
				TraceBranchesRecursive(NextVertexID, Branches);
			}

			if (BranchHierarchies.Num() > 0)
			{
				// TODO: Handle multiple branches starting from root
				TArray<FMeshBranchHierarchy::FBranch>* BestBranches = Algo::MaxElement(
					BranchHierarchies, 
					[](const auto& A, const auto& B) { return A.Num() < B.Num(); }
				);
				OutMeshBranchHierarchies.Emplace(MoveTemp(*BestBranches));
			}
		}
	}

	

	const static TSet<FName> GeometryGroups = {
		FGeometryCollection::VerticesGroup,
		FGeometryCollection::FacesGroup,
		FGeometryCollection::GeometryGroup,
		FGeometryCollection::BreakingGroup,
		FGeometryCollection::MaterialGroup,
		FTransformCollection::TransformGroup,
		FTransformCollection::ConvexGroup
	};

	const static FName MaterialPathAttributeName("MaterialPath");

	static void AppendGeometryFromManagedArrayCollection(FGeometryCollection& InOutGeometryCollection, const FManagedArrayCollection& InManagedArrayCollection)
	{
		TArray<FName> GroupsToSkip;
		GroupsToSkip.Reserve(InManagedArrayCollection.GroupNames().Num());

		for (FName GroupName : InManagedArrayCollection.GroupNames())
		{
			if (!GeometryGroups.Contains(GroupName))
			{
				GroupsToSkip.Add(GroupName);
			}
		}

		FGeometryCollection GeometryCollection;
		InManagedArrayCollection.CopyTo(&GeometryCollection, GroupsToSkip);

		const auto* ExistingMaterialPathsAttribute = InOutGeometryCollection.FindAttribute<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
		const int32 NumExistingMaterials = ExistingMaterialPathsAttribute ? ExistingMaterialPathsAttribute->Num() : 1;
		const bool bHasCopiedGeometry = InOutGeometryCollection.AppendGeometry(GeometryCollection, NumExistingMaterials, false) != INDEX_NONE;

		// Copy materials. Ideally we'd want to re-use materials where possible, but given this is for debugging we just assign 
		// one material per mesh.
		if (bHasCopiedGeometry)
		{
			if (!InOutGeometryCollection.HasGroup(FGeometryCollection::MaterialGroup))
			{
				InOutGeometryCollection.AddGroup(FGeometryCollection::MaterialGroup);
			}

			auto* MaterialPathsAttributeToCopy = GeometryCollection.FindAttribute<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
			const int32 NumMaterialsToCopy = MaterialPathsAttributeToCopy ? MaterialPathsAttributeToCopy->Num() : 1;
			InOutGeometryCollection.Resize(NumExistingMaterials + NumMaterialsToCopy, FGeometryCollection::MaterialGroup);

			if (MaterialPathsAttributeToCopy)
			{
				auto* MaterialPathsAttribute = InOutGeometryCollection.FindOrAddAttributeTyped<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
				for (int32 i = NumExistingMaterials; i < NumExistingMaterials + NumMaterialsToCopy; ++i)
				{
					const int32 MaterialIndexToCopy = i - NumExistingMaterials;
					if (MaterialPathsAttributeToCopy->IsValidIndex(MaterialIndexToCopy))
					{
						(*MaterialPathsAttribute)[i] = (*MaterialPathsAttributeToCopy)[MaterialIndexToCopy];
					}
				}
			}
		}
	}

	static void SetManagedArrayCollectionGeometry(const FGeometryCollection& InGeometryCollection, FManagedArrayCollection& InOutManagedArrayCollection)
	{
		for (const FName GroupName : GeometryGroups)
		{
			InOutManagedArrayCollection.RemoveGroup(GroupName);
		}

		InGeometryCollection.CopyTo(&InOutManagedArrayCollection);
	}
}

const auto PV::DynamicMeshHelper::VertexScaleAttributeDefinition     = MakeUnique<PV::TDynamicMeshVertexAttributeDefinition<float>>(TEXT("VertexScale"));
const auto PV::DynamicMeshHelper::EndPointAttributeDefinition        = MakeUnique<PV::TDynamicMeshVertexAttributeDefinition<bool>>(TEXT("EndPoint"));
const auto PV::DynamicMeshHelper::RootPointAttributeDefinition       = MakeUnique<PV::TDynamicMeshVertexAttributeDefinition<bool>>(TEXT("RootPoint"));
const auto PV::DynamicMeshHelper::LengthFromRootAttributeDefinition  = MakeUnique<PV::TDynamicMeshVertexAttributeDefinition<float>>(TEXT("LengthFromRoot"));
const auto PV::DynamicMeshHelper::NextBranchPointAttributeDefinition = MakeUnique<PV::TDynamicMeshVertexAttributeDefinition<int32>>(TEXT("NextBranchPoint"));

void PV::DynamicMeshHelper::AddDynamicMeshToCollection(const UE::Geometry::FDynamicMesh3& DynamicMesh, FManagedArrayCollection& InOutCollection, const FTransform& Offset)
{
	FGeometryCollection MeshGeomCollection;

	UE::Geometry::FGeometryCollectionToDynamicMeshes::FToCollectionOptions Options2;
	UE::Geometry::FGeometryCollectionToDynamicMeshes::AppendMeshToCollection(MeshGeomCollection, DynamicMesh, Offset, Options2);

	AppendGeometryFromManagedArrayCollection(MeshGeomCollection, InOutCollection);
	SetManagedArrayCollectionGeometry(MeshGeomCollection, InOutCollection);
}

void PV::DynamicMeshHelper::AddBranchHierarchiesToCollection(const TArray<FPVBranchHierarchyDescription>& BranchHierarchyDescriptions, FManagedArrayCollection& OutCollection)
{
	const static FName CurveAttributeName = TEXT("Curve");
	const static FName BranchCurvesGroupName = TEXT("BranchCurves");
	OutCollection.AddGroup(BranchCurvesGroupName);
	int32 AttributeIndex = 0;
	for (const FPVBranchHierarchyDescription& BranchHierarchy : BranchHierarchyDescriptions)
	{
		OutCollection.AddElements(BranchHierarchy.Branches.Num(), BranchCurvesGroupName);

		TManagedArray<TArray<FVector3f>>& CurveAttribute = *OutCollection.FindOrAddAttributeTyped<TArray<FVector3f>>(CurveAttributeName, BranchCurvesGroupName);
		for (int32 i = 0; i < BranchHierarchy.Branches.Num(); ++i)
		{
			const FPVBranchDescription& Branch = BranchHierarchy.Branches[i];
			CurveAttribute[AttributeIndex].Reserve(Branch.PointIndices.Num());
			for (int32 VertexIndex : Branch.PointIndices)
			{
				CurveAttribute[AttributeIndex].Add(BranchHierarchy.Points[VertexIndex]);
			}
			AttributeIndex++;
		}
	}
}

TArray<int32> PV::DynamicMeshHelper::GetUniqueVertexIndices(const UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds)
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

TArray<int32> PV::DynamicMeshHelper::GetVertexNeighbours(const UE::Geometry::FDynamicMesh3& DynamicMesh, int32 VertexID)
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

TArray<int32> PV::DynamicMeshHelper::FindVerticesInRadius(const UE::Geometry::FDynamicMeshAABBTree3& DynamicMeshAABBTree, const FVector& Pos, float Radius)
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

void PV::DynamicMeshHelper::ComputeDynamicMeshBranchHierarchies(
	const UE::Geometry::FDynamicMesh3& DynamicMesh,
	const FBooleanVertexAttribute& RootPointsAttribute,
	const FBooleanVertexAttribute& EndPointsAttribute,
	const FFloatVertexAttribute& VertexScaleAttribute,
	FFloatVertexAttribute& LengthFromRootAttribute,
	FIntVertexAttribute& NextBranchPointAttribute,
	const TFunction<bool(int32)>& VertexFilterPredicate,
	TArray<FMeshBranchHierarchy>& OutDynamicMeshBranchHierarchies
)
{
	ComputeLengthFromRoot(
		DynamicMesh,
		RootPointsAttribute,
		EndPointsAttribute,
		LengthFromRootAttribute,
		VertexFilterPredicate
	);

	TraceBranches(
		DynamicMesh,
		LengthFromRootAttribute,
		RootPointsAttribute,
		EndPointsAttribute,
		NextBranchPointAttribute,
		VertexFilterPredicate
	);

	ExtractBranchHierarchies(
		DynamicMesh,
		RootPointsAttribute,
		EndPointsAttribute,
		NextBranchPointAttribute,
		OutDynamicMeshBranchHierarchies
	);
}

void PV::DynamicMeshHelper::ConvertDynamicMeshBranchHierarchiesToBranchDescription(
	const UE::Geometry::FDynamicMesh3& DynamicMesh,
	const FFloatVertexAttribute& VertexScaleAttribute,
	const FBooleanVertexAttribute& EndPointAttribute,
	const TArray<FMeshBranchHierarchy>& InMeshBranchHierarchies,
	TArray<FPVBranchHierarchyDescription>& OutBranchHierarchyDescriptions
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ConvertMeshBranchHierarchiesToBranchDescription);

	for (const FMeshBranchHierarchy& BranchHierarchy : InMeshBranchHierarchies)
	{
		int32 MaxNrOfPoints = 0;
		for (const auto& Branch : BranchHierarchy.Branches)
		{
			MaxNrOfPoints += Branch.BranchPoints.Num();
		}

		FPVBranchHierarchyDescription& OutBranchHierarchy = OutBranchHierarchyDescriptions.AddDefaulted_GetRef();
		OutBranchHierarchy.Branches.Reserve(BranchHierarchy.Branches.Num());
		OutBranchHierarchy.Points.Reserve(MaxNrOfPoints);
		OutBranchHierarchy.PointsRadii.Reserve(MaxNrOfPoints);

		TMap<int32, int32> VertexIndexToPointIndex;
		VertexIndexToPointIndex.Reserve(MaxNrOfPoints);

		for (const FMeshBranchHierarchy::FBranch& Branch : BranchHierarchy.Branches)
		{
			FPVBranchDescription& OutBranchDescription = OutBranchHierarchy.Branches.AddDefaulted_GetRef();
			OutBranchDescription.ParentBranchIndex = Branch.ParentBranch;
			OutBranchDescription.BranchIndex = OutBranchHierarchy.Branches.Num() - 1;
			OutBranchDescription.PointIndices.Reserve(Branch.BranchPoints.Num());

			for (int32 i = 0; i < Branch.BranchPoints.Num(); ++i)
			{
				const int32 VertexIndex = Branch.BranchPoints[i];
				int32 PointIndex = INDEX_NONE;

				int32* ExistingPointIndex = VertexIndexToPointIndex.Find(VertexIndex);
				if (!ExistingPointIndex)
				{
					PointIndex = OutBranchHierarchy.Points.Add(FVector3f(DynamicMesh.GetVertex(VertexIndex)));

					const bool bIsEndPoint = EndPointAttribute.GetValue(VertexIndex);
					if (bIsEndPoint)
					{
						OutBranchHierarchy.PointsRadii.Add(0.01f);
					}
					else
					{
						const float VertexRadius = VertexScaleAttribute.GetValue(VertexIndex);
						OutBranchHierarchy.PointsRadii.Add(VertexRadius);
					}

					VertexIndexToPointIndex.Add(VertexIndex, PointIndex);
				}
				else
				{
					PointIndex = *ExistingPointIndex;
				}

				OutBranchDescription.PointIndices.Add(PointIndex);
			}
		}

		for (int32 i = 0; i < OutBranchHierarchy.Branches.Num(); ++i)
		{
			const FPVBranchDescription& BranchDescription = OutBranchHierarchy.Branches[i];
			if (BranchDescription.ParentBranchIndex != INDEX_NONE)
			{
				OutBranchHierarchy.Branches[BranchDescription.ParentBranchIndex].ChildBranchIndices.Add(i);
			}
			else
			{
				check(OutBranchHierarchy.RootBranchIndex == INDEX_NONE);
				OutBranchHierarchy.RootBranchIndex = i;
			}
		}
	}
}


FPVBranchHierarchyDescription::EValidateHierarchyResult FPVBranchHierarchyDescription::ValidateHierarchy() const
{
	if (!Branches.IsValidIndex(RootBranchIndex))
	{
		return EValidateHierarchyResult::InvalidRootBranchIndex;
	}
	
	if (Branches[RootBranchIndex].ParentBranchIndex != INDEX_NONE)
	{
		return EValidateHierarchyResult::InvalidRootBranchParentIndex;
	}
	
	for (int32 BranchIndex = 0; BranchIndex < Branches.Num(); BranchIndex++)
	{
		const FPVBranchDescription& Branch = Branches[BranchIndex];
		if (Branch.BranchIndex != BranchIndex)
		{
			return EValidateHierarchyResult::BranchIndexMismatch;
		}
		
		if (Branch.ParentBranchIndex != INDEX_NONE
			&& !Branches.IsValidIndex(Branch.ParentBranchIndex))
		{
			return EValidateHierarchyResult::InvalidParentBranchIndex;
		}
		
		if (Branch.ParentBranchIndex == INDEX_NONE
			&& RootBranchIndex != Branch.BranchIndex)
		{
			return EValidateHierarchyResult::InvalidRootBranchIndex;
		}
		
		for (int32 ChildBranchIndex : Branch.ChildBranchIndices)
		{
			if (!Branches.IsValidIndex(ChildBranchIndex))
			{
				return EValidateHierarchyResult::InvalidChildBranchIndex;
			}
		}
		
		for (int32 PointIndex : Branch.PointIndices)
		{
			if (!Points.IsValidIndex(PointIndex))
			{
				return EValidateHierarchyResult::InvalidPointIndex; 
			}
		}
	}

	TSet<int32> FoundBranches;
	FoundBranches.Reserve(Branches.Num());

	const TFunction<bool(int32)> WalkHierarchyRecursive = [&](int32 BranchIndex)->bool
	{
		bool bAlreadyAdded = false;
		FoundBranches.Add(BranchIndex, &bAlreadyAdded);

		if (bAlreadyAdded)
		{
			return false;
		}

		for (int32 ChildIndex : Branches[BranchIndex].ChildBranchIndices)
		{
			if (!WalkHierarchyRecursive(ChildIndex))
			{
				return false;
			}
		}

		return true;
	};

	if (!WalkHierarchyRecursive(RootBranchIndex))
	{
		return EValidateHierarchyResult::CircularHierarchy;
	}

	if (FoundBranches.Num() != Branches.Num())
	{
		return EValidateHierarchyResult::DisjointedHierarchy;
	}

	return EValidateHierarchyResult::Success;
}

void PV::ImportHelper::CreateEmptyGrowthData(FManagedArrayCollection& OutCollection, int32 NumBranchPoints, int32 NumFoliagePoints, int32 NumBranches, int32 NumFoliageMeshes)
{
	// PointGroup
	OutCollection.AddGroup(PV::GroupNames::PointGroup);
	OutCollection.AddElements(NumBranchPoints, PV::GroupNames::PointGroup);
	FPointPositionAttribute::AddAttribute(OutCollection, FVector3f::ZeroVector);
	FPointLengthFromRootAttribute::AddAttribute(OutCollection, 0);
	FPointLengthFromSeedAttribute::AddAttribute(OutCollection, 0);
	FPointScaleGradientAttribute::AddAttribute(OutCollection, 0);
	FPointHullGradientAttribute::AddAttribute(OutCollection, 0);
	FPointMainTrunkGradientAttribute::AddAttribute(OutCollection, 0);
	FPointGroundGradientAttribute::AddAttribute(OutCollection, 0);
	FPointScaleAttribute::AddAttribute(OutCollection, 0.f);
	FBudDirectionAttribute::AddAttribute(OutCollection);
	FBudStatusAttribute::AddAttribute(OutCollection);
	FBudLateralMeristemAttribute::AddAttribute(OutCollection);
	FPointBranchGradientAttribute::AddAttribute(OutCollection, 0);
	FBudHormoneLevelsAttribute::AddAttribute(OutCollection);
	FPointPlantGradientAttribute::AddAttribute(OutCollection, 0);
	FPointBudNumberAttribute::AddAttribute(OutCollection, 0);
	FPointNjordPixelIndexAttribute::AddAttribute(OutCollection, 0);
	FBudLightDetectedAttribute::AddAttribute(OutCollection);
	FBudDevelopmentAttribute::AddAttribute(OutCollection);

	// BranchGroup
	OutCollection.AddGroup(PV::GroupNames::BranchGroup);
	OutCollection.AddElements(NumBranches, PV::GroupNames::BranchGroup);
	FBranchParentsAttribute::AddAttribute(OutCollection);
	FBranchChildrenAttribute::AddAttribute(OutCollection);
	FBranchPointsAttribute::AddAttribute(OutCollection);
	FBranchNumberAttribute::AddAttribute(OutCollection, 0);
	FBranchSourceBudNumberAttribute::AddAttribute(OutCollection, 0);
	FBranchHierarchyNumberAttribute::AddAttribute(OutCollection, 0);
	FBranchParentNumberAttribute::AddAttribute(OutCollection, 0);
	FBranchPlantNumberAttribute::AddAttribute(OutCollection, 0);
	FBranchFoliageIDsAttribute::AddAttribute(OutCollection);

	// FoliageNamesGroup
	OutCollection.AddGroup(PV::GroupNames::FoliageNamesGroup);
	OutCollection.AddElements(NumFoliageMeshes, PV::GroupNames::FoliageNamesGroup);
	FFoliageNameAttribute::AddAttribute(OutCollection, TEXT(""));
	
	// FoliageGroup
	OutCollection.AddGroup(PV::GroupNames::FoliageGroup);
	OutCollection.AddElements(NumFoliagePoints, PV::GroupNames::FoliageGroup);
	FFoliageNameIDAttribute::AddAttribute(OutCollection, 0);
	FFoliageBranchIDAttribute::AddAttribute(OutCollection, 0);
	FFoliagePivotPointAttribute::AddAttribute(OutCollection, FVector3f::ZeroVector);
	FFoliageUpVectorAttribute::AddAttribute(OutCollection, FVector3f::ZeroVector);
	FFoliageNormalVectorAttribute::AddAttribute(OutCollection, FVector3f::ZeroVector);
	FFoliageScaleAttribute::AddAttribute(OutCollection, 0);
	FFoliageLengthFromRootAttribute::AddAttribute(OutCollection, 0);
	FFoliageParentBoneIDAttribute::AddAttribute(OutCollection, 0);

	// DetailsGroup
	OutCollection.AddGroup(PV::GroupNames::DetailsGroup);
	OutCollection.AddElements(1, PV::GroupNames::DetailsGroup);
	FDetailFoliagePathAttribute::AddAttribute(OutCollection, TEXT(""));
	FDetailTrunkMaterialPathAttribute::AddAttribute(OutCollection, TEXT(""));
	FDetailTrunkURangeAttribute::AddAttribute(OutCollection, { });
	FDetailLeafPhyllotaxyAttribute::AddAttribute(OutCollection, { 0, 200, 50, 1, 1, 0, 0, 0 });
}

void PV::ImportHelper::FillAttributesFromBranchHierarchy(
	FManagedArrayCollection& OutCollection,
	TArrayView<const FPVBranchHierarchyDescription> InBranchHierarchies
)
{
	FillAttributesFromBranchHierarchy(
		FPointPositionAttribute::GetAttribute(OutCollection),
		FPointScaleAttribute::GetAttribute(OutCollection),
		FBranchPointsAttribute::GetAttribute(OutCollection),
		FBranchParentsAttribute::GetAttribute(OutCollection),
		FBranchChildrenAttribute::GetAttribute(OutCollection),
		FBranchParentNumberAttribute::GetAttribute(OutCollection),
		FBranchNumberAttribute::GetAttribute(OutCollection),
		FBranchHierarchyNumberAttribute::GetAttribute(OutCollection),
		FBranchPlantNumberAttribute::GetAttribute(OutCollection),
		InBranchHierarchies
	);
}

void PV::ImportHelper::FillAttributesFromBranchHierarchy(
	PV::FPointPositionAttributeView PointPositionAttribute,
	PV::FPointScaleAttributeView PointScaleAttribute,
	PV::FBranchPointsAttributeView BranchPointsAttribute,
	PV::FBranchParentsAttributeView BranchParentsAttribute,
	PV::FBranchChildrenAttributeView BranchChildrenAttribute,
	PV::FBranchParentNumberAttributeView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeView BranchNumberAttribute,
	PV::FBranchHierarchyNumberAttributeView BranchHierarchyNumberAttribute,
	PV::FBranchPlantNumberAttributeView BranchPlantNumberAttribute,
	TArrayView<const FPVBranchHierarchyDescription> InBranchHierarchies
)
{
	const static auto BranchIndexToBranchNumber = [](int32 BranchIndex) 
	{ 
		// Branch Number is BranchIndex + 1 since branch with parent number 0 is a root in PVE and our root has parent index -1.
		return BranchIndex + 1; 
	}; 

	using FFillBranchesRecursive = TFunction<void(const FPVBranchHierarchyDescription&, int32, int32, int32, int32, int32)>;

	const FFillBranchesRecursive FillBranchesRecursive = [&](
		const FPVBranchHierarchyDescription& BranchHierarchy, 
		int32 PlantNumber,
		int32 BranchIndex,
		int32 AttributeBranchIndexOffset,
		int32 AttributePointIndexOffset,
		int32 Depth
	)
	{
		const FPVBranchDescription& Branch = BranchHierarchy.Branches[BranchIndex];

		const int32 AttributeRootBranchIndex = BranchHierarchy.RootBranchIndex + AttributeBranchIndexOffset;
		const int32 AttributeBranchIndex = BranchIndex + AttributeBranchIndexOffset;
		const int32 AttributeParentBranchIndex = Branch.ParentBranchIndex != INDEX_NONE
			? Branch.ParentBranchIndex + AttributeBranchIndexOffset
			: INDEX_NONE;

		TArray<int32> AttributeBranchPoints;
		AttributeBranchPoints.Reserve(Branch.PointIndices.Num());

		for (int32 i = 0; i < Branch.PointIndices.Num(); ++i)
		{
			const int32 AttributePointIndex = Branch.PointIndices[i] + AttributePointIndexOffset;
			AttributeBranchPoints.Add(AttributePointIndex);
		}
		BranchPointsAttribute[AttributeBranchIndex] = MoveTemp(AttributeBranchPoints);

		if (AttributeParentBranchIndex != INDEX_NONE)
		{
			TArray<int32> Parents = BranchParentsAttribute[AttributeParentBranchIndex];
			Parents.Add(BranchIndexToBranchNumber(AttributeParentBranchIndex));
			BranchParentsAttribute[AttributeBranchIndex] = MoveTemp(Parents);
		}

		TArray<int32> AttributeBranchChildren;
		AttributeBranchChildren.SetNumUninitialized(Branch.ChildBranchIndices.Num());
		for (int32 i = 0; i < Branch.ChildBranchIndices.Num(); ++i)
		{
			const int32 AttributeChildBranchIndex = Branch.ChildBranchIndices[i] + AttributeBranchIndexOffset;

			check(AttributeChildBranchIndex != AttributeRootBranchIndex);
			AttributeBranchChildren[i] = BranchIndexToBranchNumber(AttributeChildBranchIndex);
		}

		BranchChildrenAttribute[AttributeBranchIndex] = MoveTemp(AttributeBranchChildren);

		BranchParentNumberAttribute[AttributeBranchIndex] = BranchIndexToBranchNumber(AttributeParentBranchIndex);
		BranchNumberAttribute[AttributeBranchIndex] = BranchIndexToBranchNumber(AttributeBranchIndex);

		BranchHierarchyNumberAttribute[AttributeBranchIndex] = Depth;
		BranchPlantNumberAttribute[AttributeBranchIndex] = PlantNumber;

		for (int32 ChildIndex : Branch.ChildBranchIndices)
		{
			FillBranchesRecursive(
				BranchHierarchy, 
				PlantNumber,
				ChildIndex, 
				AttributeBranchIndexOffset,
				AttributePointIndexOffset,
				Depth + 1
			);
		}
	};

	int32 AttributeBranchIndexOffset = 0;
	int32 AttributePointIndexOffset = 0;
	int32 PlantNumber = 0;
	for (const FPVBranchHierarchyDescription& BranchHierarchy : InBranchHierarchies)
	{
		FillBranchesRecursive(
			BranchHierarchy, 
			PlantNumber,
			BranchHierarchy.RootBranchIndex, 
			AttributeBranchIndexOffset,
			AttributePointIndexOffset,
			0
		);

		for (int32 i = 0; i < BranchHierarchy.Points.Num(); ++i)
		{
			PointPositionAttribute[i + AttributePointIndexOffset] = BranchHierarchy.Points[i];
			PointScaleAttribute[i + AttributePointIndexOffset] = BranchHierarchy.PointsRadii[i] > 0 ? BranchHierarchy.PointsRadii[i] : 0;
		}

		AttributeBranchIndexOffset += BranchHierarchy.Branches.Num();
		AttributePointIndexOffset += BranchHierarchy.Points.Num();
		PlantNumber += 1;
	}
}

void PV::ImportHelper::ComputeBudNumbers(
	FPointBudNumberAttributeView PointBudNumberAttribute,
	FBranchSourceBudNumberAttributeView BranchSourceBudNumberAttribute,
	FBranchPointsAttributeConstView BranchPointsAttribute
)
{
	for (int32 PointIndex = 0; PointIndex < PointBudNumberAttribute.Num(); ++PointIndex)
	{
		PointBudNumberAttribute[PointIndex] = PointIndex + 1;
	}

	for (int32 BranchIndex = 0; BranchIndex < BranchSourceBudNumberAttribute.Num(); ++BranchIndex)
	{
		check(BranchPointsAttribute[BranchIndex].Num() > 1);
		const int32 BranchRootPointIndex = BranchPointsAttribute[BranchIndex][0];
		BranchSourceBudNumberAttribute[BranchIndex] = PointBudNumberAttribute[BranchRootPointIndex];
	}
}

void PV::ImportHelper::ComputeNjordPixelIndex(
	PV::FPointNjordPixelIndexAttributeView PointNjordPixelIndexAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches<int32>(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		1, 
		[&](int32 BranchIndex, int32& NjordPixelIndex)->EForEachResult
		{
			const bool bIsTrunk = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex) == INDEX_NONE;
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
			for (int32 i = 0; i < BranchPoints.Num(); ++i)
			{
				if (bIsTrunk || i != 0)
				{
					PointNjordPixelIndexAttribute[BranchPoints[i]] = NjordPixelIndex;
					NjordPixelIndex += 1;
				}
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::ImportHelper::ComputeLengthFromRoot(
	PV::FPointLengthFromRootAttributeView PointLengthFromRootAttribute,
	PV::FPointLengthFromSeedAttributeView PointLengthFromSeedAttribute,
	PV::FPointPositionAttributeConstView PointPositionAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches(BranchParentNumberAttribute, BranchChildrenAttribute, BranchNumberAttribute, [&](int32 BranchIndex)->EForEachResult
	{
		const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[BranchIndex];
		check(CurrentBranchPoints.Num() > 0);

		const int32 FirstPointIndex = CurrentBranchPoints[0];
		const int32 ParentBranchIndex = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex);

		if (ParentBranchIndex == INDEX_NONE)
		{
			PointLengthFromRootAttribute[FirstPointIndex] = 0.f; // No parent, length to root is 0
			PointLengthFromSeedAttribute[FirstPointIndex] = 0.f;
		}
		else
		{
			const TArray<int32>& ParentBranchPoints = BranchPointsAttribute[ParentBranchIndex];
			check(ParentBranchPoints.Num() > 0);

			const FVector3f& FirstPoint = PointPositionAttribute[FirstPointIndex];

			int32 ClosestParentPointIndex = ParentBranchPoints[0];
			float ClosestParentPointDistSquared = (PointPositionAttribute[ClosestParentPointIndex] - FirstPoint).SizeSquared();

			for (int32 i = 1; i < ParentBranchPoints.Num(); ++i)
			{
				const int32 PointIndex = ParentBranchPoints[i];
				const FVector3f ParentPoint = PointPositionAttribute[PointIndex];

				const float DistSquared = (ParentPoint - FirstPoint).SizeSquared();
				if (DistSquared > ClosestParentPointDistSquared)
				{
					continue;
				}

				const FVector3f ParentBranchDirection = [&]()
				{
					if (i < ParentBranchPoints.Num() - 1)
					{
						const int32 NextPointIndex = ParentBranchPoints[i + 1];
						return (PointPositionAttribute[NextPointIndex] - PointPositionAttribute[PointIndex]).GetSafeNormal();
					}

					if (i > 0)
					{
						const int32 PrevPointIndex = ParentBranchPoints[i - 1];
						return (PointPositionAttribute[PointIndex] - PointPositionAttribute[PrevPointIndex]).GetSafeNormal();
					}

					return FVector3f::UpVector;
				}();

				const FVector3f ParentPointToFirstPointDirection = (FirstPoint - ParentPoint).GetSafeNormal();
				if (ParentPointToFirstPointDirection.Dot(ParentBranchDirection) > 0)
				{
					ClosestParentPointIndex = PointIndex;
					ClosestParentPointDistSquared = DistSquared;
				}
			}

			PointLengthFromRootAttribute[FirstPointIndex] = PointLengthFromRootAttribute[ClosestParentPointIndex] + (ClosestParentPointDistSquared > 0 ? FMath::Sqrt(ClosestParentPointDistSquared) : 0) * 0.01 /*cm->m*/;
			PointLengthFromSeedAttribute[FirstPointIndex] = PointLengthFromRootAttribute[FirstPointIndex];
		}

		for (int32 i = 1; i < CurrentBranchPoints.Num(); ++i)
		{
			const int32 PointIndex = CurrentBranchPoints[i];
			const int32 PrevPointIndex = CurrentBranchPoints[i - 1];

			const FVector3f& Position = PointPositionAttribute[PointIndex];
			const FVector3f& PrevPosition = PointPositionAttribute[PrevPointIndex];

			PointLengthFromRootAttribute[PointIndex] = PointLengthFromRootAttribute[PrevPointIndex] + (Position - PrevPosition).Size() * 0.01 /*cm->m*/;
			PointLengthFromSeedAttribute[PointIndex] = PointLengthFromRootAttribute[PointIndex];
		}

		return EForEachResult::Continue;
	});
}

void PV::ImportHelper::ComputeBudDevelopment(
	PV::FBudDevelopmentAttributeView BudDevelopmentAttribute,
	PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchParentsAttributeConstView BranchParentsAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute
)
{
	using namespace PV::AttributesHelper;

	int32 MaxBudAge = 0;
	for (int32 BranchIndex = 0; BranchIndex < BranchPointsAttribute.Num(); ++BranchIndex)
	{
		MaxBudAge = FMath::Max(MaxBudAge, BranchPointsAttribute[BranchIndex].Num());
	}

	ForEachUniquePointOnBranches_FusedPoints(
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex, int32 PointIndex)
		{
			const float Gradient = PointPlantGradientAttribute[PointIndex];
			const int32 BudAge = FMath::RoundToInt(FMath::GetMappedRangeValueClamped(FVector2f(0, 1), FVector2f(1, float(MaxBudAge)), Gradient));

			BudDevelopmentAttribute[PointIndex].BudAge = BudAge;
			BudDevelopmentAttribute[PointIndex].RelativeBudAge = BudAge;
			BudDevelopmentAttribute[PointIndex].Generation = BranchParentsAttribute[BranchIndex].Num() + 1;

			return EForEachResult::Continue;
		}
	);

	ForEachUniquePointOnBranches_FusedPoints(
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex, int32 PointIndex)
		{
			const bool bIsRootBranch = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex) == INDEX_NONE;
			const int32 RootPointIndex = bIsRootBranch ? BranchPointsAttribute[BranchIndex][0] : BranchPointsAttribute[BranchIndex][1];
			const int32 BranchAge = BudDevelopmentAttribute[RootPointIndex].BudAge;
			BudDevelopmentAttribute[PointIndex].BranchAge = BranchAge;

			return EForEachResult::Continue;
		}
	);
}

void PV::ImportHelper::ComputeBudDirections(
	PV::FBudDirectionAttributeView BudDirectionAttribute,
	PV::FPointPositionAttributeConstView PointPositionAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkPlantPoints_FusedPoints<int32>(
		BranchChildrenAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchPointsAttribute,
		INDEX_NONE,
		[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32& PrevPointIndex)->EForEachResult
		{
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

			const FVector3f Apical = [&]()->FVector3f
			{
				if (BranchPointIndex < BranchPoints.Num() - 1)
				{
					const int32 NextPointIndex = BranchPoints[BranchPointIndex + 1];
					return (PointPositionAttribute[NextPointIndex] - PointPositionAttribute[PointIndex]).GetSafeNormal();
				}
				else if (BranchPointIndex > 0)
				{
					const int32 PrevPointIndex = BranchPoints[BranchPointIndex - 1];
					return (PointPositionAttribute[PointIndex] - PointPositionAttribute[PrevPointIndex]).GetSafeNormal();
				}

				ensure(false); // We should never be able to get here unless we have a branch with only 1 point
				return FVector3f::UpVector;
			}();

			const FVector3f UpVector = FRotationMatrix44f::MakeFromZX(Apical, FVector3f::ForwardVector).ToQuat().GetRightVector() * -1;
			const FVector3f PrevAxillary = PrevPointIndex == INDEX_NONE ? FVector3f::ForwardVector : BudDirectionAttribute[PrevPointIndex].Axillary;
			const FVector3f Axillary = FQuat4f(Apical, FMath::DegreesToRadians(135.f)).RotateVector(PrevAxillary);

			BudDirectionAttribute[PointIndex].Apical = Apical;
			BudDirectionAttribute[PointIndex].Axillary = Axillary;
			BudDirectionAttribute[PointIndex].LightOptimal = Apical;
			BudDirectionAttribute[PointIndex].LightSubOptimal = Apical;
			BudDirectionAttribute[PointIndex].GuideCurve = Apical;
			BudDirectionAttribute[PointIndex].UpVector = UpVector;
			
			PrevPointIndex = PointIndex;

			return EForEachResult::Continue;
		}
	);
}

void PV::ImportHelper::ComputeBudHormoneLevels(
	PV::FBudHormoneLevelsAttributeView BudHormoneLevelsAttribute,
	PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute
)
{
	using namespace PV::AttributesHelper;
		
	for (int32 PointIndex = 0; PointIndex < BudHormoneLevelsAttribute.Num(); PointIndex++)
	{
		const float Gradient = PointPlantGradientAttribute[PointIndex];
		const float InverseGradient = 1.f - Gradient;

		BudHormoneLevelsAttribute[PointIndex].Apical = FMath::GetMappedRangeValueClamped(FVector2f(0.75, 1.0), FVector2f(0, 1), InverseGradient);
		BudHormoneLevelsAttribute[PointIndex].Axillary = 0;
		BudHormoneLevelsAttribute[PointIndex].AxillaryInhibition = 0;
		BudHormoneLevelsAttribute[PointIndex].Radical = 0;
		BudHormoneLevelsAttribute[PointIndex].Ethylene = Gradient;
		BudHormoneLevelsAttribute[PointIndex].Cykininin = 0;
	}
}

void PV::ImportHelper::ComputeGradients(
	PV::FPointGroundGradientAttributeView PointGroundGradientAttribute,
	PV::FPointScaleGradientAttributeView PointScaleGradientAttribute,
	PV::FPointPlantGradientAttributeView PointPlantGradientAttribute,
	PV::FPointBranchGradientAttributeView PointBranchGradientAttribute,
	PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
	PV::FPointScaleAttributeConstView PointScaleAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	const float* MaxLengthFromRoot = Algo::MaxElement(PointLengthFromRootAttribute);
	const float* MaxPointScale = Algo::MaxElement(PointScaleAttribute);
	if (MaxLengthFromRoot == nullptr || MaxPointScale == nullptr || *MaxLengthFromRoot == 0 || *MaxPointScale == 0)
	{
		return;
	}

	for (int32 PointIndex = 0; PointIndex < PointGroundGradientAttribute.Num(); PointIndex++)
	{
		const float LengthFromRoot = PointLengthFromRootAttribute[PointIndex];
		const float LengthFromRootAlpha = LengthFromRoot / *MaxLengthFromRoot;
		PointGroundGradientAttribute[PointIndex] = 1.0 - LengthFromRootAlpha;

		const float PointScale = PointScaleAttribute[PointIndex];
		const float PointScaleAlpha = PointScale / *MaxPointScale;
		PointScaleGradientAttribute[PointIndex] = PointScaleAlpha;
	}

	// PlantGradient - A gradient from 1-0 where the tip of each branch is 0, and the base of each branch is whatever the gradient of the parent branch is at that point.
	// BranchGradient - A gradient from 1-0 where 1 = base of the branch and 0 = tip of the branch
	RecursiveWalkBranches(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex)->EForEachResult
		{
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
			check(BranchPoints.Num() > 1);

			const float BasePointPlantGradient = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex) == INDEX_NONE
				? 1.0
				: PointPlantGradientAttribute[BranchPoints[0]];

			for (int32 i = 0; i < BranchPoints.Num(); ++i)
			{
				const float BranchAlpha = i / float(BranchPoints.Num() - 1);
				const float PointPlantGradient = FMath::Lerp(BasePointPlantGradient, 0, BranchAlpha);
				PointPlantGradientAttribute[BranchPoints[i]] = PointPlantGradient;
				PointBranchGradientAttribute[BranchPoints[i]] = 1.0 - BranchAlpha;
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::ImportHelper::ComputeBudStatus(
	PV::FBudStatusAttributeView BudStatusAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute
)
{
	using namespace PV::AttributesHelper;

	ForEachUniquePointOnBranches_FusedPoints(
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex, int32 PointIndex)->EForEachResult
		{
			PV::FBudStatusView BudStatusView = BudStatusAttribute[PointIndex];
			BudStatusView.ApicalMeristem = 0;
			BudStatusView.Codominant = 0;
			BudStatusView.Axillary = 0;
			BudStatusView.Seed = 0;
			BudStatusView.Dormant = 0;
			BudStatusView.Triggered = 1;
			BudStatusView.NumTriggered = 1;
			BudStatusView.Inactive = 1;
			BudStatusView.BrokenTip = 0;
			BudStatusView.Broken = 0;

			if (BranchPointsAttribute[BranchIndex].Last() == PointIndex) // IsTip
			{
				BudStatusView.ApicalMeristem = 1;
				BudStatusView.Dormant = 1;
				BudStatusView.Triggered = 0;
				BudStatusView.NumTriggered = 0;
				BudStatusView.Inactive = 0;
			}
			else if (BranchPointsAttribute[BranchIndex][0] == PointIndex) // Is branch root point.
				// Due to ForEachUniquePointOnBranches_FusedPoints only iterating shared points on the parent branch, we don't have to check whether this is the root branch
				// (as the root branch is the only branch which will have the root point iterated on by ForEachUniquePointOnBranches_FusedPoints).
			{
				BudStatusView.Seed = 1;
			}
			else
			{
				const int32 NumChildren = GetBranchPointChildBranchIndices_FusedPoints(
					BranchChildrenAttribute,
					BranchParentNumberAttribute,
					BranchNumberAttribute,
					BranchPointsAttribute,
					BranchIndex, 
					PointIndex
				).Num();

				if (NumChildren > 0) 
				{
					BudStatusView.NumTriggered = NumChildren;
					BudStatusView.Axillary = 1;
				}
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::ImportHelper::ComputeBudLateralMeristem(
	PV::FBudLateralMeristemAttributeView BudLateralMeristemAttribute,
	PV::FPointPositionAttributeConstView PointPositionAttribute,
	PV::FPointScaleAttributeConstView PointScaleAttribute,
	PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
	PV::FBudDirectionAttributeConstView BudDirectionAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches_Reversed(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex)->EForEachResult
		{
			const TArray<int32>& BranchPointIndices = BranchPointsAttribute[BranchIndex];
			check(BranchPointIndices.Num() > 1);

			const FVector3f& FirstBranchPointPos = PointPositionAttribute[BranchPointIndices[0]];
			const FVector3f& SecondBranchPointPos = PointPositionAttribute[BranchPointIndices[1]];

			const FVector3f BranchDir = (FirstBranchPointPos - SecondBranchPointPos).GetSafeNormal();
			const FVector3f FirstPointNormal = BudDirectionAttribute[BranchPointIndices[0]].Apical;;
			
			const float ParentDot = FVector3f::DotProduct(BranchDir, FirstPointNormal);

			float PreviousPointDavinciValue = 0;
			for (int32 i = BranchPointIndices.Num() - 1; i>= 0; --i)
			{
				const int32 PointIndex = BranchPointIndices[i];
				const float ExisitingDavinciValue = BudLateralMeristemAttribute[PointIndex].Davinci;
				const float PointScale = PointScaleAttribute[PointIndex];
				const float AccumulatedDavinciValue = PreviousPointDavinciValue + ExisitingDavinciValue + PointScale;
				PreviousPointDavinciValue = AccumulatedDavinciValue;

				BudLateralMeristemAttribute[PointIndex].LateralMeristem = 0.0;
				BudLateralMeristemAttribute[PointIndex].Multiplier = 1;
				BudLateralMeristemAttribute[PointIndex].Inactive = 0.0;
				BudLateralMeristemAttribute[PointIndex].Davinci = AccumulatedDavinciValue;
				BudLateralMeristemAttribute[PointIndex].ParentDot = ParentDot;
				BudLateralMeristemAttribute[PointIndex].RootDistance = PointLengthFromRootAttribute[PointIndex];
				BudLateralMeristemAttribute[PointIndex].Degredation = 0.0;
			}

			return EForEachResult::Continue;
		}
	);
}

void PV::ImportHelper::ComputeBudLightDetected(PV::FBudLightDetectedAttributeView BudLightDetectedAttribute)
{
	for (int32 i = 0; i < BudLightDetectedAttribute.Num(); ++i)
	{
		BudLightDetectedAttribute[i].Availible = 1.0;
		BudLightDetectedAttribute[i].Resource = 1.0;
		BudLightDetectedAttribute[i].Branch = 1.0;
		BudLightDetectedAttribute[i].Collision = 0.0;
	}
}

void PV::ImportHelper::InterpolatePointsScales(
	PV::FPointScaleAttributeView PointScaleAttribute,
	PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute
)
{
	using namespace PV::AttributesHelper;

	RecursiveWalkBranches(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex)->EForEachResult
		{
			const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

			float CurrentPointScale = PointScaleAttribute[BranchPoints.Last()];
			float CurrentLengthFromRoot = PointLengthFromRootAttribute[BranchPoints.Last()];

			for (int32 i = BranchPoints.Num() - 1; i >= 0; --i)
			{
				float NextValidScale = -1;
				float NextValidScale_LengthFromRoot = -1;
				int32 NextValidScale_Index = INDEX_NONE;

				for (int32 j = i - 1; j >= 0; --j)
				{
					const int32 PointIndex = BranchPoints[j];
					const float PointScale = PointScaleAttribute[PointIndex];
					if (PointScale > 0)
					{
						NextValidScale = PointScale;
						NextValidScale_LengthFromRoot = PointLengthFromRootAttribute[PointIndex];
						NextValidScale_Index = j;
						break;
					}
				}

				if (NextValidScale_Index == INDEX_NONE)
				{
					for (int32 j = i - 1; j >= 0; --j)
					{
						PointScaleAttribute[BranchPoints[j]] = CurrentPointScale;
					}
					break;
				}

				if (NextValidScale_Index == i - 1)
				{
					CurrentPointScale = PointScaleAttribute[BranchPoints[NextValidScale_Index]];
					continue;
				}

				for (int32 j = i - 1; j >= NextValidScale_Index; --j)
				{
					const int32 PointIndex = BranchPoints[j];
					const float PointLengthFromRoot = PointLengthFromRootAttribute[PointIndex];
					const float Alpha = FMath::GetMappedRangeValueClamped(FVector2D(CurrentLengthFromRoot, NextValidScale_LengthFromRoot), FVector2D(0, 1), PointLengthFromRoot);
					const float PointScale = FMath::Lerp(CurrentPointScale, NextValidScale, Alpha);
					PointScaleAttribute[PointIndex] = PointScale;
				}

				CurrentPointScale = NextValidScale;
				CurrentLengthFromRoot = NextValidScale_LengthFromRoot;
				i = NextValidScale_Index + 1;
			}

			return EForEachResult::Continue;
		}
	);
}

bool PV::ImportHelper::SplitFusedPoints(FManagedArrayCollection& Collection)
{
	if (!Collection.HasGroup(PV::GroupNames::PointGroup) || !Collection.HasGroup(PV::GroupNames::BranchGroup))
	{
		return false;
	}

	auto BranchPointsAttribute = FBranchPointsAttribute::GetAttribute(Collection);
	auto BranchParentNumberAttribute = FBranchParentNumberAttribute::GetAttribute(Collection);

	auto PointPositionAttribute = FPointPositionAttribute::GetAttribute(Collection);
	auto LengthFromRootAttribute = FPointLengthFromRootAttribute::GetAttribute(Collection);
	auto LengthFromSeedAttribute = FPointLengthFromSeedAttribute::GetAttribute(Collection);
	auto PointScaleGradientAttribute = FPointScaleGradientAttribute::GetAttribute(Collection);
	auto PointHullGradientAttribute = FPointHullGradientAttribute::GetAttribute(Collection);
	auto PointMainTrunkGradientAttribute = FPointMainTrunkGradientAttribute::GetAttribute(Collection);
	auto GroundGradientAttribute = FPointGroundGradientAttribute::GetAttribute(Collection);
	auto PointScaleAttribute = FPointScaleAttribute::GetAttribute(Collection);
	auto BudDirectionAttribute = FBudDirectionAttribute::GetAttribute(Collection);
	auto BudStatusAttribute = FBudStatusAttribute::GetAttribute(Collection);
	auto BudLateralMeristemAttribute = FBudLateralMeristemAttribute::GetAttribute(Collection);
	auto PointBranchGradientAttribute = FPointBranchGradientAttribute::GetAttribute(Collection);
	auto BudHormoneLevelsAttribute = FBudHormoneLevelsAttribute::GetAttribute(Collection);
	auto PlantGradientAttribute = FPointPlantGradientAttribute::GetAttribute(Collection);
	auto BudNumberAttribute = FPointBudNumberAttribute::GetAttribute(Collection);
	auto NjordPixelIndexAttribute = FPointNjordPixelIndexAttribute::GetAttribute(Collection);
	auto BudLightDetectedAttribute = FBudLightDetectedAttribute::GetAttribute(Collection);
	auto BudDevelopmentAttribute = FBudDevelopmentAttribute::GetAttribute(Collection);

	const int32* MaxBudNumber = Algo::MaxElement(BudNumberAttribute);
	check(MaxBudNumber != nullptr);

	int32 NewBudNumber = *MaxBudNumber + 1;

	for (int32 i = 0; i < BranchPointsAttribute.Num(); ++i)
	{
		const int32 BranchIndex = i;
		if (BranchParentNumberAttribute[BranchIndex] == 0)
		{
			continue;
		}

		const int32 NumPoints = PointPositionAttribute.Num();
		Collection.Resize(NumPoints + 1, PV::GroupNames::PointGroup);

		TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		const int32 PrevPointIndex = BranchPoints[0];
		const int32 NewPointIndex = NumPoints;

		BranchPoints[0] = NewPointIndex;

		PointPositionAttribute[NewPointIndex] = PointPositionAttribute[PrevPointIndex];
		LengthFromRootAttribute[NewPointIndex] = LengthFromRootAttribute[PrevPointIndex];
		LengthFromSeedAttribute[NewPointIndex] = LengthFromSeedAttribute[PrevPointIndex];
		PointScaleGradientAttribute[NewPointIndex] = PointScaleGradientAttribute[PrevPointIndex];
		PointHullGradientAttribute[NewPointIndex] = PointHullGradientAttribute[PrevPointIndex];
		PointMainTrunkGradientAttribute[NewPointIndex] = PointMainTrunkGradientAttribute[PrevPointIndex];
		GroundGradientAttribute[NewPointIndex] = GroundGradientAttribute[PrevPointIndex];
		PointScaleAttribute[NewPointIndex] = PointScaleAttribute[PrevPointIndex];
		BudDirectionAttribute[NewPointIndex].Array = BudDirectionAttribute[PrevPointIndex].Array;
		BudStatusAttribute[NewPointIndex].Array = BudStatusAttribute[PrevPointIndex].Array;
		BudLateralMeristemAttribute[NewPointIndex].Array = BudLateralMeristemAttribute[PrevPointIndex].Array;
		PointBranchGradientAttribute[NewPointIndex] = PointBranchGradientAttribute[PrevPointIndex];
		BudHormoneLevelsAttribute[NewPointIndex].Array = BudHormoneLevelsAttribute[PrevPointIndex].Array;
		PlantGradientAttribute[NewPointIndex] = PlantGradientAttribute[PrevPointIndex];
		BudNumberAttribute[NewPointIndex] = NewBudNumber;
		NjordPixelIndexAttribute[NewPointIndex] = NjordPixelIndexAttribute[PrevPointIndex];
		BudLightDetectedAttribute[NewPointIndex].Array = BudLightDetectedAttribute[PrevPointIndex].Array;
		BudDevelopmentAttribute[NewPointIndex].Array = BudDevelopmentAttribute[PrevPointIndex].Array;

		NewBudNumber++;
	}

	return true;
}

void PV::ImportHelper::ConnectDisconnectedBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy)
{
	struct FNewBranchRootIndex
	{
		int32 BranchIndex;
		int32 NewRootPointIndex;
	};
	TArray<FNewBranchRootIndex> BranchRootsToFuse;
	BranchRootsToFuse.Reserve(InOutBranchHierarchy.Branches.Num()); // We expect to fuse at most one point per branch

	TArray<FNewBranchRootIndex> BranchRootsToConnect;
	BranchRootsToConnect.Reserve(InOutBranchHierarchy.Branches.Num()); // We expect to connect at most one point per branch

	TArray<float> ApicalDots;
	TArray<float> PointDistances;

	for (const FPVBranchDescription& Branch : InOutBranchHierarchy.Branches)
	{
		if (Branch.ParentBranchIndex == INDEX_NONE)
		{
			continue;
		}

		check(Branch.PointIndices.Num() > 1);
		
		const FPVBranchDescription& ParentBranch = InOutBranchHierarchy.Branches[Branch.ParentBranchIndex];
		
		const int32 FirstPointIndex = Branch.PointIndices[0];
		const FVector3f& FirstPointLocation = InOutBranchHierarchy.Points[FirstPointIndex];

		const int32 LastParentPointIndex = ParentBranch.PointIndices.Last();
		const FVector3f& LastParentPointLocation = InOutBranchHierarchy.Points[LastParentPointIndex];

		const float ParentPointDistSquared = (FirstPointLocation - LastParentPointLocation).SizeSquared();

		constexpr float MaxFuseDistanceSquared = 1.f; // 1cm
		if (ParentPointDistSquared <= MaxFuseDistanceSquared)
		{
			BranchRootsToFuse.Add({
				.BranchIndex = Branch.BranchIndex,
				.NewRootPointIndex = LastParentPointIndex,
			});
			continue;
		}

		const int32 SecondPointIndex = Branch.PointIndices[1];
		const FVector3f& SecondPointLocation = InOutBranchHierarchy.Points[SecondPointIndex];
		const FVector3f RootApicalDirection = (SecondPointLocation - FirstPointLocation).GetSafeNormal();

		ApicalDots.SetNumUninitialized(ParentBranch.PointIndices.Num(), EAllowShrinking::No);
		PointDistances.SetNumUninitialized(ParentBranch.PointIndices.Num(), EAllowShrinking::No);

		int32 ClosestPointIndex = INDEX_NONE;
		float ClosestPointDistance = MAX_flt;
		for (int32 i = 0; i < ParentBranch.PointIndices.Num(); ++i)
		{
			const int32 ParentPointIndex = ParentBranch.PointIndices[i];
			const FVector3f& ParentPointLocation = InOutBranchHierarchy.Points[ParentPointIndex];

			const FVector3f DeltaLocation = (FirstPointLocation - ParentPointLocation);
				
			FVector3f ApicalDirection = FVector3f::ZeroVector;
			float PointDist = 0;

			const float PointDistSquared = DeltaLocation.SizeSquared();

			if (PointDistSquared == 1.f)
			{
				ApicalDirection = DeltaLocation;
			}
			else if (PointDistSquared < UE_SMALL_NUMBER)
			{
				ApicalDirection = FVector3f::ZeroVector;
			}
			else
			{
				const float InvPointDist = FMath::InvSqrt(PointDistSquared);
				ApicalDirection = FVector3f(DeltaLocation.X * InvPointDist, DeltaLocation.Y * InvPointDist, DeltaLocation.Z * InvPointDist);
				PointDist = PointDistSquared * InvPointDist;
			}

			const float ApicalDotProduct = RootApicalDirection.Dot(ApicalDirection);
			ApicalDots[i] = ApicalDotProduct;
			PointDistances[i] = PointDist;

			if (PointDist < ClosestPointDistance)
			{
				ClosestPointIndex = i;
				ClosestPointDistance = PointDist;
			}
		}

		int32 ClosestApicalIndex = ClosestPointIndex;
		for (int32 i = 0; i < ParentBranch.PointIndices.Num(); ++i)
		{
			const float PercentageDiff = FMath::IsNearlyZero(PointDistances[i])
				? PointDistances[ClosestPointIndex]
				: FMath::Abs(PointDistances[ClosestPointIndex] - PointDistances[i]) / PointDistances[i];

			if (PercentageDiff < 0.5)
			{
				if (ApicalDots[i] > ApicalDots[ClosestApicalIndex])
				{
					ClosestApicalIndex = i;
				}
			}
		}

		BranchRootsToConnect.Add({
			.BranchIndex = Branch.BranchIndex,
			.NewRootPointIndex = ParentBranch.PointIndices[ClosestApicalIndex],
		});
	}

	// Connect disconnected branches
	for (const FNewBranchRootIndex& NewBranchRootIndex : BranchRootsToConnect)
	{
		InOutBranchHierarchy.Branches[NewBranchRootIndex.BranchIndex].PointIndices.Insert(NewBranchRootIndex.NewRootPointIndex, 0);
	}

	// Fuse branch roots
	{
		TArray<int32> PointsToRemove;
		PointsToRemove.Reserve(BranchRootsToFuse.Num());
		for (const FNewBranchRootIndex& NewBranchRootIndex : BranchRootsToFuse)
		{
			const int32 OldBranchRootPointIndex = InOutBranchHierarchy.Branches[NewBranchRootIndex.BranchIndex].PointIndices[0];
			PointsToRemove.Add(OldBranchRootPointIndex);

			InOutBranchHierarchy.Branches[NewBranchRootIndex.BranchIndex].PointIndices[0] = NewBranchRootIndex.NewRootPointIndex;
		}

		struct FPointRef
		{
			int32 BranchIndex;
			int32 PointIndicesIndex;
		};
		TArray<TArray<FPointRef>> PointsRefs;
		PointsRefs.SetNum(InOutBranchHierarchy.Points.Num());

		for (int32 i = 0; i < InOutBranchHierarchy.Branches.Num(); ++i)
		{
			const TArray<int32>& PointIndices = InOutBranchHierarchy.Branches[i].PointIndices;
			for (int32 j = 0; j < PointIndices.Num(); ++j)
			{
				const int32 PointIndex = PointIndices[j];
				PointsRefs[PointIndex].Add({ i, j });
			}
		}

		PointsToRemove.Sort(); // Remove points from back to front to avoid having to continuously re-map the PointsToRemove array
		for (int32 i = PointsToRemove.Num() - 1; i >= 0; --i)
		{
			const int32 PointIndex = PointsToRemove[i];

			check(PointsRefs[PointIndex].Num() == 0);
			const int32 SwappedPointIndex = InOutBranchHierarchy.Points.Num() - 1;
			InOutBranchHierarchy.Points.RemoveAtSwap(PointIndex);
			if (InOutBranchHierarchy.PointsRadii.IsValidIndex(PointIndex))
			{
				InOutBranchHierarchy.PointsRadii.RemoveAtSwap(PointIndex);
			}

			for (const FPointRef& PointRef : PointsRefs[SwappedPointIndex])
			{
				InOutBranchHierarchy.Branches[PointRef.BranchIndex].PointIndices[PointRef.PointIndicesIndex] = PointIndex;
			}

			PointsRefs[PointIndex] = MoveTemp(PointsRefs[SwappedPointIndex]);
		}
	}
}

void PV::ImportHelper::FuseCollinearBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy)
{
	TArray<int32> BranchesToFuseWithParent;
	BranchesToFuseWithParent.Reserve(InOutBranchHierarchy.Branches.Num());

	const TFunction<void(int32)> SearchForBranchesToFuse_Recursive = [&](int32 BranchIndex)
	{
		const FPVBranchDescription& Branch = InOutBranchHierarchy.Branches[BranchIndex];

		if (Branch.ChildBranchIndices.Num() == 0)
		{
			return;
		}

		const int32 LastParentPointIndex = Branch.PointIndices[Branch.PointIndices.Num() - 1];
		const int32 SecondToLastParentPointIndex = Branch.PointIndices[Branch.PointIndices.Num() - 2];

		const FVector3f& LastParentPointLocation = InOutBranchHierarchy.Points[LastParentPointIndex];
		const FVector3f& SecondToLastParentPointLocation = InOutBranchHierarchy.Points[SecondToLastParentPointIndex];
		const FVector3f ParentApicalDirection = (LastParentPointLocation - SecondToLastParentPointLocation).GetSafeNormal();

		int32 ChildBranchToFuse = INDEX_NONE;
		float BestApicalDotProduct = -1;
		for (int32 ChildBranchIndex : Branch.ChildBranchIndices)
		{
			const FPVBranchDescription& ChildBranch = InOutBranchHierarchy.Branches[ChildBranchIndex];

			const int32 FistChildBranchPointIndex = ChildBranch.PointIndices[0];
			if (FistChildBranchPointIndex != LastParentPointIndex)
			{
				continue;
			}

			const FVector3f& FirstChildPointLocation = InOutBranchHierarchy.Points[FistChildBranchPointIndex];
			const int32 SecondChildBranchPointIndex = ChildBranch.PointIndices[1];
			const FVector3f& SecondChildPointLocation = InOutBranchHierarchy.Points[SecondChildBranchPointIndex];

			const FVector3f ChildApicalDirection = (SecondChildPointLocation - FirstChildPointLocation).GetSafeNormal();
			const float ApicalDotProduct = ChildApicalDirection.Dot(ParentApicalDirection);

			constexpr float MinDotForFusingChild = 0.90f;
			if (ApicalDotProduct < MinDotForFusingChild)
			{
				continue;
			}
					
			if (ApicalDotProduct < BestApicalDotProduct)
			{
				continue;
			}

			ChildBranchToFuse = ChildBranchIndex;
			BestApicalDotProduct = ApicalDotProduct;
		}

		if (ChildBranchToFuse != INDEX_NONE)
		{
			BranchesToFuseWithParent.Add(ChildBranchToFuse);
		}

		for (int32 ChildBranchIndex : Branch.ChildBranchIndices)
		{
			SearchForBranchesToFuse_Recursive(ChildBranchIndex);
		}
	};

	SearchForBranchesToFuse_Recursive(InOutBranchHierarchy.RootBranchIndex);

	TArray<TArray<int32>> ParentBranchRefs;
	ParentBranchRefs.SetNum(InOutBranchHierarchy.Branches.Num());

	BranchesToFuseWithParent.Sort(); // Remove points from back to front to avoid having to continuously re-map the BranchesToFuseWithParent array
	for (int32 i = BranchesToFuseWithParent.Num() - 1; i >= 0; --i)
	{
		const int32 OrphanedBranchIndex = BranchesToFuseWithParent[i];

		// Fuse branch with parent
		{
			const FPVBranchDescription& OrphanedBranch = InOutBranchHierarchy.Branches[OrphanedBranchIndex];
			FPVBranchDescription& BranchToFuseWith = InOutBranchHierarchy.Branches[OrphanedBranch.ParentBranchIndex];

			check(BranchToFuseWith.PointIndices.Last() == OrphanedBranch.PointIndices[0]);

			BranchToFuseWith.PointIndices.Reserve(BranchToFuseWith.PointIndices.Num() + OrphanedBranch.PointIndices.Num() - 1);
			for (int32 j = 1; j < OrphanedBranch.PointIndices.Num(); ++j)
			{
				BranchToFuseWith.PointIndices.Add(OrphanedBranch.PointIndices[j]);
			}

			check(BranchToFuseWith.ChildBranchIndices.Contains(OrphanedBranchIndex));

			BranchToFuseWith.ChildBranchIndices.Remove(OrphanedBranchIndex);
			BranchToFuseWith.ChildBranchIndices.Reserve(BranchToFuseWith.ChildBranchIndices.Num() + OrphanedBranch.ChildBranchIndices.Num());
			for (int32 ChildBranchIndex : OrphanedBranch.ChildBranchIndices)
			{
				FPVBranchDescription& ChildBranch = InOutBranchHierarchy.Branches[ChildBranchIndex];
				BranchToFuseWith.ChildBranchIndices.Add(ChildBranch.BranchIndex);
				ChildBranch.ParentBranchIndex = BranchToFuseWith.BranchIndex;
			}
		}
			
		// Remove orphaned branch + fixup branch references
		{
			const int32 NewBranchIndex = OrphanedBranchIndex;
			const int32 OldBranchIndex = InOutBranchHierarchy.Branches.Num() - 1;
			InOutBranchHierarchy.Branches.RemoveAtSwap(OrphanedBranchIndex);

			if (OldBranchIndex == NewBranchIndex)
			{
				continue;
			}

			FPVBranchDescription& SwappedBranch = InOutBranchHierarchy.Branches[NewBranchIndex];
			SwappedBranch.BranchIndex = NewBranchIndex;

			for (int32 ChildBranchIndex : SwappedBranch.ChildBranchIndices)
			{
				InOutBranchHierarchy.Branches[ChildBranchIndex].ParentBranchIndex = NewBranchIndex;
			}

			FPVBranchDescription& SwappedBranchParentBranch = InOutBranchHierarchy.Branches[SwappedBranch.ParentBranchIndex];
			const int32 OldParentChildIndicesIndex = SwappedBranchParentBranch.ChildBranchIndices.Find(OldBranchIndex);
			check(OldParentChildIndicesIndex != INDEX_NONE);

			SwappedBranchParentBranch.ChildBranchIndices[OldParentChildIndicesIndex] = NewBranchIndex;
		}
	}
}

bool PV::ImportHelper::GenerateGrowthDataFromBranchHierarchies(FManagedArrayCollection& OutCollection, TArrayView<const FPVBranchHierarchyDescription> InBranchHierarchies, bool bSplitPoints)
{
	if (InBranchHierarchies.Num() < 1)
	{
		return false;
	}

	int32 NumBranchPoints = 0;
	int32 NumBranches = 0;

	for (const FPVBranchHierarchyDescription& BranchHierarchy : InBranchHierarchies)
	{
		NumBranchPoints += BranchHierarchy.GetNumBranchPoints();
		NumBranches += BranchHierarchy.GetNumBranches();

		if (BranchHierarchy.ValidateHierarchy() != FPVBranchHierarchyDescription::EValidateHierarchyResult::Success)
		{
			return false;
		}
	}

	CreateEmptyGrowthData(OutCollection, NumBranchPoints, 0, NumBranches, 0);
	
	auto PointPositionAttribute = FPointPositionAttribute::GetAttribute(OutCollection);
	auto PointScaleAttribute = FPointScaleAttribute::GetAttribute(OutCollection);
	auto BranchPointsAttribute = FBranchPointsAttribute::GetAttribute(OutCollection);
	auto BranchParentNumberAttribute = FBranchParentNumberAttribute::GetAttribute(OutCollection);
	auto BranchParentsAttribute = FBranchParentsAttribute::GetAttribute(OutCollection);
	auto BranchNumberAttribute = FBranchNumberAttribute::GetAttribute(OutCollection);
	auto BranchChildrenAttribute = FBranchChildrenAttribute::GetAttribute(OutCollection);
	auto BranchHierarchyNumberAttribute = FBranchHierarchyNumberAttribute::GetAttribute(OutCollection);
	auto BranchPlantNumberAttribute = FBranchPlantNumberAttribute::GetAttribute(OutCollection);
	FillAttributesFromBranchHierarchy(
		PointPositionAttribute,
		PointScaleAttribute,
		BranchPointsAttribute,
		BranchParentsAttribute,
		BranchChildrenAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchHierarchyNumberAttribute,
		BranchPlantNumberAttribute,
		InBranchHierarchies
	);

	auto PointBudNumberAttribute = FPointBudNumberAttribute::GetAttribute(OutCollection);
	auto BranchSourceBudNumberAttribute = FBranchSourceBudNumberAttribute::GetAttribute(OutCollection);
	ComputeBudNumbers(
		PointBudNumberAttribute,
		BranchSourceBudNumberAttribute, 
		BranchPointsAttribute
	);

	auto PointNjordPixelIndexAttribute = FPointNjordPixelIndexAttribute::GetAttribute(OutCollection);
	ComputeNjordPixelIndex(
		PointNjordPixelIndexAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute, 
		BranchNumberAttribute,
		BranchChildrenAttribute
	);

	auto PointLengthFromRootAttribute = FPointLengthFromRootAttribute::GetAttribute(OutCollection);
	auto PointLengthFromSeedAttribute = FPointLengthFromSeedAttribute::GetAttribute(OutCollection);
	ComputeLengthFromRoot(
		PointLengthFromRootAttribute,
		PointLengthFromSeedAttribute,
		PointPositionAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchChildrenAttribute
	);

	auto BudDirectionAttribute = FBudDirectionAttribute::GetAttribute(OutCollection);
	ComputeBudDirections(
		BudDirectionAttribute,
		PointPositionAttribute,
		BranchChildrenAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchPointsAttribute
	);

	auto BudLightDetectedAttribute = FBudLightDetectedAttribute::GetAttribute(OutCollection);
	ComputeBudLightDetected(BudLightDetectedAttribute);

	InterpolatePointsScales(
		PointScaleAttribute,
		PointLengthFromRootAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute
	);

	auto BudLateralMeristemAttribute = FBudLateralMeristemAttribute::GetAttribute(OutCollection);
	ComputeBudLateralMeristem(
		BudLateralMeristemAttribute,
		PointPositionAttribute,
		PointScaleAttribute,
		PointLengthFromRootAttribute,
		BudDirectionAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute
	);

	auto GroundGradientAttribute = PV::FPointGroundGradientAttribute::GetAttribute(OutCollection);
	auto PointScaleGradientAttribute = PV::FPointScaleGradientAttribute::GetAttribute(OutCollection);
	auto PointPlantGradientAttribute = PV::FPointPlantGradientAttribute::GetAttribute(OutCollection);
	auto PointBranchGradientAttribute = PV::FPointBranchGradientAttribute::GetAttribute(OutCollection);
	ComputeGradients(
		GroundGradientAttribute,
		PointScaleGradientAttribute,
		PointPlantGradientAttribute,
		PointBranchGradientAttribute,
		PointLengthFromRootAttribute,
		PointScaleAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchChildrenAttribute
	);

	auto BudDevelopmentAttribute = FBudDevelopmentAttribute::GetAttribute(OutCollection);
	ComputeBudDevelopment(
		BudDevelopmentAttribute,
		PointPlantGradientAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchParentsAttribute,
		BranchNumberAttribute
	);

	auto BudHormoneLevelsAttribute = FBudHormoneLevelsAttribute::GetAttribute(OutCollection);
	ComputeBudHormoneLevels(
		BudHormoneLevelsAttribute,
		PointPlantGradientAttribute
	);

	auto BudStatusAttribute = FBudStatusAttribute::GetAttribute(OutCollection);
	ComputeBudStatus(
		BudStatusAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchNumberAttribute,
		BranchChildrenAttribute
	);

	if (bSplitPoints)
	{
		SplitFusedPoints(OutCollection); // NOTE: Important that this is done last as the compute steps assumes fused points
	}

	return true;
}

bool PV::ImportHelper::GenerateGrowthDataFromBranchHierarchy(FManagedArrayCollection& OutCollection, const FPVBranchHierarchyDescription& InBranchHierarchy, bool bSplitPoints)
{
	TArrayView<const FPVBranchHierarchyDescription> BranchHierarchyArrayView(&InBranchHierarchy, 1);
	return GenerateGrowthDataFromBranchHierarchies(OutCollection, BranchHierarchyArrayView, bSplitPoints);
}

void PV::ImportHelper::DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices, FVector3f& OutClosestPoint, float& OutDistSquared, int32& OutPointIndex)
{
	OutClosestPoint = FVector3f::ZeroVector;
	OutDistSquared = MAX_FLT;
	OutPointIndex = INDEX_NONE;

	for (int32 i = 0; i < BranchPointIndices.Num() - 1; ++i)
	{
		const int32 PointIndex0 = BranchPointIndices[i];
		const int32 PointIndex1 = BranchPointIndices[i + 1];
		if (!Points.IsValidIndex(PointIndex0) || !Points.IsValidIndex(PointIndex1))
		{
			continue;
		}

		const FVector3f& BranchPoint1 = Points[PointIndex0];
		const FVector3f& BranchPoint2 = Points[PointIndex1];

		const FVector3f ClosestPointOnLine = FMath::ClosestPointOnSegment(Point, BranchPoint1, BranchPoint2);
		const float DistToLineSquared = (Point - ClosestPointOnLine).SizeSquared();
		if (DistToLineSquared < OutDistSquared)
		{
			OutDistSquared = DistToLineSquared;
			OutClosestPoint = ClosestPointOnLine;
			OutPointIndex = PointIndex0;
		}
	}
}

float PV::ImportHelper::DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices)
{
	FVector3f ClosestPoint;
	float ClosestDistSquared = MAX_FLT;
	int32 PointIndex;
	DistToBranch(Point, Points, BranchPointIndices, ClosestPoint, ClosestDistSquared, PointIndex);

	return ClosestDistSquared > 0 ? FMath::Sqrt(ClosestDistSquared) : 0;
}

TArray<int32> PV::ImportHelper::EstimateBranchHierarchy(const TArray<FVector3f>& Points, const TArray<TArray<int32>>& Branches, int32 RootBranchIndex)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::ImportHelper::EstimateBranchHierarchy);

	TArray<int32> OutBranchParents;
	OutBranchParents.SetNum(Branches.Num());

	for (const TArray<int32>& Branch : Branches)
	{
		for (int32 PointIndex : Branch)
		{
			if (!Points.IsValidIndex(PointIndex))
			{
				return TArray<int32>();
			}
		}
	}

	for (int32 i = 0; i < Branches.Num(); ++i)
	{
		if (i == RootBranchIndex)
		{
			OutBranchParents[i] = INDEX_NONE;
			continue;
		}

		if (Branches[i].Num() == 0)
		{
			continue;
		}

		const int32 BranchRootPointIndex = Branches[i][0];
		const FVector3f& BranchRootPoint = Points[BranchRootPointIndex];
		float ClosestBranchDistSquared = MAX_FLT;
		int32 ClosestBranchIndex = INDEX_NONE;
		bool ClosestBranchPointIsRoot = true;

		for (int32 j = 0; j < Branches.Num(); ++j)
		{
			if (i == j)
			{
				continue;
			}

			FVector3f ClosestPointOnBranch;
			float BranchDistSquared = MAX_FLT;
			int32 ClosestPointIndex;
			ImportHelper::DistToBranch(BranchRootPoint, Points, Branches[j], ClosestPointOnBranch, BranchDistSquared, ClosestPointIndex);

			const bool bBranchPointIsRoot = ClosestPointIndex == BranchRootPointIndex;

			// If there are multiple branches growing from the same point then we may select the wrong point as the distance to the branch will be the same.
			// We therefore prefer the branch where the closest point is not root.
			if ((FMath::IsNearlyEqual(BranchDistSquared, ClosestBranchDistSquared) && ClosestBranchPointIsRoot && !bBranchPointIsRoot)
				|| BranchDistSquared < ClosestBranchDistSquared)
			{
				ClosestBranchIndex = j;
				ClosestBranchDistSquared = BranchDistSquared;
				ClosestBranchPointIsRoot = bBranchPointIsRoot;
			}
		}

		OutBranchParents[i] = ClosestBranchIndex;
	}

	return OutBranchParents;
}

int32 PV::ImportHelper::FindRootBranch(const TArray<FVector3f>& InPoints, const TArray<TArray<int32>>& BranchIndices)
{
	float LowestRootPoint = MAX_FLT;
	int32 LowestRootPointIdx = INDEX_NONE;
	for (int32 i = 0; i < BranchIndices.Num(); ++i)
	{
		const TArray<int32>& Branch = BranchIndices[i];
		if (Branch.Num() > 0 && InPoints[Branch[0]].Z < LowestRootPoint)
		{
			LowestRootPoint = InPoints[Branch[0]].Z;
			LowestRootPointIdx = i;
		}
	}
	return LowestRootPointIdx;
}

FPVBranchHierarchyDescription PV::ImportHelper::CreateBranchHierarchyFromPoints(const TArray<FVector3f>& InPoints, const TArray<float>& InPointsRadii, const TArray<TArray<int32>>& InBranchPointIndices)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::ImportHelper::CreateBranchHierarchyFromPoints);

	if (InBranchPointIndices.Num() == 0 || InPoints.Num() == 0)
	{
		return FPVBranchHierarchyDescription();
	}
	
	if (InPointsRadii.Num() != InPoints.Num())
	{
		return FPVBranchHierarchyDescription();
	}

	if (InBranchPointIndices.Num() == 1)
	{
		FPVBranchHierarchyDescription OutBranchHierarchy;
		OutBranchHierarchy.RootBranchIndex = 0;
		OutBranchHierarchy.Points = InPoints;
		OutBranchHierarchy.PointsRadii = InPointsRadii;
		FPVBranchDescription& Branch = OutBranchHierarchy.Branches.AddDefaulted_GetRef();
		Branch.PointIndices = InBranchPointIndices[0];
		Branch.ParentBranchIndex = INDEX_NONE;
		Branch.BranchIndex = 0;
		return OutBranchHierarchy;
	}

	const int32 RootBranchIndex = FindRootBranch(InPoints, InBranchPointIndices);

	FPVBranchHierarchyDescription OutBranchHierarchy;
	OutBranchHierarchy.RootBranchIndex = RootBranchIndex;
	OutBranchHierarchy.Points = InPoints;
	OutBranchHierarchy.PointsRadii = InPointsRadii;

	// Fill branch points
	for (const TArray<int32>& BranchPointIndices : InBranchPointIndices)
	{
		FPVBranchDescription& Branch = OutBranchHierarchy.Branches.AddDefaulted_GetRef();
		Branch.PointIndices = BranchPointIndices;
	}

	// Set up branch hierarchy
	const TArray<int32> BranchParents = EstimateBranchHierarchy(InPoints, InBranchPointIndices, RootBranchIndex);
	for (int32 i = 0; i < BranchParents.Num(); ++i)
	{
		OutBranchHierarchy.Branches[i].BranchIndex = i;
		OutBranchHierarchy.Branches[i].ParentBranchIndex = BranchParents[i];

		if (BranchParents[i] != INDEX_NONE)
		{
			OutBranchHierarchy.Branches[BranchParents[i]].ChildBranchIndices.Add(i);
		}
	}

	if (OutBranchHierarchy.ValidateHierarchy() != FPVBranchHierarchyDescription::EValidateHierarchyResult::Success)
	{
		return FPVBranchHierarchyDescription();
	}

	return OutBranchHierarchy;
}
