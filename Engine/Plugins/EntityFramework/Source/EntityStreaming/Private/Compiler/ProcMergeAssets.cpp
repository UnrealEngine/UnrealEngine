// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/ProcMergeAssets.h"

#if WITH_EDITOR
#include "TreeParser.h"

bool FProcMergeAssets::Execute(const FGraphCompiler& InCompiler, FGraphCompiler::FIntermediateGraphTree& InOutIGT)
{
	FGraphCompiler::FIGTParserProfile IGTParserProfile(InOutIGT);

	const TArray<int32> RootNodeIndices = FGraphCompiler::GetRootNodeIndices(InOutIGT);

	for (int32 Pass = 0; Pass < 2; Pass++)
	{
		for (const int32 RootNodeIndex : RootNodeIndices)
		{
			UE::FTreeParser::ParseDirectedAcyclic(
				RootNodeIndex,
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
						// An asset moved here loads with this cell, so it is only taken from dependents with the same streaming
						// filters: taking it from a cell with other filters would load it while that cell is filtered out.
						// It still has to be in every dependent, as without filters: a dependent with other filters stops the merge.
						bool bCanMerge = true;
						for (int32 DependentIndex : CellNode.Dependents)
						{
							FGraphCompiler::FCellNode& DependentCellNode = InOutIGT[DependentIndex];
							if (DependentCellNode.Filters != CellNode.Filters)
							{
								bCanMerge = false;
								break;
							}

							// A dependent counts once for an asset, however many times it lists it
							TSet<FTopLevelAssetPath> CountedAssets;
							for (const FTopLevelAssetPath& DependentAsset : DependentCellNode.Assets)
							{
								bool bAlreadyCounted = false;
								CountedAssets.Add(DependentAsset, &bAlreadyCounted);
								if (!bAlreadyCounted)
								{
									DependentAssets.FindOrAdd(DependentAsset)++;
								}
							}
						}

						if (bCanMerge)
						{
							for (TPair<FTopLevelAssetPath, int32> DependentAssetPair : DependentAssets)
							{
								if (DependentAssetPair.Value == CellNode.Dependents.Num())
								{
									CellNode.Assets.AddUnique(DependentAssetPair.Key);
								}
							}
						}
					}

					return UE::FTreeParser::EParseAction::Continue;
				});
		}
	}

	return true;
}

#endif // WITH_EDITOR