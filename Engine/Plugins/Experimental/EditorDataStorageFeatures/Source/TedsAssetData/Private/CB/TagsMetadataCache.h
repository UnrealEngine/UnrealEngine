// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsAssetDataStructs.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/SharedPointer.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/NameTypes.h"

class UClass;

namespace UE::Editor::AssetData::Private
{
class FTagsMetadataCache
{
public:

	struct FClassPropertiesCache
	{
	public:
		TSharedPtr<UE::Editor::AssetData::FItemAttributeMetadata> GetCacheForTag(const FName InTagName) const;

	private:
		friend class FTagsMetadataCache;

		TMap<FName, TSharedPtr<UE::Editor::AssetData::FItemAttributeMetadata>> TagNameToCachedProperty;
	};


	/** Builds the tag cache for the class. Returns null when the class is not loaded. */
	const FClassPropertiesCache* CacheClass(FTopLevelAssetPath InClassName);

	const FClassPropertiesCache* FindCacheForClass(FTopLevelAssetPath InClassName) const;

	/** Cached tags for the class, built on first request. */
	const FClassPropertiesCache* FindOrCacheClass(FTopLevelAssetPath InClassName);

	template<typename TContainer>
	void BatchCacheClasses(const TContainer& InClasses)
	{
		ClassPathToCachedClass.Reserve(ClassPathToCachedClass.Num() + InClasses.Num());

		for (const FTopLevelAssetPath& ClassPath : InClasses)
		{
			CacheClass(ClassPath);
		}
	}

	private:
		const FClassPropertiesCache* CacheClass(const UClass* InClass);

		TMap<FTopLevelAssetPath, TSharedPtr<FClassPropertiesCache>> ClassPathToCachedClass;
};

}