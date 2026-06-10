// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseDigest.h"

#include "UObject/AssetRegistryTagsContext.h"
#include "VerseVM/VVMVerse.h"

void UVerseDigest::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
	Context.AddTag(FAssetRegistryTag(Verse::InternalCodegenAssetRegistryTagName, TEXT("True"), FAssetRegistryTag::TT_Hidden));
#endif
}
