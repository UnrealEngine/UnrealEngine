// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/EntitySkeletalAnimationTedsFactory.h"

#include "Assets/AssetTypes.h"
#include "EntitySkeletalAnimation.h"
#include "TedsVerseTypeAssetRelations.h"
#include "Templates/Casts.h"
#include "UObject/SoftObjectPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntitySkeletalAnimationTedsFactory)

void UEntitySkeletalAnimationTedsFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	UE::Editor::AssetData::RegisterVerseTypeAssetRelationProvider(UEntitySkeletalAnimationBase::StaticClass(),
		[](const UClass& TypeClass) -> FSoftObjectPath
		{
			const verse::skeletal_animation* SkeletalAnimation = Cast<verse::skeletal_animation>(TypeClass.GetDefaultObject(/*bCreateIfNeeded*/ false));
			if (!SkeletalAnimation)
			{
				return FSoftObjectPath();
			}

			if (verse::asset* Asset = SkeletalAnimation->GetAsset().Get())
			{
				return Asset->GetSoftObjectPtr().ToSoftObjectPath();
			}

			return FSoftObjectPath();
		});
}

void UEntitySkeletalAnimationTedsFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	UE::Editor::AssetData::UnregisterVerseTypeAssetRelationProvider(UEntitySkeletalAnimationBase::StaticClass());
}
