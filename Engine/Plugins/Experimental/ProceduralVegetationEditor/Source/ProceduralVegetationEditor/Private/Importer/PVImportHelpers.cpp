// Copyright Epic Games, Inc. All Rights Reserved.
#include "PVImportHelpers.h"

#include "ProceduralVegetationPreset.h"
#include "PVDynamicMeshVertexAttribute.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "GeometryCollection/GeometryCollection.h"

#include "Helpers/PVFacadeHelper.h"
#include "Facades/PVAttributesNames.h"
#include "Facades/PVFoliageFacade.h"
#include "Facades/PVPointFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPlantFacade.h"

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

	struct FMeshBranchHierarchy
	{
		struct FBranch
		{
			TArray<int32> BranchPoints;
			int32 ParentBranch = INDEX_NONE;
		};

		TArray<FBranch> Branches;
	};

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

	static void ConvertMeshBranchHierarchiesToBranchDescription(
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

void PV::DynamicMeshHelper::AddDynamicMeshToCollection(const UE::Geometry::FDynamicMesh3& DynamicMesh, FManagedArrayCollection& InOutCollection)
{
	FGeometryCollection MeshGeomCollection;

	UE::Geometry::FGeometryCollectionToDynamicMeshes::FToCollectionOptions Options2;
	UE::Geometry::FGeometryCollectionToDynamicMeshes::AppendMeshToCollection(MeshGeomCollection, DynamicMesh, FTransform::Identity, Options2);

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

void PV::DynamicMeshHelper::ComputeBranchHierarchies(
	const UE::Geometry::FDynamicMesh3& DynamicMesh,
	const FBooleanVertexAttribute& RootPointsAttribute,
	const FBooleanVertexAttribute& EndPointsAttribute,
	const FFloatVertexAttribute& VertexScaleAttribute,
	FFloatVertexAttribute& LengthFromRootAttribute,
	FIntVertexAttribute& NextBranchPointAttribute,
	const TFunction<bool(int32)>& VertexFilterPredicate,
	TArray<FPVBranchHierarchyDescription>& OutBranchHierarchyDescriptions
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

	TArray<FMeshBranchHierarchy> BranchHierarchies;
	ExtractBranchHierarchies(
		DynamicMesh,
		RootPointsAttribute,
		EndPointsAttribute,
		NextBranchPointAttribute,
		BranchHierarchies
	);

	ConvertMeshBranchHierarchiesToBranchDescription(
		DynamicMesh,
		VertexScaleAttribute,
		EndPointsAttribute,
		BranchHierarchies,
		OutBranchHierarchyDescriptions
	);
}

void PV::Import::Helper::CreateEmptyGrowthData(FManagedArrayCollection& OutCollection, int32 NumBranchPoints, int32 NumFoliagePoints, int32 NumBranches, int32 NumFoliageMeshes)
{
	// PointGroup
	OutCollection.AddGroup(PV::GroupNames::PointGroup);
	OutCollection.AddElements(NumBranchPoints, PV::GroupNames::PointGroup);
	auto& PointPositionAttribute = OutCollection.AddAttribute<FVector3f>(PV::AttributeNames::PointPosition, PV::GroupNames::PointGroup);
	auto& LengthFromRootAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::LengthFromRoot, PV::GroupNames::PointGroup);
	auto& LengthFromSeedAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::LengthFromSeed, PV::GroupNames::PointGroup);
	auto& PointScaleGradientAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::PointScaleGradient, PV::GroupNames::PointGroup);
	auto& HullGradientAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::HullGradient, PV::GroupNames::PointGroup);
	auto& MainTrunkGradientAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::MainTrunkGradient, PV::GroupNames::PointGroup);
	auto& GroundGradientAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::GroundGradient, PV::GroupNames::PointGroup);
	auto& PointScaleAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::PointScale, PV::GroupNames::PointGroup);
	auto& BudDirectionAttribute = OutCollection.AddAttribute<TArray<FVector3f>>(PV::AttributeNames::BudDirection, PV::GroupNames::PointGroup);
	auto& BranchGradientAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::BranchGradient, PV::GroupNames::PointGroup);
	auto& BudHormoneLevelsAttribute = OutCollection.AddAttribute<TArray<float>>(PV::AttributeNames::BudHormoneLevels, PV::GroupNames::PointGroup);
	auto& PlantGradientAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::PlantGradient, PV::GroupNames::PointGroup);
	auto& BudNumberAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::BudNumber, PV::GroupNames::PointGroup);
	auto& NjordPixelIndexAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::NjordPixelIndex, PV::GroupNames::PointGroup);
	auto& BudLightDetectedAttribute = OutCollection.AddAttribute<TArray<float>>(PV::AttributeNames::BudLightDetected, PV::GroupNames::PointGroup);
	auto& BudDevelopmentAttribute = OutCollection.AddAttribute<TArray<int32>>(PV::AttributeNames::BudDevelopment, PV::GroupNames::PointGroup);

	// Zero initialize vector attributes
	for (int32 i = 0; i < NumBranchPoints; ++i)
	{
		PointPositionAttribute[i] = FVector3f::ZeroVector;
		LengthFromRootAttribute[i] = 0;
		LengthFromSeedAttribute[i] = 0;
		PointScaleGradientAttribute[i] = 0;
		HullGradientAttribute[i] = 0;
		MainTrunkGradientAttribute[i] = 0;
		GroundGradientAttribute[i] = 0;
		PointScaleAttribute[i] = 0.f;
		BudDirectionAttribute[i] = { FVector3f::UpVector, FVector3f::UpVector, FVector3f::UpVector, FVector3f::UpVector, FVector3f::UpVector, FVector3f::UpVector };
		BranchGradientAttribute[i] = 0;
		BudHormoneLevelsAttribute[i] = { 0.f, 0.f, 0.f, 0.f, 0.f };
		PlantGradientAttribute[i] = 0;
		BudNumberAttribute[i] = 0;
		NjordPixelIndexAttribute[i] = 0;
		BudLightDetectedAttribute[i] = { 1 };
		BudDevelopmentAttribute[i] = { 0, 0, 0, 0, 0, 0 };
	}

	// BranchGroup
	OutCollection.AddGroup(PV::GroupNames::BranchGroup);
	OutCollection.AddElements(NumBranches, PV::GroupNames::BranchGroup);
	auto& BranchParentsAttribute = OutCollection.AddAttribute<TArray<int32>>(PV::AttributeNames::BranchParents, PV::GroupNames::BranchGroup);
	auto& BranchChildrenAttribute = OutCollection.AddAttribute<TArray<int32>>(PV::AttributeNames::BranchChildren, PV::GroupNames::BranchGroup);
	auto& BranchPointsAttribute = OutCollection.AddAttribute<TArray<int32>>(PV::AttributeNames::BranchPoints, PV::GroupNames::BranchGroup);
	auto& BranchNumberAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::BranchNumber, PV::GroupNames::BranchGroup);
	auto& BranchSourceBudNumberAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::BranchSourceBudNumber, PV::GroupNames::BranchGroup);
	auto& BranchHierarchyNumberAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::BranchHierarchyNumber, PV::GroupNames::BranchGroup);
	auto& BranchParentNumberAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::BranchParentNumber, PV::GroupNames::BranchGroup);
	auto& PlantNumberAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::PlantNumber, PV::GroupNames::BranchGroup);
	auto& BranchFoliageIDsAttribute = OutCollection.AddAttribute<TArray<int32>>(PV::AttributeNames::BranchFoliageIDs, PV::GroupNames::BranchGroup);

	for (int32 i = 0; i < NumBranches; ++i)
	{
		BranchParentsAttribute[i] = {};
		BranchChildrenAttribute[i] = {};
		BranchPointsAttribute[i] = {};
		BranchNumberAttribute[i] = 0;
		BranchSourceBudNumberAttribute[i] = 0;
		BranchHierarchyNumberAttribute[i] = 0;
		BranchParentNumberAttribute[i] = 0;
		PlantNumberAttribute[i] = 0;
		BranchFoliageIDsAttribute[i] = {};
	}

	// FoliageNamesGroup
	OutCollection.AddGroup(PV::GroupNames::FoliageNamesGroup);
	OutCollection.AddElements(NumFoliageMeshes, PV::GroupNames::FoliageNamesGroup);
	auto& FoliageNamesAttribute = OutCollection.AddAttribute<FString>(PV::AttributeNames::FoliageName, PV::GroupNames::FoliageNamesGroup);

	for (int32 i = 0; i < NumFoliageMeshes; ++i)
	{
		FoliageNamesAttribute[i] = TEXT("");
	}
	
	// FoliageGroup
	OutCollection.AddGroup(PV::GroupNames::FoliageGroup);
	OutCollection.AddElements(NumFoliagePoints, PV::GroupNames::FoliageGroup);
	auto& FoliageNameIDAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::FoliageNameID, PV::GroupNames::FoliageGroup);
	auto& FoliageBranchIDAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::FoliageBranchID, PV::GroupNames::FoliageGroup);
	auto& FoliagePivotPointAttribute = OutCollection.AddAttribute<FVector3f>(PV::AttributeNames::FoliagePivotPoint, PV::GroupNames::FoliageGroup);
	auto& FoliageUPVectorAttribute = OutCollection.AddAttribute<FVector3f>(PV::AttributeNames::FoliageUPVector, PV::GroupNames::FoliageGroup);
	auto& FoliageNormalVectorAttribute = OutCollection.AddAttribute<FVector3f>(PV::AttributeNames::FoliageNormalVector, PV::GroupNames::FoliageGroup);
	auto& FoliageScaleAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::FoliageScale, PV::GroupNames::FoliageGroup);
	auto& FoliageLengthFromRootAttribute = OutCollection.AddAttribute<float>(PV::AttributeNames::FoliageLengthFromRoot, PV::GroupNames::FoliageGroup);
	auto& FoliageParentBoneIDAttribute = OutCollection.AddAttribute<int32>(PV::AttributeNames::FoliageParentBoneID, PV::GroupNames::FoliageGroup);

	for (int32 i = 0; i < NumFoliagePoints; ++i)
	{
		FoliageNameIDAttribute[i] = 0;
		FoliageBranchIDAttribute[i] = 0;
		FoliagePivotPointAttribute[i] = FVector3f::ZeroVector;
		FoliageUPVectorAttribute[i] = FVector3f::ZeroVector;
		FoliageNormalVectorAttribute[i] = FVector3f::ZeroVector;
		FoliageScaleAttribute[i] = 0;
		FoliageLengthFromRootAttribute[i] = 0;
		FoliageParentBoneIDAttribute[i] = 0;
	}

	// DetailsGroup
	OutCollection.AddGroup(PV::GroupNames::DetailsGroup);
	OutCollection.AddElements(1, PV::GroupNames::DetailsGroup);
	auto& FoliagePathAttribute = OutCollection.AddAttribute<FString>(PV::AttributeNames::FoliagePath, PV::GroupNames::DetailsGroup);
	auto& TrunkMaterialPathAttribute = OutCollection.AddAttribute<FString>(PV::AttributeNames::TrunkMaterialPath, PV::GroupNames::DetailsGroup);
	auto& TrunkURangeAttribute = OutCollection.AddAttribute<TArray<FVector2f>>(PV::AttributeNames::TrunkURange, PV::GroupNames::DetailsGroup);
	auto& GuidAttribute = OutCollection.AddAttribute<FGuid>(PV::AttributeNames::Guid, PV::GroupNames::DetailsGroup);
	auto& LeafPhyllotaxyAttribute = OutCollection.AddAttribute<TArray<float>>(PV::AttributeNames::LeafPhyllotaxy, PV::GroupNames::DetailsGroup);

	FoliagePathAttribute[0] = TEXT("");
	TrunkMaterialPathAttribute[0] = 0;
	TrunkURangeAttribute[0] = { };
	GuidAttribute[0] = FGuid::NewGuid();
	LeafPhyllotaxyAttribute[0] = { 0, 200, 50, 1, 1, 0, 0, 0 };
}

