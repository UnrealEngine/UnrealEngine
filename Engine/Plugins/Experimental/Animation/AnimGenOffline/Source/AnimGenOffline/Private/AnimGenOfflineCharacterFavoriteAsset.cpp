// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineCharacterFavoriteAsset.h"
#include "Serialization/Archive.h"

#include "AnimGenOfflineVersion.h"
#include "AssetRegistry/AssetData.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimGenOfflineCharacterFavoriteAsset)

void UAnimGenOfflineCharacterFavoriteAsset::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(UE::AnimGenOffline::FAnimGenOfflineVersion::GUID);
	Super::Serialize(Ar);
}

void UAnimGenOfflineCharacterFavoriteAsset::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);
	FString Metadata;
	FAnimGenOfflineCharacterFavorite RegistryFavorite = Favorite;
	FAnimGenOfflineCharacterFavorite::StaticStruct()->ExportText(Metadata, &RegistryFavorite, nullptr, nullptr, PPF_None, nullptr);
	Context.AddTag(FAssetRegistryTag("AnimGenFavoriteV1", Metadata, FAssetRegistryTag::TT_Hidden));
	Context.AddTag(FAssetRegistryTag("AnimGenOverridesDefault", bOverridesPluginDefault ? TEXT("1") : TEXT("0"), FAssetRegistryTag::TT_Hidden));
}

bool UAnimGenOfflineCharacterFavoriteAsset::ReadRegistryFavorite(const FAssetData& AssetData, FAnimGenOfflineCharacterFavorite& OutFavorite)
{
	FString Metadata;
	if (!AssetData.GetTagValue("AnimGenFavoriteV1", Metadata))
	{
		return false;
	}
	FAnimGenOfflineCharacterFavorite Parsed;
	if (!FAnimGenOfflineCharacterFavorite::StaticStruct()->ImportText(*Metadata, &Parsed, nullptr, PPF_None, nullptr, TEXT("AnimGenFavoriteV1")))
	{
		return false;
	}
	OutFavorite = MoveTemp(Parsed);
	return true;
}

