// Copyright Epic Games, Inc. All Rights Reserved.

#include "BuildCardsSettingsNode.h"
#include "HairCardGeneratorEditorModule.h"
#include "Dataflow/DataflowDebugDrawInterface.h"
#include "GeometryCollection/Facades/CollectionConstraintOverrideFacade.h"
#include "GeometryCollection/Facades/CollectionCurveFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BuildCardsSettingsNode)

namespace UE::CardGen::Private
{
	static void BuildStrandsPositions(const FManagedArrayCollection& GroomCollection, TArray<TArray<FVector>>& StrandsPositions)
	{
		const GeometryCollection::Facades::FCollectionCurveGeometryFacade CurvesFacade(GroomCollection);
		if (CurvesFacade.IsValid())
		{
			const int32 NumCurves = CurvesFacade.GetNumCurves();
			StrandsPositions.SetNum(NumCurves);

			int32 PointOffset = 0;
			for(int32 CurveIndex = 0; CurveIndex < NumCurves; ++CurveIndex)
			{
				const int32 NumPoints = CurvesFacade.GetCurvePointOffsets()[CurveIndex]-PointOffset;
				StrandsPositions[CurveIndex].SetNum(NumPoints);
				
				for(int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
				{
					StrandsPositions[CurveIndex][PointIndex] = FVector(CurvesFacade.GetPointRestPositions()[PointIndex + PointOffset]);
				}
				PointOffset = CurvesFacade.GetCurvePointOffsets()[CurveIndex];
			}
		}
	}
	
	static FString DisplayCardsGroups(const UGroomAsset* GroomAsset)
	{
		TArray<FName> GroupNames;
		TArray<int32> GroupCount;
		FHairCardGeneratorUtils::BuildCardsGroups(GroomAsset, GroupNames, GroupCount);

		FString CardsGroups;
		if(GroupNames.Num() == GroupCount.Num())
		{
			for(int32 GroupIndex = 0; GroupIndex < GroupNames.Num(); ++GroupIndex)
			{
				CardsGroups += FString("Cards Groups Name = ") + GroupNames[GroupIndex].ToString() + FString(" | Num Strands = ") +
					FString::FromInt(GroupCount[GroupIndex]) + FString("\n");
			}
		}
		return CardsGroups;
	}
}

FBuildCardsSettingsNode::FBuildCardsSettingsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&GroomAsset);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&CardsSettings);
}

void FBuildCardsSettingsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		FManagedArrayCollection GeometryCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		SetValue(Context, MoveTemp(GeometryCollection), &Collection);
	}
	else if (Out->IsA<TArray<FGroomCardsSettings>>(&CardsSettings))
	{
		UGroomAsset* LocalAsset = GetValue<TObjectPtr<UGroomAsset>>(Context, &GroomAsset);
		TArray<FGroomCardsSettings> OutputSettings;
		if(LocalAsset && !LocalAsset->GetHairGroupsCards().IsEmpty())
		{
			FManagedArrayCollection GeometryCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
			for(FHairGroupsCardsSourceDescription& HairCardsDescription : LocalAsset->GetHairGroupsCards())
			{
				if(HairCardsDescription.LODIndex != INDEX_NONE)
				{ 
					HairCardsDescription.Textures = FHairGroupCardsTextures();
				
					OutputSettings.AddDefaulted();
					FHairCardGeneratorUtils::BuildGenerationSettings(false, LocalAsset, HairCardsDescription,
						OutputSettings.Last().GenerationSettings, OutputSettings.Last().GenerationFlags, OutputSettings.Last().PipelineFlags);
				
					if(!FilterSettings.IsEmpty())
					{
						TArray<TArray<FName>> FilterCardGroups;
						TArray<FName> FilterGroupNames;
						for(const FGroomFilterSettings& LocalSettings : FilterSettings)
						{
							if((LocalSettings.GroupIndex == HairCardsDescription.GroupIndex) &&
								(LocalSettings.LODIndex == HairCardsDescription.LODIndex) && (HairCardsDescription.LODIndex != INDEX_NONE))
							{
								FilterCardGroups.Add(LocalSettings.CardGroups);
								FilterGroupNames.Add(LocalSettings.FilterName);
							}
						}
						OutputSettings.Last().GenerationSettings->BuildFilterGroupSettings(FilterCardGroups, FilterGroupNames);
	
						for(const FGroomFilterSettings& LocalSettings : FilterSettings)
						{
							for(TObjectPtr<UHairCardGeneratorGroupSettings> FilterGroups : OutputSettings.Last().GenerationSettings->GetFilterGroupSettings())
							{
								if (FilterGroups.Get())
								{
									if ((LocalSettings.FilterName != NAME_None && FilterGroups->GetFilterName() == LocalSettings.FilterName) || LocalSettings.FilterName == NAME_None)
									{
										FilterGroups->TargetNumberOfCards = LocalSettings.NumClumps * 3;
										FilterGroups->MaxNumberOfFlyaways = LocalSettings.NumFlyaways;
										FilterGroups->TargetTriangleCount = LocalSettings.NumTriangles;
										FilterGroups->NumberOfTexturesInAtlas = LocalSettings.NumTextures;
									}
								}
							}
						}
					}

					FHairCardGeneratorUtils::LoadGroomStrands(LocalAsset, [&GeometryCollection](TArray<TArray<FVector>>& CurvesPositions)
					{
						UE::CardGen::Private::BuildStrandsPositions(GeometryCollection, CurvesPositions);
					});
					OutputSettings.Last().GenerationSettings->UpdateStrandFilterAssignment();
				}
			}
		}
		else
		{
			SetError(Context, &CardsSettings, TEXT("No valid groom cards groups. Please add a new group in the groom hair cards tab"));
		}
		SetValue(Context, MoveTemp(OutputSettings), &CardsSettings);
	}
}


#if WITH_EDITOR
void FBuildCardsSettingsNode::DebugDraw(UE::Dataflow::FContext& Context, IDataflowDebugDrawInterface& DataflowRenderingInterface, const FDebugDrawParameters& DebugDrawParameters) const
{
	if ((DebugDrawParameters.bNodeIsSelected || DebugDrawParameters.bNodeIsPinned))
	{
		UGroomAsset* LocalAsset = const_cast<UGroomAsset*>(GroomAsset.Get());
		if (!LocalAsset)
		{
			if (const UE::Dataflow::FEngineContext* EngineContext = Context.AsType<UE::Dataflow::FEngineContext>())
			{
				LocalAsset = Cast<UGroomAsset>(EngineContext->Owner);
			}
		}
		if(LocalAsset)
		{
			FString CardsInfos = FString("Groom Asset Name : ") + LocalAsset->GetName() + FString("\n");
			CardsInfos += UE::CardGen::Private::DisplayCardsGroups(LocalAsset);
			CardsInfos +=  FString("Num Cards Generations : ") + FString::FromInt(LocalAsset->GetHairGroupsCards().Num());
			DataflowRenderingInterface.DrawOverlayText(CardsInfos);
		}
	}
}
#endif

