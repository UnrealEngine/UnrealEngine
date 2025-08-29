// Copyright Epic Games, Inc. All Rights Reserved.

#include "Facades/MegaPlantBoneFacade.h"
#include "MegaPlantsModule.h"
#include "Facades/MegaPlantAttributesNames.h"
#include "Facades/MegaPlantBranchFacade.h"
#include "Facades/MegaPlantPointFacade.h"

class FGeometryCollection;

namespace MegaPlants::Facades
{
	FBoneFacade::FBoneFacade(FManagedArrayCollection& InCollection)
		: BoneName(InCollection, AttributeNames::BoneName, GroupNames::BonesGroup),
		BoneParentIndex(InCollection, AttributeNames::BoneParentIndex, GroupNames::BonesGroup),
		BonePose(InCollection, AttributeNames::BonePose, GroupNames::BonesGroup),
		BonePointIndex(InCollection, AttributeNames::BonePointIndex, GroupNames::BonesGroup),
		BoneParentPointIndex(InCollection, AttributeNames::BoneParentPointIndex, GroupNames::BonesGroup),
		BoneBranchIndex(InCollection, AttributeNames::BoneBranchIndex, GroupNames::BonesGroup),
		NjordPixelIds(InCollection, AttributeNames::NjordPixelId, GroupNames::VerticesGroup)
	{}

	FBoneFacade::FBoneFacade(const FManagedArrayCollection& InCollection)
		: BoneName(InCollection, AttributeNames::BoneName, GroupNames::BonesGroup),
		BoneParentIndex(InCollection, AttributeNames::BoneParentIndex, GroupNames::BonesGroup),
		BonePose(InCollection, AttributeNames::BonePose, GroupNames::BonesGroup),
		BonePointIndex(InCollection, AttributeNames::BonePointIndex, GroupNames::BonesGroup),
		BoneParentPointIndex(InCollection, AttributeNames::BoneParentPointIndex, GroupNames::BonesGroup),
		BoneBranchIndex(InCollection, AttributeNames::BoneBranchIndex, GroupNames::BonesGroup),
		NjordPixelIds(InCollection, AttributeNames::NjordPixelId, GroupNames::VerticesGroup)
	{}

	void FBoneFacade::DefineSchema(FManagedArrayCollection& InCollection)
	{
		InCollection.AddAttribute<FString>(AttributeNames::BoneName, GroupNames::BonesGroup);
		InCollection.AddAttribute<int32>(AttributeNames::BoneParentIndex, GroupNames::BonesGroup);
		InCollection.AddAttribute<FTransform>(AttributeNames::BonePose, GroupNames::BonesGroup);
		InCollection.AddAttribute<int32>(AttributeNames::BonePointIndex, GroupNames::BonesGroup);
		InCollection.AddAttribute<int32>(AttributeNames::BoneParentPointIndex, GroupNames::BonesGroup);
		InCollection.AddAttribute<int32>(AttributeNames::BoneBranchIndex, GroupNames::BonesGroup);
		InCollection.AddAttribute<float>(AttributeNames::NjordPixelId, GroupNames::VerticesGroup);
	}

	bool FBoneFacade::IsValid() const
	{
		return NjordPixelIds.IsValid();
	}

	void FBoneFacade::GetNjordPixelIds(TArray<float>& VertexNjordIds) const
	{
		for (auto VertexBoneID : NjordPixelIds.Get())
		{
			VertexNjordIds.Add(VertexBoneID);
		}
	}

	const TManagedArray<FString>& FBoneFacade::GetBoneNames() const
	{
		return BoneName.Get();
	}

	const TManagedArray<int32>& FBoneFacade::GetBoneParentIndices() const
	{
		return BoneParentIndex.Get();
	}

	const TManagedArray<FTransform>& FBoneFacade::GetBonePoses() const
	{
		return BonePose.Get();
	}

	const TManagedArray<float>& FBoneFacade::GetNjordPixelIds() const
	{
		return NjordPixelIds.Get();
	}

	TManagedArray<float>& FBoneFacade::ModifyNjordPixelIds()
	{
		return NjordPixelIds.Modify();
	}

