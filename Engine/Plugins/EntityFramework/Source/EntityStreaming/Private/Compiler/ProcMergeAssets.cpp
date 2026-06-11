// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/ProcMergeAssets.h"

#if WITH_EDITOR
#include "TreeParser.h"

bool FProcMergeAssets::Execute(const FGraphCompiler& InCompiler, FGraphCompiler::FIntermediateGraphTree& InOutIGT)
{
	FGraphCompiler::FIGTParserProfile IGTParserProfile(InOutIGT);

	for (int32 Pass = 0; Pass < 2; Pass++)
	{
		UE::FTreeParser::ParseDirectedAcyclic(
			0,
			IGTParserProfile,
			[&InOutIGT, Pass](int32 NodeIndex)
			{
				if (Pass)
				{
					FGraphCompiler::FCellNode& CellNode = InOutIGT[NodeIndex];

					for (int32 DependentIndex : CellNode.Dependents)
					{
						FGraphCompiler::FCellNode& DependentCellNode = InOutIGT[DependentIndex];

						for (const FTopLevelAssetPath& Asset : CellNode.Assets)
						{
							DependentCellNode.Assets.Remove(Asset);
						}
					}
				}

				return UE::FTreeParser::EParseAction::Continue;
			},
			[&InOutIGT, Pass](int32 NodeIndex)
			{
				if (!Pass)
				{
					TMap<FTopLevelAssetPath, int32> DependentAssets;

					FGraphCompiler::FCellNode& CellNode = InOutIGT[NodeIndex];
					for (int32 DependentIndex : CellNode.Dependents)
					{
						FGraphCompiler::FCellNode& DependentCellNode = InOutIGT[DependentIndex];
				
						for (const FTopLevelAssetPath& DependentAsset : DependentCellNode.Assets)
						{
							DependentAssets.FindOrAdd(DependentAsset)++;
						}
					}

					for (TPair<FTopLevelAssetPath, int32> DependentAssetPair : DependentAssets)
					{
						if (DependentAssetPair.Value == CellNode.Dependents.Num())
						{
							CellNode.Assets.Add(DependentAssetPair.Key);
						}
					}
				}

				return UE::FTreeParser::EParseAction::Continue;
			});
	}

	return true;
}

#endif // WITH_EDITOR