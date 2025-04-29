// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasoundMusicFactory.h"
#include "HarmonixMetasound/DataTypes/HarmonixMetasoundMusicAsset.h"

UHarmonixMetasoundMusicFactory::UHarmonixMetasoundMusicFactory()
{
	SupportedClass = UHarmonixMetasoundMusicAsset::StaticClass();
	bCreateNew = true;
}

FText UHarmonixMetasoundMusicFactory::GetDisplayName() const
{
	return NSLOCTEXT("Harmonix", "MetasoundMusicAssetDisplayName", "Harmonix MetaSound Music Asset");
}

UObject* UHarmonixMetasoundMusicFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UHarmonixMetasoundMusicAsset>(InParent, Class, Name, Flags, Context);
}
