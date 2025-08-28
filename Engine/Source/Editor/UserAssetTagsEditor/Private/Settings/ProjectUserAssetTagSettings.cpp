// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProjectUserAssetTagSettings.h"

TSet<FName> UProjectUserAssetTagSettings::GetProjectUserAssetTagsForClass(const UClass* Class) const
{
	FSoftClassPath ClassPath(Class);
	if(FavoriteUserAssetTagsPerClass.Contains(ClassPath))
	{
		return FavoriteUserAssetTagsPerClass[ClassPath].FavoriteUserAssetTags;
	}

	return {};
}

FName UProjectUserAssetTagSettings::GetCategoryName() const
{
	return NAME_Editor;
}
