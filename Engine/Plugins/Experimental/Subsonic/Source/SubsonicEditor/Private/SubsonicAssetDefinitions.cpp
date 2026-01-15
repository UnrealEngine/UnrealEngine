// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAssetDefinitions.h"

#include "Styling/SlateStyleRegistry.h"
#include "SubsonicEventHandler.h"
#include "SubsonicEventHandlerEditor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicAssetDefinitions)

#define LOCTEXT_NAMESPACE "SubsonicEditor"


FLinearColor UAssetDefinition_SubsonicEventHandler::GetAssetColor() const
{
 	if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
 	{
 		return SubsonicStyle->GetColor("SubsonicEventHandler.Color").ToFColorSRGB();
 	}
 
 	return FColor::White;
}

TSoftClassPtr<UObject> UAssetDefinition_SubsonicEventHandler::GetAssetClass() const
{
	return USubsonicEventHandler::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_SubsonicEventHandler::GetAssetCategories() const
{
	static const TArray<FAssetCategoryPath> Categories = { EAssetCategoryPaths::Audio / LOCTEXT("AssetSoundSubsonicSubMenu", "Subsonic") };
	return Categories;
}

EAssetCommandResult UAssetDefinition_SubsonicEventHandler::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	using namespace UE::Subsonic::Editor;

	for (const FAssetData& AssetData : OpenArgs.Assets)
	{
		TSharedRef<FEventHandlerEditor> NewEditor = MakeShared<FEventHandlerEditor>();
		NewEditor->Init(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, *CastChecked<USubsonicEventHandler>(AssetData.GetAsset()));
	}

	return EAssetCommandResult::Handled;
}

const FSlateBrush* UAssetDefinition_SubsonicEventHandler::GetThumbnailBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	return Super::GetThumbnailBrush(InAssetData, InClassName);
}

const FSlateBrush* UAssetDefinition_SubsonicEventHandler::GetIconBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	return Super::GetIconBrush(InAssetData, InClassName);
}

bool UAssetDefinition_SubsonicEventHandler::GetThumbnailActionOverlay(const FAssetData& InAssetData, FAssetActionThumbnailOverlayInfo& OutActionOverlayInfo) const
{
	return Super::GetThumbnailActionOverlay(InAssetData, OutActionOverlayInfo);
}

EAssetCommandResult UAssetDefinition_SubsonicEventHandler::ActivateAssets(const FAssetActivateArgs& ActivateArgs) const
{
	return Super::ActivateAssets(ActivateArgs);
}

void UAssetDefinition_SubsonicEventHandler::GetAssetActionButtonExtensions(const FAssetData& InAssetData, TArray<FAssetButtonActionExtension>& OutExtensions) const
{
	Super::GetAssetActionButtonExtensions(InAssetData, OutExtensions);
}

#undef LOCTEXT_NAMESPACE // SubsonicEditor
