// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/ProcLHGrid.h"

#if WITH_EDITOR
#include "Algo/RemoveIf.h"
#include "Algo/Unique.h"
#include "Compiler/CellCoord.h"
#include "Misc/HashBuilder.h"
#include "TreeParser.h"

FProcLHGrid::FProcLHGrid()
{}

bool FProcLHGrid::Execute(const FGraphCompiler& InCompiler, FGraphCompiler::FIntermediateGraphTree& InOutIGT)
{
	using namespace UE::EntityStreaming;

	const FCellCoord ContainerNode(0, 0, 0, 0, -1);
	const FCellCoord NonSpatialNode(0, 0, 0, 0, -2);

	check(!InOutIGT.IsEmpty());

	TArray<FCellCoord> NodeCellCoords;
	NodeCellCoords.AddDefaulted(InOutIGT.Num());
	{
		FGraphCompiler::FIGTParserProfile IGTParserProfile(InOutIGT);

		UE::FTreeParser::ParseDirectedAcyclic(0, IGTParserProfile,
			[](int32 NodeIndex)
			{
				return UE::FTreeParser::EParseAction::Continue;
			},
			[&InOutIGT, &NodeCellCoords, &ContainerNode, &NonSpatialNode](int32 NodeIndex)
			{
				if (InOutIGT[NodeIndex].bIsSpatial)
				{
					FGraphCompiler::FCellNode& Node = InOutIGT[NodeIndex];
					NodeCellCoords[NodeIndex] = FCellCoord::FromBoundsAndStreamingDistance(Node.Bounds, Node.StreamingDistance);

					int32 Index = 0;
					for (const int32 DependentIndex : Node.Dependents)
					{
						Index = FMath::Max(Index, NodeCellCoords[DependentIndex].Index);
					}
					NodeCellCoords[NodeIndex].Index = Index;
					for (const int32 DependentIndex : Node.Dependents)
					{
						if (NodeCellCoords[NodeIndex] != NodeCellCoords[DependentIndex])
						{
							NodeCellCoords[NodeIndex].Index++;
							break;
						}
					}
				}
				else
				{
					NodeCellCoords[NodeIndex] = NodeIndex ? NonSpatialNode : ContainerNode;
				}

				return UE::FTreeParser::EParseAction::Continue;
			});
	}

	TMap<FCellCoord, TArray<int32>> Cells;
	for (int32 NodeIndex = 0; NodeIndex < InOutIGT.Num(); NodeIndex++)
	{
		Cells.FindOrAdd(NodeCellCoords[NodeIndex]).Add(NodeIndex);
	}

	TMap<int32, int32> CellIndexRemap;
	TArray<FGraphCompiler::FCellNode> PackedCellNodes;
	for (const TPair<FCellCoord, TArray<int32>>& Cell : Cells)
	{
		const int32 PackedCellIndex = PackedCellNodes.Emplace();

		FGuid CellGuid;
		FBox CellBounds;
		TOptional<bool> IsSpatial;
		TArray<FGraphCompiler::FCellNode::FEntity> CellEntities;
		TArray<FGraphCompiler::FCellNode::FEntity> CellInnerEntities;
		TSet<FTopLevelAssetPath> CellAssets;
		TSet<int32> CellDependents;
		TSet<int32> CellPrerequisites;
		for (int32 CellNodeIndex : Cell.Value)
		{
			const FGraphCompiler::FCellNode& CellNode = InOutIGT[CellNodeIndex];
			const FCellCoord& CellCoord = NodeCellCoords[CellNodeIndex];

			bool bCellRootEntity = true;
			for (const int32 PrerequisiteIndex : InOutIGT[CellNodeIndex].Prerequisites)
			{
				if (NodeCellCoords[PrerequisiteIndex] == CellCoord)
				{
					bCellRootEntity = false;
					break;
				}
			}

			if (bCellRootEntity)
			{
				CellGuid = FGuid::CombineValid(CellGuid, CellNode.Guid);
				CellEntities += CellNode.Entities;
			}
			else
			{
				CellInnerEntities += CellNode.Entities;
			}

			CellBounds += CellNode.Bounds;
			check(!IsSpatial.IsSet() || IsSpatial == CellNode.bIsSpatial);
			IsSpatial = CellNode.bIsSpatial;
			CellInnerEntities += CellNode.InnerEntities;
			CellAssets.Append(CellNode.Assets);
			CellDependents.Append(CellNode.Dependents);
			CellPrerequisites.Append(CellNode.Prerequisites);

			CellIndexRemap.Add(CellNodeIndex, PackedCellIndex);
		}
		check(CellGuid.IsValid());

		FGraphCompiler::FCellNode& CellNode = PackedCellNodes[PackedCellIndex];

		CellNode.Guid = CellGuid;
		CellNode.Bounds = CellBounds;
		CellNode.bIsSpatial = *IsSpatial;
		CellNode.StreamingDistance = Cell.Key.Size;
		CellNode.Entities = CellEntities;
		CellNode.InnerEntities = CellInnerEntities;
		CellNode.Assets = CellAssets.Array();
		CellNode.Dependents = CellDependents.Array();
		CellNode.Prerequisites = CellPrerequisites.Array();
	}

	for (FGraphCompiler::FCellNode& PackedCellNode : PackedCellNodes)
	{
		for (int32& Dependent : PackedCellNode.Dependents)
		{
			Dependent = CellIndexRemap[Dependent];
		}

		for (int32& Prerequisite : PackedCellNode.Prerequisites)
		{
			Prerequisite = CellIndexRemap[Prerequisite];
		}
	}

	for (int32 PackedCellIndex = 0; PackedCellIndex < PackedCellNodes.Num(); PackedCellIndex++)
	{
		FGraphCompiler::FCellNode& CellNode = PackedCellNodes[PackedCellIndex];

		CellNode.Dependents.SetNum(Algo::RemoveIf(CellNode.Dependents, 
			[PackedCellIndex](int32 DependentIndex)
			{
				return DependentIndex == PackedCellIndex;
			}));

		CellNode.Prerequisites.SetNum(Algo::RemoveIf(CellNode.Prerequisites, 
			[PackedCellIndex](int32 PrerequisiteIndex)
			{
				return PrerequisiteIndex == PackedCellIndex;
			}));

		CellNode.Prerequisites.Sort();
		CellNode.Prerequisites.SetNum(Algo::Unique(CellNode.Prerequisites));

		CellNode.Dependents.Sort();
		CellNode.Dependents.SetNum(Algo::Unique(CellNode.Dependents));
	}

	FGraphCompiler::FIGTParserProfile PackedCellNodesParserProfile(PackedCellNodes);

	UE::FTreeParser::ParseDirectedAcyclic(
		0,
		PackedCellNodesParserProfile,
		[](int32 NodeIndex)
		{
			return UE::FTreeParser::EParseAction::Continue;
		},
		[&PackedCellNodes](int32 NodeIndex)
		{
			FGraphCompiler::FCellNode& CellNode = PackedCellNodes[NodeIndex];
			for (int32 DependentIndex : CellNode.Dependents)
			{
				FGraphCompiler::FCellNode& DependentCellNode = PackedCellNodes[DependentIndex];
				CellNode.Bounds += DependentCellNode.Bounds;
			}

			return UE::FTreeParser::EParseAction::Continue;
		});

	InOutIGT = MoveTemp(PackedCellNodes);

	return true;
}

#endif // WITH_EDITOR
