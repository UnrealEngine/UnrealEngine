// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProcessors/MetaHumanWardrobeItemProcessor.h"

#include "AssetRegistry/AssetData.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

namespace UE::SemanticSearch::Private
{

	UClass &FMetaHumanWardrobeItemProcessor::GetSupportedClass() const
	{
		static UClass *WardrobeItemClass = LoadObject<UClass>(nullptr, TEXT("/Script/MetaHumanCharacterPalette.MetaHumanWardrobeItem"));
		check(WardrobeItemClass);
		return *WardrobeItemClass;
	}

	bool FMetaHumanWardrobeItemProcessor::SupportDerivedClasses() const
	{
		return false;
	}

	TSharedPtr<FJsonObject> FMetaHumanWardrobeItemProcessor::GetMetadata(const TSharedRef<const FAssetData> &InAsset) const
	{
		TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();
		return Metadata;
	}

}