void PV::Import::Helper::FillGrowthDataFromBranchHierarchyDescription(
	FManagedArrayCollection& InOutCollection, 
	const TArray<FPVBranchHierarchyDescription>& InBranchHierarchies
)
{
	PV::Facades::FPointFacade PointFacade(InOutCollection);
	PV::Facades::FBranchFacade BranchFacade(InOutCollection);

	const static auto BranchIndexToBranchNumber = [](int32 BranchIndex) 
	{ 
		// Branch Number is BranchIndex + 1 since branch with parent number 0 is a root in PVE and our root has parent index -1.
		return BranchIndex + 1; 
	}; 

	using FFillBranchesRecursive = TFunction<void(const FPVBranchHierarchyDescription&, int32, int32, int32, int32, int32, int32&)>;

	const FFillBranchesRecursive FillBranchesRecursive = [&PointFacade, &BranchFacade, &FillBranchesRecursive](
		const FPVBranchHierarchyDescription& BranchHierarchy, 
		int32 PlantNumber,
		int32 BranchIndex,
		int32 FacadeBranchIndexOffset,
		int32 FacadePointIndexOffset,
		int32 Depth,
		int32& BudNumber
	)
	{
		const FPVBranchDescription& Branch = BranchHierarchy.Branches[BranchIndex];

		const int32 FacadeRootBranchIndex = BranchHierarchy.RootBranchIndex + FacadeBranchIndexOffset;
		const int32 FacadeBranchIndex = BranchIndex + FacadeBranchIndexOffset;
		const int32 FacadeParentBranchIndex = Branch.ParentBranchIndex != INDEX_NONE 
			? Branch.ParentBranchIndex + FacadeBranchIndexOffset 
			: INDEX_NONE;

		TArray<int32> FacadeBranchPoints;
		FacadeBranchPoints.Reserve(Branch.PointIndices.Num());

		for (int32 i = 0; i < Branch.PointIndices.Num(); ++i)
		{
			const int32 FacadePointIndex = Branch.PointIndices[i] + FacadePointIndexOffset;
			FacadeBranchPoints.Add(FacadePointIndex);

			PointFacade.SetBudNumber(FacadePointIndex, BudNumber);

			// Setting the njord pixel index to the same as the bud number only works since we're traversing the branches recursivly
			// This shold be set by the mesher but we set it here since it's easy to do so.
			PointFacade.SetNjordPixelIndex(FacadePointIndex, BudNumber);
			
			BudNumber++;
			
			// TODO: Set these based on this doc https://docs.google.com/document/d/1fWNcORvDreHBOakcFfiKPhSXhE5yVTCabn4eWZU1jWg/edit?tab=t.0
			//BudHormoneLevels[i] = { 0.f, 0.f, 0.f, 0.f, 0.f };
		}
		BranchFacade.SetPoints(FacadeBranchIndex, MoveTemp(FacadeBranchPoints));

		if (FacadeParentBranchIndex != INDEX_NONE)
		{
			TArray<int32> Parents = BranchFacade.GetParents(FacadeParentBranchIndex);
			Parents.Add(BranchIndexToBranchNumber(FacadeParentBranchIndex));
			BranchFacade.SetParents(FacadeBranchIndex, MoveTemp(Parents));
		}

		TArray<int32> FacadeBranchChildren;
		FacadeBranchChildren.SetNumUninitialized(Branch.ChildBranchIndices.Num());
		for (int32 i = 0; i < Branch.ChildBranchIndices.Num(); ++i)
		{
			const int32 FacadeChildBranchIndex = Branch.ChildBranchIndices[i] + FacadeBranchIndexOffset;

			check(FacadeChildBranchIndex != FacadeRootBranchIndex);
			FacadeBranchChildren[i] = BranchIndexToBranchNumber(FacadeChildBranchIndex);
		}
		BranchFacade.SetChildren(FacadeBranchIndex, MoveTemp(FacadeBranchChildren));

		BranchFacade.SetParentBranchNumber(FacadeBranchIndex, BranchIndexToBranchNumber(FacadeParentBranchIndex));
		BranchFacade.SetBranchNumber(FacadeBranchIndex, BranchIndexToBranchNumber(FacadeBranchIndex));

		BranchFacade.SetBranchSourceBudNumber(FacadeBranchIndex, -1);
		BranchFacade.SetBranchHierarchyNumber(FacadeBranchIndex, Depth);
		BranchFacade.SetBranchPlantNumber(FacadeBranchIndex, PlantNumber);

		for (int32 ChildIndex : Branch.ChildBranchIndices)
		{
			FillBranchesRecursive(
				BranchHierarchy, 
				PlantNumber,
				ChildIndex, 
				FacadeBranchIndexOffset,
				FacadePointIndexOffset,
				Depth + 1, 
				BudNumber
			);
		}
	};

	int32 FacadeBranchIndexOffset = 0;
	int32 FacadePointIndexOffset = 0;
	int32 PlantNumber = 0;
	for (const FPVBranchHierarchyDescription& BranchHierarchy : InBranchHierarchies)
	{
		int32 BudNumber = 1;

		FillBranchesRecursive(
			BranchHierarchy, 
			PlantNumber,
			BranchHierarchy.RootBranchIndex, 
			FacadeBranchIndexOffset,
			FacadePointIndexOffset,
			0, 
			BudNumber
		);

		TManagedArray<FVector3f>& Positions = PointFacade.ModifyPositions();
		TManagedArray<float>& Scales = PointFacade.ModifyPointScales();
		for (int32 i = 0; i < BranchHierarchy.Points.Num(); ++i)
		{
			Positions[i + FacadePointIndexOffset] = BranchHierarchy.Points[i];
			Scales[i + FacadePointIndexOffset] = BranchHierarchy.PointsRadii[i] > 0 ? BranchHierarchy.PointsRadii[i] : 0;
		}

		FacadeBranchIndexOffset += BranchHierarchy.Branches.Num();
		FacadePointIndexOffset += BranchHierarchy.Points.Num();
		PlantNumber += 1;
	}
}

