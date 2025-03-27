// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssembly.h"
#include "UObject/AssetRegistryTagsContext.h"

void UCineAssembly::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	for (const TPair<FName, FString>& Pair : CustomMetadata)
	{
		if (!Pair.Key.IsNone() && !Pair.Value.IsEmpty())
		{
			Context.AddTag(FAssetRegistryTag(Pair.Key, Pair.Value, FAssetRegistryTag::ETagType::TT_Alphabetical, FAssetRegistryTag::TD_None));
		}
	}
}
