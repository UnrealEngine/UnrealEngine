// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaData/MovieSceneShotMetaData.h"

#include "AssetRegistry/AssetData.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

#define LOCTEXT_NAMESPACE "MovieSceneShotMetaData"

namespace UE::MovieScene::ShotMetaDataDetail
{
template<typename TTagValue>
static bool ParseAssetTag(const FAssetData& InAssetData, FName InTag, TTagValue& Value)
{
	FString StringValue;
	InAssetData.GetTagValue(InTag, StringValue);
	
	// ExtendAssetRegistryTags sets "Unset" if the optional value was unset. Users could have also messed with the registry.
	if (StringValue.IsNumeric()) 
	{
		// Ok to demote int to bool
		Value = static_cast<TTagValue>(FCString::Atoi(*StringValue));
		return true;
	}
	return false;
}
}

const FName UMovieSceneShotMetaData::AssetRegistryTag_bIsNoGood(TEXT("AssetRegistryTag_MovieScene_bIsNoGood"));
const FName UMovieSceneShotMetaData::AssetRegistryTag_bIsFlagged(TEXT("AssetRegistryTag_MovieScene_bIsFlagged"));
const FName UMovieSceneShotMetaData::AssetRegistryTag_FavoriteRating(TEXT("AssetRegistryTag_MovieScene_FavoriteRating"));

bool UMovieSceneShotMetaData::GetIsNoGoodByAssetData(const FAssetData& InAssetData, bool& bOutNoGood)
{
	return UE::MovieScene::ShotMetaDataDetail::ParseAssetTag(InAssetData, AssetRegistryTag_bIsNoGood, bOutNoGood);
}

bool UMovieSceneShotMetaData::GetIsFlaggedByAssetData(const FAssetData& InAssetData, bool& bOutIsFlagged)
{
	return UE::MovieScene::ShotMetaDataDetail::ParseAssetTag(InAssetData, AssetRegistryTag_bIsFlagged, bOutIsFlagged);
}

bool UMovieSceneShotMetaData::GetFavoriteRatingByAssetData(const FAssetData& InAssetData, int32& OutFavoriteRating)
{
	return UE::MovieScene::ShotMetaDataDetail::ParseAssetTag(InAssetData, AssetRegistryTag_FavoriteRating, OutFavoriteRating);
}

void UMovieSceneShotMetaData::ExtendAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Context.AddTag(FAssetRegistryTag(
		AssetRegistryTag_bIsNoGood, bIsNoGood.IsSet() ? FString::FromInt(*bIsNoGood) : TEXT("Unset"),
		FAssetRegistryTag::ETagType::TT_Numerical, FAssetRegistryTag::TD_None
	));
	Context.AddTag(FAssetRegistryTag(
		AssetRegistryTag_bIsFlagged, bIsFlagged.IsSet() ? FString::FromInt(*bIsFlagged) : TEXT("Unset"),
		FAssetRegistryTag::ETagType::TT_Numerical, FAssetRegistryTag::TD_None
	));
	Context.AddTag(FAssetRegistryTag(
		AssetRegistryTag_FavoriteRating, FavoriteRating.IsSet() ? FString::FromInt(*FavoriteRating) : TEXT("Unset"),
		FAssetRegistryTag::ETagType::TT_Alphabetical, FAssetRegistryTag::TD_None
	));
}

#if WITH_EDITOR
void UMovieSceneShotMetaData::ExtendAssetRegistryTagMetaData(TMap<FName, UObject::FAssetRegistryTagMetadata>& OutMetadata) const
{
	OutMetadata.Add(AssetRegistryTag_bIsNoGood, FAssetRegistryTagMetadata()
		.SetDisplayName(LOCTEXT("IsNoGood.Label", "Is No Good"))
		.SetTooltip(LOCTEXT("IsNoGood.Description", "Whether this shot does not fulfill your requirements."))
	);
	OutMetadata.Add(AssetRegistryTag_bIsFlagged, FAssetRegistryTagMetadata()
		.SetDisplayName(LOCTEXT("IsFlagged.Label", "Is Flagged"))
		.SetTooltip(LOCTEXT("IsFlagged.Description", "Whether this shot was highlighted"))
	);
	OutMetadata.Add(AssetRegistryTag_FavoriteRating, FAssetRegistryTagMetadata()
		.SetDisplayName(LOCTEXT("FavoriteRating.Label", "Rating"))
		.SetTooltip(LOCTEXT("FavoriteRating.Description", "A star rating, usually ranging 1-3 and 0 meaning no rating, yet."))
	);
}
#endif

#undef LOCTEXT_NAMESPACE