void PV::Import::Helper::FillGrowthDataFromFoliageDescription(
	FManagedArrayCollection& Collection, 
	const FPVFoliageDescription& InFoliageDescription, 
	const TArray<FPVBranchHierarchyDescription>& InBranchHierarchies
)
{
	PV::Facades::FFoliageFacade FoliageFacade(Collection);
	PV::Facades::FPointFacade PointFacade(Collection);

	const auto FindClosestBranchSegment = [&](const FVector3f& Point, int32& OutBranchIndex, FVector3f& OutClosestPointOnBranch, int32& OutParentPointIndex)
	{
		float ClosestBranchDistSquared = MAX_FLT;
		
		OutBranchIndex = INDEX_NONE;
		OutParentPointIndex = INDEX_NONE;
		OutClosestPointOnBranch = FVector3f::ZeroVector;

		int32 BranchIndexOffset = 0;
		for (const FPVBranchHierarchyDescription& BranchHierarchy : InBranchHierarchies)
		{
			for (int32 i = 0; i < BranchHierarchy.Branches.Num(); ++i)
			{
				FVector3f ClosestPointOnBranch;
				float BranchDistSquared;
				int32 PointIndex;
				DistToBranch(Point, BranchHierarchy.Points, BranchHierarchy.Branches[i].PointIndices, ClosestPointOnBranch, BranchDistSquared, PointIndex);
				if (BranchDistSquared < ClosestBranchDistSquared)
				{
					ClosestBranchDistSquared = BranchDistSquared;

					OutBranchIndex = i + BranchIndexOffset;
					OutParentPointIndex = PointIndex;
					OutClosestPointOnBranch = ClosestPointOnBranch;
				}
			}

			BranchIndexOffset += BranchHierarchy.Branches.Num();
		}
	};

	for (int32 i = 0; i < InFoliageDescription.FoliageMeshes.Num(); ++i)
	{
		TObjectPtr<UStaticMesh> FoliageMesh = InFoliageDescription.FoliageMeshes[i];
		FoliageFacade.SetFoliageName(i, FoliageMesh ? FoliageMesh->GetPathName() : TEXT("None"));
	}

	int32 FoliageEntryIndex = 0;
	for (int32 i = 0; i < InFoliageDescription.FoliagePoints.Num(); ++i)
	{
		const FPVFoliagePointsDescription& FoliagePointsDescription = InFoliageDescription.FoliagePoints[i];
		for (int32 j = 0; j < FoliagePointsDescription.Positions.Num(); ++j)
		{
			int32 ClosestBranchIndex;
			FVector3f ClosestPointOnBranch;
			int32 ParentPointIndex;
			FindClosestBranchSegment(FoliagePointsDescription.Positions[j], ClosestBranchIndex, ClosestPointOnBranch, ParentPointIndex);

			check(ClosestBranchIndex != INDEX_NONE);
			check(ParentPointIndex != INDEX_NONE);

			const float FoliageLengthFromRoot = PointFacade.GetLengthFromRoot(ParentPointIndex) + (PointFacade.GetPosition(ParentPointIndex) - ClosestPointOnBranch).Size();

			PV::Facades::FFoliageEntryData FoliageEntry;
			FoliageEntry.NameId = FoliagePointsDescription.FoliageIndices[j];
			FoliageEntry.BranchId = ClosestBranchIndex;
			FoliageEntry.PivotPoint = FoliagePointsDescription.Positions[j];
			FoliageEntry.UpVector = FoliagePointsDescription.Orientations[j].GetUpVector();
			FoliageEntry.NormalVector = FoliagePointsDescription.Orientations[j].GetRightVector();
			FoliageEntry.Scale = FoliagePointsDescription.Scales[j].GetAbsMax();
			FoliageEntry.LengthFromRoot = FoliageLengthFromRoot;
			FoliageEntry.ParentBoneID = ClosestBranchIndex;
			FoliageFacade.SetFoliageEntry(FoliageEntryIndex, FoliageEntry);

			TArray<int32> FoliageEntryIdsForBranch = FoliageFacade.GetFoliageEntryIdsForBranch(ClosestBranchIndex);
			FoliageEntryIdsForBranch.Add(FoliageEntryIndex);
			FoliageFacade.SetFoliageIdsArray(ClosestBranchIndex, MoveTemp(FoliageEntryIdsForBranch));

			FoliageEntryIndex++;
		}
	}
}

