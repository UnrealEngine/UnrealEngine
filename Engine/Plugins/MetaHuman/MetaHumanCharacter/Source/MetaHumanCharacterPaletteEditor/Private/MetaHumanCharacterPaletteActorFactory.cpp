// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterPaletteActorFactory.h"

#include "AssetRegistry/AssetData.h"
#include "MetaHumanCharacterActorInterface.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanCharacterPalette.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterPaletteActorFactory"

UMetaHumanCharacterPaletteActorFactory::UMetaHumanCharacterPaletteActorFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
    DisplayName = LOCTEXT("MetaHumanCharacterPaletteDisplayName", "MetaHuman Character Palette");
}

UClass* UMetaHumanCharacterPaletteActorFactory::GetDefaultActorClass(const FAssetData& AssetData)
{
	UMetaHumanCharacterPalette* Character = Cast<UMetaHumanCharacterPalette>(AssetData.GetAsset());
	if (!Character)
	{
		if (UMetaHumanCharacterInstance* CharacterInstance = Cast<UMetaHumanCharacterInstance>(AssetData.GetAsset()))
		{
			Character = CharacterInstance->GetCharacterPalette();
		}
	}

	if (Character
		&& Character->GetPipeline())
	{
		return Character->GetPipeline()->GetActorClass();
	}
	else
	{
		return nullptr;
	}
}

void UMetaHumanCharacterPaletteActorFactory::PostSpawnActor(UObject* Asset, AActor* NewActor)
{
	Super::PostSpawnActor(Asset, NewActor);

	check(NewActor->Implements<UMetaHumanCharacterActorInterface>());

	UMetaHumanCharacterInstance* CharacterInstance = Cast<UMetaHumanCharacterInstance>(Asset);
	if (!CharacterInstance)
	{
		UMetaHumanCharacterPalette* Character = CastChecked<UMetaHumanCharacterPalette>(Asset);
		CharacterInstance = Character->GetDefaultInstance();
	}

	// If CanCreateActorFrom returned true, there must be a valid Character Instance reachable
	// from this asset.
	check(CharacterInstance);

	IMetaHumanCharacterActorInterface::Execute_SetCharacterInstance(NewActor, CharacterInstance);
}

UObject* UMetaHumanCharacterPaletteActorFactory::GetAssetFromActorInstance(AActor* ActorInstance)
{
	// TODO: Find out if this function is worth implementing
	return nullptr;
}

bool UMetaHumanCharacterPaletteActorFactory::CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg)
{
	if (!AssetData.IsValid())
	{
		return false;
	}

	UMetaHumanCharacterPalette* Character = Cast<UMetaHumanCharacterPalette>(AssetData.GetAsset());
	if (!Character)
	{
		if (UMetaHumanCharacterInstance* CharacterInstance = Cast<UMetaHumanCharacterInstance>(AssetData.GetAsset()))
		{
			Character = CharacterInstance->GetCharacterPalette();
		}
	}

	if (!Character)
	{
        OutErrorMsg = LOCTEXT("NoValidAsset", "A valid MetaHuman Character Palette or Instance must be specified");
		return false;
	}

	if (!Character->GetPipeline())
	{
        OutErrorMsg = LOCTEXT("NoValidPipeline", "The Character Palette doesn't have an associated Character Pipeline");
		return false;
	}

	if (!Character->GetPipeline()->GetActorClass())
	{
        OutErrorMsg = LOCTEXT("NoActor", "The Character Pipeline doesn't specify a type of actor to spawn");
		return false;
	}

	if (!Character->GetPipeline()->GetActorClass()->ImplementsInterface(UMetaHumanCharacterActorInterface::StaticClass()))
	{
        OutErrorMsg = LOCTEXT("NoActorInterface", "The Character Pipeline's actor doesn't implement IMetaHumanCharacterActorInterface");
		return false;
	}

    return true;
}

#undef LOCTEXT_NAMESPACE