	TArray<FBoneNode> GetParentBranchBones(const  TArray<FBoneNode>& InBoneNodes, int32 InParentIndex)
	{
		TArray<FBoneNode> ParentBranchBones;
		for (const auto& Bone : InBoneNodes)
		{
			if (InParentIndex == Bone.BranchIndex)
			{
				ParentBranchBones.Add(Bone);
			}
		}
		return ParentBranchBones;
	}

	FBoneNode* FindBoneForPoint(const FPointFacade& PointFacade, TArray<FBoneNode>& BoneNodes, int32 BonePoint, float MaxDistance = 1.0)
	{
		const TManagedArray<FVector3f>& Positions = PointFacade.GetPositions();
		FVector BonePosition = FVector(Positions[BonePoint]);
		float BonePScale = PointFacade.GetPointScale(BonePoint);
				
		FBoneNode* FoundBone = nullptr;
				
		for (int32 NodeIdx = 0; NodeIdx < BoneNodes.Num(); ++NodeIdx)
		{
			FVector NodePosition = BoneNodes[NodeIdx].AbsolutePosition;
			FVector NextPosition = NodePosition;
			if (BoneNodes.IsValidIndex(NodeIdx + 1))
			{
				NextPosition = BoneNodes[NodeIdx + 1].AbsolutePosition;
			}

			float Dist = FMath::PointDistToSegment(BonePosition, NodePosition, NextPosition);
			if (Dist <= BonePScale * 2)
			{
				FoundBone = &BoneNodes[NodeIdx];
			}
		}

		return FoundBone;
	}
	