void PV::Import::Helper::ComputeLengthFromRoot(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade)
{
	PV::FacadeHelper::WalkBranches(PlantFacade, BranchFacade, [&](int32 BranchIndex)->bool
	{
		TManagedArray<float>& LengthFromRoots = PointFacade.ModifyLengthFromRoots();
		TManagedArray<float>& LengthFromSeeds = PointFacade.ModifyLengthFromSeeds();

		const TArray<int32>& CurrentBranchPoints = BranchFacade.GetPoints(BranchIndex);
		check(CurrentBranchPoints.Num() > 0);

		const int32 FirstPointIndex = CurrentBranchPoints[0];
		const int32 ParentBranchIndex = BranchFacade.GetParentBranchIndex(BranchIndex);

		if (ParentBranchIndex == INDEX_NONE)
		{
			LengthFromRoots[FirstPointIndex] = 0.f; // No parent, length to root is 0
			LengthFromSeeds[FirstPointIndex] = 0.f;
		}
		else
		{
			const TArray<int32>& ParentBranchPoints = BranchFacade.GetPoints(ParentBranchIndex);
			check(ParentBranchPoints.Num() > 0);

			const FVector3f& FirstPoint = PointFacade.GetPosition(FirstPointIndex);

			int32 ClosestParentPointIndex = ParentBranchPoints[0];
			float ClosestParentPointDistSquared = (PointFacade.GetPosition(ClosestParentPointIndex) - FirstPoint).SizeSquared();

			for (int32 i = 1; i < ParentBranchPoints.Num(); ++i)
			{
				const int32 PointIndex = ParentBranchPoints[i];
				const FVector3f ParentPoint = PointFacade.GetPosition(PointIndex);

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
						return (PointFacade.GetPosition(NextPointIndex) - PointFacade.GetPosition(PointIndex)).GetSafeNormal();
					}

					if (i > 0)
					{
						const int32 PrevPointIndex = ParentBranchPoints[i - 1];
						return (PointFacade.GetPosition(PointIndex) - PointFacade.GetPosition(PrevPointIndex)).GetSafeNormal();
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

			LengthFromRoots[FirstPointIndex] = LengthFromRoots[ClosestParentPointIndex] + (ClosestParentPointDistSquared > 0 ? FMath::Sqrt(ClosestParentPointDistSquared) : 0);
			LengthFromSeeds[FirstPointIndex] = LengthFromRoots[FirstPointIndex];
		}

		for (int32 i = 1; i < CurrentBranchPoints.Num(); ++i)
		{
			const int32 PointIndex = CurrentBranchPoints[i];
			const int32 PrevPointIndex = CurrentBranchPoints[i - 1];

			const FVector3f& Position = PointFacade.GetPosition(PointIndex);
			const FVector3f& PrevPosition = PointFacade.GetPosition(PrevPointIndex);

			LengthFromRoots[PointIndex] = LengthFromRoots[PrevPointIndex] + (Position - PrevPosition).Size();
			LengthFromSeeds[PointIndex] = LengthFromRoots[PointIndex];
		}

		return true;
	});
}

void PV::Import::Helper::ComputeBudDevelopment(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade)
{
	/*
		0_Generatation: Generation is assumed to be the number of parents in the parents array and does not account for codominant structures. 
		1_Age: Assuming the hierarchy is already extracted, starting a loop at the seed point and adding a value of 1 to all the connected points will result in an attribute resembling the age. 
		       In the case of PVE there is no connection between a child and its parents so other metrics need to be implemented E.g utilizing branchSourceBudNumber or getting all points within a given distance.
		2_Branch_Age: Branch age is simply the age of the first point on each branch.
		3_Age_Senescence: Is defaulted to zero due to a lack of data and zero being the safest assumption.
		4_Light_Senescence: Same as Age senescence.
		5_Relative_Age: Same as age.
	*/

	PV::FacadeHelper::WalkPlantPoints<int32, PV::FacadeHelper::EWalkBranchMode::FusedPoints>(
		PlantFacade, 
		BranchFacade, 
		PointFacade,
		0, 
		[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32& NumWalkedPoints)->bool
		{
			NumWalkedPoints += 1;

			const TArray<int32>& CurrentBranchPoints = BranchFacade.GetPoints(BranchIndex);
			check(CurrentBranchPoints.Num() > 0);

			const int32 FirstPointIndex = CurrentBranchPoints[0];
			const int32 BranchAge = PointIndex == FirstPointIndex ? NumWalkedPoints : PointFacade.GetBudAge(FirstPointIndex);

			TArray<int32> BudDevelopment = {
				/*0_Generatation*/ BranchFacade.GetParents(BranchIndex).Num() + 1,
				/*1_Age*/ NumWalkedPoints,
				/*2_Branch_Age*/ BranchAge,
				/*3_Age_Senescence*/ 0,
				/*4_Light_Senescence*/ 0,
				/*5_Relative_Age*/ NumWalkedPoints
			};

			PointFacade.SetBudDevelopment(PointIndex, MoveTemp(BudDevelopment));

			return true;
		}
	);
}

void PV::Import::Helper::ComputeBudDirections(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade)
{
	/*
		0_Apical: Apical is generated by getting the direction from the previous point to the current point, unless its the last.
		          The last point is the direction of the current point to the next.
		1_Axillary: This is set by using a phyllotaxy looping over the points. If the current point in an iteration has a child, 
		            the axillary direction will be set to the orthogonalized apical direction of the child and the phyllotaxy will reset at that point.
		2_Light_Optimal: Is set to Apical
		3_Light_Sub_Optimal: Is set to Apical.
		4_Guide_Curve: Is set to Apical.
		5 Up_Vector: This is created by operating over the prims in hierarchical order. For the root point of each plant we compute an orthogonal vector 
		             between the ground plane and the Apical direction. From here we run a parallel transport of the vector throughout the branch. 
					 For the direct children we compute the dihedral matrix between the parent apical and the child apical direction, transform the parent 
					 up vector by this matrix and continue the parallel transport. This is repeated until the hierarchy is exhausted.
	*/

	PV::FacadeHelper::WalkPlantPoints<int32, PV::FacadeHelper::EWalkBranchMode::FusedPoints>(
		PlantFacade,
		BranchFacade,
		PointFacade,
		INDEX_NONE,
		[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32& PrevPointIndex)->bool
		{
			const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);

			const FVector3f Apical = [&]()->FVector3f
			{
				if (BranchPointIndex < BranchPoints.Num() - 1)
				{
					const int32 NextPointIndex = BranchPoints[BranchPointIndex + 1];
					return (PointFacade.GetPosition(NextPointIndex) - PointFacade.GetPosition(PointIndex)).GetSafeNormal();
				}
				else if (BranchPointIndex > 0)
				{
					const int32 PrevPointIndex = BranchPoints[BranchPointIndex - 1];
					return (PointFacade.GetPosition(PointIndex) - PointFacade.GetPosition(PrevPointIndex)).GetSafeNormal();
				}

				ensure(false); // We should never be able to get here unless we have a branch with only 1 point
				return FVector3f::UpVector;
			}();

			const FVector3f UpVector = FRotationMatrix44f::MakeFromZX(Apical, FVector3f::ForwardVector).ToQuat().GetRightVector() * -1;
			const FVector3f PrevAxillary = PrevPointIndex == INDEX_NONE ? FVector3f::ForwardVector : PointFacade.GetBudDirection(PrevPointIndex)[1];
			const FVector3f Axillary = FQuat4f(Apical, FMath::DegreesToRadians(135.f)).RotateVector(PrevAxillary);

			TArray<FVector3f> BudDirections = {
				/*0_Apical*/Apical,
				/*1_Axillary*/Axillary,
				/*2_Light_Optimal*/Apical,
				/*3_Light_Sub_Optimal*/Apical,
				/*4_Guide_Curve*/Apical,
				/*Up_Vector*/UpVector
			};

			PointFacade.SetBudDirections(PointIndex, MoveTemp(BudDirections));

			PrevPointIndex = PointIndex;

			return true;
		}
	);
}

