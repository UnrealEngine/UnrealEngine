// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAssetDefinitions.h"

#include "Styling/SlateStyleRegistry.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicAssetDefinitions)

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic
{
	FLinearColor UAssetDefinition_SubsonicEventCollection::GetAssetColor() const
	{
 		if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
 		{
 			return SubsonicStyle->GetColor("SubsonicEventCollection.Color").ToFColorSRGB();
 		}
 
 		return FColor::White;
	}

	TSoftClassPtr<UObject> UAssetDefinition_SubsonicEventCollection::GetAssetClass() const
	{
		return USubsonicEventCollection::StaticClass();
	}

	TConstArrayView<FAssetCategoryPath> UAssetDefinition_SubsonicEventCollection::GetAssetCategories() const
	{
		static const TArray<FAssetCategoryPath> Categories = { EAssetCategoryPaths::Audio / LOCTEXT("AssetSoundSubsonicSubMenu", "Subsonic") };
		return Categories;
	}

	EAssetCommandResult UAssetDefinition_SubsonicEventCollection::OpenAssets(const FAssetOpenArgs& OpenArgs) const
	{
		using namespace Editor;

		for (const FAssetData& AssetData : OpenArgs.Assets)
		{
			if (USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(AssetData.GetAsset()))
			{
				TSharedRef<FEventCollectionEditor> NewEditor = MakeShared<FEventCollectionEditor>();
				NewEditor->Init(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, *Collection);
			}
		}

		return EAssetCommandResult::Handled;
	}

	const FSlateBrush* UAssetDefinition_SubsonicEventCollection::GetThumbnailBrush(const FAssetData& InAssetData, const FName InClassName) const
	{
		return Super::GetThumbnailBrush(InAssetData, InClassName);
	}

	const FSlateBrush* UAssetDefinition_SubsonicEventCollection::GetIconBrush(const FAssetData& InAssetData, const FName InClassName) const
	{
		return Super::GetIconBrush(InAssetData, InClassName);
	}

	bool UAssetDefinition_SubsonicEventCollection::GetThumbnailActionOverlay(const FAssetData& InAssetData, FAssetActionThumbnailOverlayInfo& OutActionOverlayInfo) const
	{
		return Super::GetThumbnailActionOverlay(InAssetData, OutActionOverlayInfo);
	}

	EAssetCommandResult UAssetDefinition_SubsonicEventCollection::ActivateAssets(const FAssetActivateArgs& ActivateArgs) const
	{
		return Super::ActivateAssets(ActivateArgs);
	}

	void UAssetDefinition_SubsonicEventCollection::GetAssetActionButtonExtensions(const FAssetData& InAssetData, TArray<FAssetButtonActionExtension>& OutExtensions) const
	{
		Super::GetAssetActionButtonExtensions(InAssetData, OutExtensions);
	}
} // namespace UE::Subsonic
#undef LOCTEXT_NAMESPACE // SubsonicEditor