	void FBoneFacade::CreateBoneData(TArray<FBoneNode>& Bones) const
	{
		FPointFacade PointFacade(NjordPixelIds.GetConstCollection());
		FBranchFacade BranchFacade(NjordPixelIds.GetConstCollection());

		const TManagedArray<FVector3f>& Positions = PointFacade.GetPositions();
		TArray<int32> SortedBranchIndices;
		BranchFacade.GetSortedBranchIndicesByHierarchy(SortedBranchIndices);
		
		if (SortedBranchIndices.Num() == 0)
		{
			UE_LOG(LogMegaPlants, Log, TEXT("Cannot create bones, no branches found"));
			return;
		}

		int32 RootBranch = SortedBranchIndices[0];
		check(BranchFacade.GetPoints(RootBranch).Num() > 0);
		const int32 RootPointIndex = BranchFacade.GetPoints(RootBranch)[0];
		
		check(Positions.Num() > 0 && Positions.Num() >= RootPointIndex);
		const FVector RootPointPosition = FVector(Positions[RootPointIndex]);
		
		FBoneNode RootBoneNode{ "Root",0, INDEX_NONE, RootPointIndex, RootBranch, 1.0, FTransform{RootPointPosition}};
		Bones.Emplace(MoveTemp(RootBoneNode));

		int ParentBoneIndex = 0;
		int BoneIndex = 1;
		FVector PreviousPosition = RootPointPosition;
		
		for (int32 i = 0; i < SortedBranchIndices.Num(); ++i)
		{
			int32 BranchIndex = SortedBranchIndices[i];
			int32 BranchNumber = BranchFacade.GetBranchNumber(BranchIndex);
			UE_LOG(LogMegaPlants, Log, TEXT("Sorted i{%i} Branch Index{%i} Branch Number{%i}"), i, BranchIndex, BranchNumber);
			
			auto BranchPoints = BranchFacade.GetPoints(BranchIndex);
			
			check(BranchPoints.IsValidIndex(0));
			int32 ParentIndex = BranchFacade.GetParentBranchIndices(BranchIndex).Last();
			TArray<FBoneNode> ParentBoneNodes = GetParentBranchBones(Bones, ParentIndex);
			
			FBoneNode* FoundBoneNode = FindBoneForPoint(PointFacade, ParentBoneNodes, BranchPoints[0]);

			if (FoundBoneNode == nullptr && i != 0)
			{
				UE_LOG(LogMegaPlants, Log, TEXT("Parent bone not found for branch (%i) ParentIndex {%i}"), BranchIndex, ParentIndex);
			}
			
			ParentBoneIndex = FoundBoneNode ? FoundBoneNode->BoneIndex : ParentBoneIndex;
			PreviousPosition = FoundBoneNode ? FVector(FoundBoneNode->AbsolutePosition) : RootPointPosition;

			TArray<int32> ConnectingPoints;
			
			for (int Idx = 0; Idx < BranchPoints.Num(); Idx++)
			{
				const int32 PointIdx = BranchPoints[Idx];
				check(Positions.Num() > PointIdx && PointIdx >= 0);
				const FVector PointPosition = FVector(Positions[PointIdx]);
				const float PScale = PointFacade.GetPointScale(PointIdx);
				
				FVector NextPosition = PointPosition;
				if (BranchPoints.IsValidIndex(Idx + 1))
				{
					NextPosition = FVector(BranchPoints[Idx + 1]);
				}
				
				float NjordPixelID = PointFacade.GetNjordPixelIndex(PointIdx);

				bool IsConnectingPoint = false;
				for (auto ChildBranch : BranchFacade.GetChildren(BranchIndex))
				{
					const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(ChildBranch);
					if (ChildBranchIndex != INDEX_NONE)
					{
						const TArray<int32>& ChildPoints = BranchFacade.GetPoints(ChildBranchIndex);
						check(ChildPoints.Num() > 0);
						FVector FirstPointPosition = FVector(Positions[ChildPoints[0]]);

						float PointDistToSegment = FMath::PointDistToSegment(FirstPointPosition, PointPosition, NextPosition);
						if (PointDistToSegment <= PScale && !ConnectingPoints.Contains(ChildPoints[0]))
						{
							ConnectingPoints.Add(ChildPoints[0]);
							IsConnectingPoint = true;
						}
					}
					else
					{
						UE_LOG(LogMegaPlants, Warning, TEXT("Child branch number {%i} not found in facade, for branch {%i}"), ChildBranch, BranchFacade.GetBranchNumber(BranchIndex));
					}
				}

				bool IsLastPoint = !IsConnectingPoint && !(FMath::Frac(NjordPixelID) <= 0.0001f) && Idx == BranchPoints.Num() - 1;
				//If this point exist in the BoneNodes set it as parent Bone
				
				//UE_LOG(LogMegaPlants, Warning, TEXT("Iterating Branch Points NjordPixelId, Id{%f} PointIndex{%i} PointFacade.GetBudNumber(BranchPoints[PointIndex]){%i} BranchID{%i} ParentBoneIndex{%i} bFound{%i} FMath::Frac(NjordPixelID){%f}"),
				//	NjordPixelID, PointIdx, PointFacade.GetBudNumber(PointIdx), BranchIndex, ParentBoneIndex, FoundBoneNode ? 1 : 0 , FMath::Frac(NjordPixelID));
				
				if ((FMath::Frac(NjordPixelID) <= 0.0001f || IsConnectingPoint || IsLastPoint))
				{
					FBoneNode BoneNode;
					BoneNode.BoneName = *("Bone_" + FString::FromInt(BoneIndex));
					BoneNode.BoneIndex = BoneIndex;
					BoneNode.PointIndex = PointIdx;
					BoneNode.ParentBoneIndex = ParentBoneIndex;
					BoneNode.BranchIndex = BranchIndex;
					BoneNode.NjordPixelID = NjordPixelID;
					FVector Position = FVector(PointPosition) - PreviousPosition;
					BoneNode.AbsolutePosition = PointPosition;
					BoneNode.BoneTransform = FTransform{Position};
					Bones.Emplace(MoveTemp(BoneNode));
					ParentBoneIndex = BoneIndex;
					PreviousPosition = FVector(PointPosition);
					BoneIndex++;

					//UE_LOG(LogMegaPlants, Warning, TEXT("Creating Bone NjordPixelId, Id{%f} BoneId{%i} PointIndex{%i} ParentBoneIndex{%i} BranchID{%i}"),
					//	BoneNode.NjordPixelID, BoneNode.BoneIndex, BoneNode.PointIndex,BoneNode.ParentBoneIndex,BoneNode.BranchIndex);
				}
			}
		}
	}
}
