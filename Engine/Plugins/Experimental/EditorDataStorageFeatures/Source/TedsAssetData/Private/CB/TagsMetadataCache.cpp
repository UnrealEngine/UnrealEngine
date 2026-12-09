// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CB/TagsMetadataCache.h"

#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/LinkerLoad.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

namespace UE::Editor::AssetData::Private
{

namespace TagsMetadataCache::Private
{
/** The class may have been renamed since the asset registry recorded its path. */
UClass* FindClassFollowingRedirects(FTopLevelAssetPath InClassName)
{
	if (UClass* FoundClass = FindObject<UClass>(InClassName))
	{
		return FoundClass;
	}

	const FString NewPath = FLinkerLoad::FindNewPathNameForClass(InClassName.ToString(), false);
	return NewPath.IsEmpty() ? nullptr : FindObject<UClass>(nullptr, *NewPath);
}
}

const FTagsMetadataCache::FClassPropertiesCache* FTagsMetadataCache::CacheClass(FTopLevelAssetPath InClassName)
{
	const UClass* FoundClass = TagsMetadataCache::Private::FindClassFollowingRedirects(InClassName);
	return FoundClass ? CacheClass(FoundClass) : nullptr;
}

const FTagsMetadataCache::FClassPropertiesCache* FTagsMetadataCache::CacheClass(const UClass* FoundClass)
{
	TSharedRef<FClassPropertiesCache> ClassProperties = MakeShared<FClassPropertiesCache>();

	const UObject* CDO = FoundClass->GetDefaultObject();
	FAssetRegistryTagsContextData TagsContext(CDO, EAssetRegistryTagsCaller::Uncategorized);
	CDO->GetAssetRegistryTags(TagsContext);

	TMap<FName, UObject::FAssetRegistryTagMetadata> TagsMetadata;
	CDO->GetAssetRegistryTagMetadata(TagsMetadata);

	ClassProperties->TagNameToCachedProperty.Reserve(TagsContext.Tags.Num());

	for (const TPair<FName, UObject::FAssetRegistryTag>& TagPair : TagsContext.Tags)
	{
		TSharedPtr< UE::Editor::AssetData::FItemAttributeMetadata> TagCache = MakeShared<UE::Editor::AssetData::FItemAttributeMetadata>();
		ClassProperties->TagNameToCachedProperty.Add(TagPair.Key, TagCache);
		TagCache->TagType = TagPair.Value.Type;
		TagCache->DisplayFlags = TagPair.Value.DisplayFlags;

		if (const UObject::FAssetRegistryTagMetadata* TagMetaData = TagsMetadata.Find(TagPair.Key))
		{
			TagCache->DisplayName = TagMetaData->DisplayName;
			TagCache->TooltipText = TagMetaData->TooltipText;
			TagCache->Suffix = TagMetaData->Suffix;
			TagCache->ImportantValue = TagMetaData->ImportantValue;
		}
		else
		{
			// If the tag name corresponds to a property name, use the property tooltip
			const FProperty* Property = FindFProperty<FProperty>(FoundClass, TagPair.Key);
			TagCache->TooltipText = Property ? Property->GetToolTipText() : FText::FromString(FName::NameToDisplayString(TagPair.Key.ToString(), false));
		}

		// Ensure a display name for this tag
		if (TagCache->DisplayName.IsEmpty())
		{
			if (const FProperty* TagField = FindFProperty<FProperty>(FoundClass, TagPair.Key))
			{
				// Take the display name from the corresponding property if possible
				TagCache->DisplayName = TagField->GetDisplayNameText();
			}
			else
			{
				// We have no type information by this point, so no idea if it's a bool :(
				TagCache->DisplayName = FText::AsCultureInvariant(FName::NameToDisplayString(TagPair.Key.ToString(), /*bIsBool*/false));
			}
		}
	}

	return ClassPathToCachedClass.Add(FTopLevelAssetPath(FoundClass), ClassProperties).Get();
}

const FTagsMetadataCache::FClassPropertiesCache* FTagsMetadataCache::FindCacheForClass(FTopLevelAssetPath InClassName) const
{
	const TSharedPtr<FClassPropertiesCache>* ClassProperties = ClassPathToCachedClass.Find(InClassName);
	return ClassProperties ? ClassProperties->Get() : nullptr;
}

const FTagsMetadataCache::FClassPropertiesCache* FTagsMetadataCache::FindOrCacheClass(FTopLevelAssetPath InClassName)
{
	if (const FClassPropertiesCache* ClassProperties = FindCacheForClass(InClassName))
	{
		return ClassProperties;
	}

	const UClass* FoundClass = TagsMetadataCache::Private::FindClassFollowingRedirects(InClassName);
	if (!FoundClass)
	{
		return nullptr;
	}

	if (const FClassPropertiesCache* ClassProperties = FindCacheForClass(FTopLevelAssetPath(FoundClass)))
	{
		return ClassProperties;
	}
	return CacheClass(FoundClass);
}

TSharedPtr<UE::Editor::AssetData::FItemAttributeMetadata> FTagsMetadataCache::FClassPropertiesCache::GetCacheForTag(const FName InTagName) const
{
	const TSharedPtr<UE::Editor::AssetData::FItemAttributeMetadata>* PropertyCachePtr = TagNameToCachedProperty.Find(InTagName);
	return PropertyCachePtr ? *PropertyCachePtr : TSharedPtr<UE::Editor::AssetData::FItemAttributeMetadata>();
}

}