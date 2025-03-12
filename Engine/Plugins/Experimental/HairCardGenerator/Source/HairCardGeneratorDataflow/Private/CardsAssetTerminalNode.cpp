// Copyright Epic Games, Inc. All Rights Reserved.

#include "CardsAssetTerminalNode.h"

#include "BuildCardsSettingsNode.h"
#include "GroomCollectionFacades.h"
#include "GroomEdit.h"
#include "HairCardGenControllerBase.h"
#include "HairCardGeneratorEditorModule.h"
#include "HairCardGeneratorEditorSettings.h"
#include "Dataflow/DataflowObjectInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CardsAssetTerminalNode)

namespace UE::Groom::Private
{
}

void FCardsAssetTerminalNode::SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const
{
	if (UGroomAsset* GroomAsset = Cast<UGroomAsset>(Asset.Get()))
	{
		TArray<FGroomCardsSettings> LocalSettings = GetValue<TArray<FGroomCardsSettings>>(Context, &CardsSettings);

		if(GroomAsset && !GroomAsset->GetHairGroupsCards().IsEmpty() && (LocalSettings.Num() == GroomAsset->GetHairGroupsCards().Num()))
		{
			GroomAsset->Modify();
			int32 GroupIndex = 0;
			for(FHairGroupsCardsSourceDescription& HairCardsDescription : GroomAsset->GetHairGroupsCards())
			{
				FHairCardGeneratorUtils::BuildCardsAssets(GroomAsset, HairCardsDescription,
					LocalSettings[GroupIndex].GenerationSettings,  LocalSettings[GroupIndex].GenerationFlags);
				++GroupIndex;
			}
		}
	}
}

void FCardsAssetTerminalNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	const FManagedArrayCollection& InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	SetValue(Context, InCollection, &Collection);
}