void PV::Import::Helper::InterpolatePointsScales(PV::Facades::FPointFacade& PointFacade, const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPlantFacade& PlantFacade)
{
	PV::FacadeHelper::WalkBranches(PlantFacade, BranchFacade, [&](int32 BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);

		float CurrentPointScale = PointFacade.GetPointScale(BranchPoints.Last());
		float CurrentLengthFromRoot = PointFacade.GetLengthFromRoot(BranchPoints.Last());

		for (int32 i = BranchPoints.Num() - 1; i >= 0; --i)
		{
			float NextValidScale = -1;
			float NextValidScale_LengthFromRoot = -1;
			int32 NextValidScale_Index = INDEX_NONE;

			for (int32 j = i - 1; j >= 0; --j)
			{
				const int32 PointIndex = BranchPoints[j];
				const float PointScale = PointFacade.GetPointScale(PointIndex);
				if (PointScale > 0)
				{
					NextValidScale = PointScale;
					NextValidScale_LengthFromRoot = PointFacade.GetLengthFromRoot(PointIndex);
					NextValidScale_Index = j;
					break;
				}
			}

			if (NextValidScale_Index == INDEX_NONE)
			{
				for (int32 j = i - 1; j >= 0; --j)
				{
					PointFacade.SetPointScale(BranchPoints[j], CurrentPointScale);
				}
				break;
			}

			if (NextValidScale_Index == i - 1)
			{
				CurrentPointScale = PointFacade.GetPointScale(BranchPoints[NextValidScale_Index]);
				continue;
			}

			for (int32 j = i - 1; j >= NextValidScale_Index; --j)
			{
				const int32 PointIndex = BranchPoints[j];
				const float PointLengthFromRoot = PointFacade.GetLengthFromRoot(PointIndex);
				const float Alpha = FMath::GetMappedRangeValueClamped(FVector2D(CurrentLengthFromRoot, NextValidScale_LengthFromRoot), FVector2D(0, 1), PointLengthFromRoot);
				const float PointScale = FMath::Lerp(CurrentPointScale, NextValidScale, Alpha);
				PointFacade.SetPointScale(PointIndex, PointScale);
			}

			CurrentPointScale = NextValidScale;
			CurrentLengthFromRoot = NextValidScale_LengthFromRoot;
			i = NextValidScale_Index + 1;
		}

		return true;
	});
}

