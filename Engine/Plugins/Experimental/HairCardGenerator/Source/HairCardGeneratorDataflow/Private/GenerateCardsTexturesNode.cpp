// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateCardsTexturesNode.h"

#include "GenerateCardsGeometryNode.h"
#include "GroomCollectionFacades.h"
#include "HairCardGeneratorEditorModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateCardsTexturesNode)

// Texture Attributes
const FName FGenerateCardsTexturesNode::ObjectTextureIndicesAttribute("ObjectTextureIndices");
const FName FGenerateCardsTexturesNode::CardsObjectsGroup("CardsObjects_LOD");
const FName FGenerateCardsTexturesNode::VertexTextureUVsAttribute("VertexTextureUVs");

void FGenerateCardsTexturesNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection) || Out->IsA<TArray<FGroomCardsSettings>>(&CardsSettings))
	{
		TArray<FGroomCardsSettings> OutputSettings = GetValue<TArray<FGroomCardsSettings>>(Context, &CardsSettings);
		for(FGroomCardsSettings& LODSettings : OutputSettings)
		{
			// Override the generation settings if matching the LOD index and card group
			if(TObjectPtr<UHairCardGeneratorPluginSettings> GenerationSettings = LODSettings.GenerationSettings)
			{
				for(const FCardsTextureSettings& OverideSettings : TextureSettings)
				{
					if(GenerationSettings->GetLODIndex() == OverideSettings.LODIndex || OverideSettings.LODIndex == INDEX_NONE)
					{
						for(TObjectPtr<UHairCardGeneratorGroupSettings> FilterSettings : GenerationSettings->GetFilterGroupSettings())
						{
							if(FilterSettings.Get())
							{
								if((OverideSettings.CardGroup != NAME_None && FilterSettings->ApplyToCardGroups.Contains(OverideSettings.CardGroup)) || OverideSettings.CardGroup == NAME_None)
								{
									FilterSettings->NumberOfTexturesInAtlas = OverideSettings.NumTextures;
								}
							}
						}
					}
				}
			}
		}
		if(Out->IsA<TArray<FGroomCardsSettings>>(&CardsSettings))
		{
			SetValue(Context, MoveTemp(OutputSettings), &CardsSettings);
		}
		else if (Out->IsA<FManagedArrayCollection>(&Collection))
		{
			FManagedArrayCollection GroomCollection = GetValue<FManagedArrayCollection>(Context, &Collection);

			for(FGroomCardsSettings& LODSettings : OutputSettings)
			{
				if(TObjectPtr<UHairCardGeneratorPluginSettings> GenerationSettings = LODSettings.GenerationSettings)
				{
					if(FHairCardGeneratorUtils::LoadGenerationSettings(GenerationSettings))
					{
						TArray<int32> CardsTextures;
						int32 NumTextures = 0;
						TArray<float> VertexUVs;
						
						bool bHasTextures = FHairCardGeneratorUtils::RunCardsGeneration(GenerationSettings, LODSettings.PipelineFlags,
							[&CardsTextures, &NumTextures, &VertexUVs](const TObjectPtr<const UHairCardGeneratorPluginSettings>& GenerationSettings, const int32 FilterIndex, const uint8 GenFlags)
						{
							return FHairCardGeneratorUtils::GenerateCardsTextures(GenerationSettings, FilterIndex, GenFlags, CardsTextures, NumTextures, VertexUVs);
						}, false);
			
						if(bHasTextures)
						{
							const int32 NumCards = CardsTextures.Num()-1-NumTextures;
							
							FString CardsObjectsLODGroup = CardsObjectsGroup.ToString();
							CardsObjectsLODGroup.AppendInt(GenerationSettings->GetLODIndex());
			
							FString CardsVerticesLODGroup = FGenerateCardsGeometryNode::CardsVerticesGroup.ToString();
							CardsVerticesLODGroup.AppendInt(GenerationSettings->GetLODIndex());
							
							TManagedArray<int32>& ObjectTextureIndices = GroomCollection.AddAttribute<int32>(ObjectTextureIndicesAttribute, FName(CardsObjectsLODGroup));
							TManagedArray<FVector2f>& VertexTextureUvs = GroomCollection.AddAttribute<FVector2f>(VertexTextureUVsAttribute, FName(CardsVerticesLODGroup));
							
							GroomCollection.EmptyGroup(FName(CardsObjectsLODGroup));
							GroomCollection.AddElements(NumCards, FName(CardsObjectsLODGroup));
							
							for(int32 CardIndex = 0; CardIndex < NumCards; ++CardIndex)
							{
								ObjectTextureIndices[CardIndex] = (CardsTextures[CardIndex] < NumTextures) ? CardsTextures[NumCards+CardsTextures[CardIndex]] : INDEX_NONE;
							}
			
							TArray<FVector2f> UVsCoords;
							int32 UVsIndex = 0;
							while(UVsIndex < VertexUVs.Num())
							{
								if(VertexUVs[UVsIndex] != -1.0)
								{
									UVsCoords.Add(FVector2f(VertexUVs[UVsIndex], VertexUVs[UVsIndex+1]));
									UVsIndex += 2;
								}
								else
								{
									UVsIndex += 1;
								}
							}
							if(UVsCoords.Num() == VertexTextureUvs.Num())
							{
								for(int32 VertexIndex = 0; VertexIndex < UVsCoords.Num(); ++VertexIndex)
								{
									VertexTextureUvs[VertexIndex] = UVsCoords[VertexIndex];
								}
							}
						}
					}
				}
			}
			SetValue(Context, MoveTemp(GroomCollection), &Collection);
		}
	}
}