bool PV::Import::Helper::SplitFusedPoints(FManagedArrayCollection& Collection)
{
	PV::Facades::FBranchFacade BranchFacade(Collection);

	if (!Collection.HasGroup(PV::GroupNames::PointGroup) || !Collection.HasGroup(PV::GroupNames::BranchGroup))
	{
		return false;
	}

	auto& BranchPointsAttribute = Collection.ModifyAttribute<TArray<int32>>(PV::AttributeNames::BranchPoints, PV::GroupNames::BranchGroup);
	auto& BranchParentNumberAttribute = Collection.ModifyAttribute<int32>(PV::AttributeNames::BranchParentNumber, PV::GroupNames::BranchGroup);

	for (int32 i = 0; i < BranchPointsAttribute.Num(); ++i)
	{
		const int32 BranchIndex = i;
		if (BranchParentNumberAttribute[BranchIndex] == 0)
		{
			continue;
		}

		auto& PointPositionAttribute = Collection.ModifyAttribute<FVector3f>(PV::AttributeNames::PointPosition, PV::GroupNames::PointGroup);
		auto& LengthFromRootAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::LengthFromRoot, PV::GroupNames::PointGroup);
		auto& LengthFromSeedAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::LengthFromSeed, PV::GroupNames::PointGroup);
		auto& PointScaleGradientAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::PointScaleGradient, PV::GroupNames::PointGroup);
		auto& HullGradientAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::HullGradient, PV::GroupNames::PointGroup);
		auto& MainTrunkGradientAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::MainTrunkGradient, PV::GroupNames::PointGroup);
		auto& GroundGradientAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::GroundGradient, PV::GroupNames::PointGroup);
		auto& PointScaleAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::PointScale, PV::GroupNames::PointGroup);
		auto& BudDirectionAttribute = Collection.ModifyAttribute<TArray<FVector3f>>(PV::AttributeNames::BudDirection, PV::GroupNames::PointGroup);
		auto& BranchGradientAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::BranchGradient, PV::GroupNames::PointGroup);
		auto& BudHormoneLevelsAttribute = Collection.ModifyAttribute<TArray<float>>(PV::AttributeNames::BudHormoneLevels, PV::GroupNames::PointGroup);
		auto& PlantGradientAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::PlantGradient, PV::GroupNames::PointGroup);
		auto& BudNumberAttribute = Collection.ModifyAttribute<int32>(PV::AttributeNames::BudNumber, PV::GroupNames::PointGroup);
		auto& NjordPixelIndexAttribute = Collection.ModifyAttribute<float>(PV::AttributeNames::NjordPixelIndex, PV::GroupNames::PointGroup);
		auto& BudLightDetectedAttribute = Collection.ModifyAttribute<TArray<float>>(PV::AttributeNames::BudLightDetected, PV::GroupNames::PointGroup);
		auto& BudDevelopmentAttribute = Collection.ModifyAttribute<TArray<int32>>(PV::AttributeNames::BudDevelopment, PV::GroupNames::PointGroup);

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
		HullGradientAttribute[NewPointIndex] = HullGradientAttribute[PrevPointIndex];
		MainTrunkGradientAttribute[NewPointIndex] = MainTrunkGradientAttribute[PrevPointIndex];
		GroundGradientAttribute[NewPointIndex] = GroundGradientAttribute[PrevPointIndex];
		PointScaleAttribute[NewPointIndex] = PointScaleAttribute[PrevPointIndex];
		BudDirectionAttribute[NewPointIndex] = BudDirectionAttribute[PrevPointIndex];
		BranchGradientAttribute[NewPointIndex] = BranchGradientAttribute[PrevPointIndex];
		BudHormoneLevelsAttribute[NewPointIndex] = BudHormoneLevelsAttribute[PrevPointIndex];
		PlantGradientAttribute[NewPointIndex] = PlantGradientAttribute[PrevPointIndex];
		BudNumberAttribute[NewPointIndex] = BudNumberAttribute[PrevPointIndex];
		NjordPixelIndexAttribute[NewPointIndex] = NjordPixelIndexAttribute[PrevPointIndex];
		BudLightDetectedAttribute[NewPointIndex] = BudLightDetectedAttribute[PrevPointIndex];
		BudDevelopmentAttribute[NewPointIndex] = BudDevelopmentAttribute[PrevPointIndex];
	}

	return true;
}

void PV::Import::Helper::ConnectDisconnectedBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy)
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
			const float PercentageDiff = FMath::Abs(PointDistances[ClosestPointIndex] - PointDistances[i]) / PointDistances[i];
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

			for (const FPointRef& PointRef : PointsRefs[SwappedPointIndex])
			{
				InOutBranchHierarchy.Branches[PointRef.BranchIndex].PointIndices[PointRef.PointIndicesIndex] = PointIndex;
			}

			PointsRefs[PointIndex] = MoveTemp(PointsRefs[SwappedPointIndex]);
		}
	}
}

void PV::Import::Helper::FuseCollinearBranches(FPVBranchHierarchyDescription& InOutBranchHierarchy)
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

bool PV::Import::Helper::GenerateGrowthDataFromPlantDescription(FManagedArrayCollection& OutCollection, const FPVPlantDescription& InPlantDescription)
{
	const TArray<FPVBranchHierarchyDescription>& InBranchHierarchies = InPlantDescription.BranchHierarchies;
	const FPVFoliageDescription& InFoliageDescription = InPlantDescription.Foliage;

	if (InBranchHierarchies.Num() < 1)
	{
		return false;
	}

	for (const FPVBranchHierarchyDescription& BranchHierarchy : InBranchHierarchies)
	{
		if (BranchHierarchy.ValidateHierarchy() != FPVBranchHierarchyDescription::EValidateHierarchyResult::Success)
		{
			return false;
		}
	}

	const int32 NumBranchPoints = InPlantDescription.GetNumBranchPoints();
	const int32 NumFoliagePoints = InPlantDescription.GetNumFoliagePoints();
	const int32 NumBranches = InPlantDescription.GetNumBranches();
	const int32 NumFoliageMeshes = InFoliageDescription.FoliageMeshes.Num();

	CreateEmptyGrowthData(OutCollection, NumBranchPoints, NumFoliagePoints, NumBranches, NumFoliageMeshes);
	FillGrowthDataFromBranchHierarchyDescription(OutCollection, InBranchHierarchies);
	FillGrowthDataFromFoliageDescription(OutCollection, InFoliageDescription, InBranchHierarchies);

	PV::Facades::FPointFacade PointFacade(OutCollection);
	const PV::Facades::FBranchFacade BranchFacade(OutCollection);
	const PV::Facades::FPlantFacade PlantFacade(OutCollection);

	ComputeLengthFromRoot(PointFacade, BranchFacade, PlantFacade);
	ComputeBudDevelopment(PointFacade, BranchFacade, PlantFacade);
	ComputeBudDirections(PointFacade, BranchFacade, PlantFacade);
	InterpolatePointsScales(PointFacade, BranchFacade, PlantFacade);

	SplitFusedPoints(OutCollection); // NOTE: Important that this is done last as ComputeBudDevelopment and ComputeBudDirections relies on fused points to traverse the tree

	return true;
}

bool PV::Import::Helper::GenerateProceduralVegetationPresetFromPlantDescription(const FPVPlantDescription& InPlantDescription, UProceduralVegetationPreset* InOutProceduralVegetationPreset)
{
	FManagedArrayCollection Collection;
	if (!GenerateGrowthDataFromPlantDescription(Collection, InPlantDescription))
	{
		return false;
	}

	InOutProceduralVegetationPreset->Modify();
	InOutProceduralVegetationPreset->Variants.Reset();
	InOutProceduralVegetationPreset->Variants.Add(TEXT("Default"), Collection);
	InOutProceduralVegetationPreset->FillVariationInfo();
	InOutProceduralVegetationPreset->PostEditChange();

	return true;
}

void PV::Import::Helper::DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices, FVector3f& OutClosestPoint, float& OutDistSquared, int32& OutPointIndex)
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

float PV::Import::Helper::DistToBranch(const FVector3f& Point, const TArray<FVector3f>& Points, const TArray<int32>& BranchPointIndices)
{
	FVector3f ClosestPoint;
	float ClosestDistSquared = MAX_FLT;
	int32 PointIndex;
	DistToBranch(Point, Points, BranchPointIndices, ClosestPoint, ClosestDistSquared, PointIndex);

	return ClosestDistSquared > 0 ? FMath::Sqrt(ClosestDistSquared) : 0;
}

TArray<int32> PV::Import::Helper::EstimateBranchHierarchy(const TArray<FVector3f>& Points, const TArray<TArray<int32>>& Branches, int32 RootBranchIndex)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::Helper::EstimateBranchHierarchy);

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
			Helper::DistToBranch(BranchRootPoint, Points, Branches[j], ClosestPointOnBranch, BranchDistSquared, ClosestPointIndex);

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

int32 PV::Import::Helper::FindRootBranch(const TArray<FVector3f>& InPoints, const TArray<TArray<int32>>& BranchIndices)
{
	float LowestRootPoint = MAX_FLT;
	int32 LowestRootPointIdx = INDEX_NONE;
	for (int32 i = 0; i < BranchIndices.Num(); ++i)
	{
		const TArray<int32>& Branch = BranchIndices[i];
		if (InPoints[Branch[0]].Z < LowestRootPoint)
		{
			LowestRootPoint = InPoints[Branch[0]].Z;
			LowestRootPointIdx = i;
		}
	}
	return LowestRootPointIdx;
}

FPVBranchHierarchyDescription PV::Import::Helper::CreateBranchHierarchyFromPoints(const TArray<FVector3f>& InPoints, const TArray<float>& InPointsRadii, const TArray<TArray<int32>>& InBranchPointIndices)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PV::Import::Helper::CreateBranchHierarchyFromPoints);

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
