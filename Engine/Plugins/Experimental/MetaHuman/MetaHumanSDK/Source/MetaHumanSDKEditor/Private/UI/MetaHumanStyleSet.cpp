// Copyright Epic Games, Inc. All Rights Reserved.
#include "UI/MetaHumanStyleSet.h"

#include "Interfaces/IPluginManager.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"

namespace UE::MetaHuman
{
FMetaHumanStyleSet& FMetaHumanStyleSet::Get()
{
	static FMetaHumanStyleSet TheInstance;
	return TheInstance;
}

FMetaHumanStyleSet::FMetaHumanStyleSet()
	: FSlateStyleSet(TEXT("FMetaHumanStyleSet"))
{
	// Useful Constants
	const FVector2D Icon16x16(16.0f, 16.0f);

	// Set up the style
	FSlateStyleSet::SetContentRoot(IPluginManager::Get().FindPlugin("MetaHumanSDK")->GetContentDir());
	Set("MetaHuman.MenuIcon", new IMAGE_BRUSH_SVG(TEXT("MetaHuman"), Icon16x16));

	// Layout variables
	Set("MetaHumanManager.WindowSize", FVector2D(670, 770));
	Set("MetaHumanManager.WindowMinHeight", 300.f);
	Set("MetaHumanManager.WindowMinWidth", 300.f);
	Set("MetaHumanManager.NavigationWidth", 192.f);

	// Item Navigation styling
	Set("MetaHumanManager.Navigation.BorderPadding", 1.f);
	Set("MetaHumanManager.Navigation.HeaderPadding", 8.f);
	Set("MetaHumanManager.Navigation.HeaderFont", FCoreStyle::GetDefaultFontStyle("Bold", 10));
	Set("MetaHumanManager.Navigation.ListItemFont", FCoreStyle::GetDefaultFontStyle("Normal", 10));
	Set("MetaHumanManager.Navigation.ListItemMargin", FMargin{28.f, 2.f, 2.f, 2.f});

	// Item Viewport Styling
	Set("MetaHumanManager.ItemDetails.Margin", FMargin{2.f, 0.f, 0.f, 0.f});
	Set("MetaHumanManager.ItemDetails.Padding", FMargin{12.f, 12.f, 12.f, 0.f});
	Set("MetaHumanManager.ItemDetails.ThumbnailMaximize", new IMAGE_BRUSH_SVG(TEXT("ThumbnailMaximize"), Icon16x16));
	Set("MetaHumanManager.ItemDetails.ThumbnailMinimize", new IMAGE_BRUSH_SVG(TEXT("ThumbnailMinimize"), Icon16x16));
	Set("MetaHumanManager.ItemDetails.Character", new IMAGE_BRUSH_SVG(TEXT("Character"), Icon16x16));
	Set("MetaHumanManager.ItemDetails.Clothing", new IMAGE_BRUSH_SVG(TEXT("Clothing"), Icon16x16));
	Set("MetaHumanManager.ItemDetails.Groom", new IMAGE_BRUSH_SVG(TEXT("Groom"), Icon16x16));
	Set("MetaHumanManager.ItemDetails.ResizeButtonMargin", 6.f);
	Set("MetaHumanManager.ItemDetails.ResizeButtonPadding", 2.f);
	Set("MetaHumanManager.ItemDetails.SmallThumbnailSize", 200.f);
	Set("MetaHumanManager.ItemDetails.LargeThumbnailSize", 450.f);
	Set("MetaHumanManager.ItemDetails.DetailsSectionMargin", FMargin{0.f, 0.f, 0.f, 12.f});
	Set("MetaHumanManager.ItemDetails.TitleTextMargin", FMargin{0.f, 2.f});
	Set("MetaHumanManager.ItemDetails.TitleIconMargin", FMargin{0.f, 0.f, 6.f, 0.f});
	Set("MetaHumanManager.ItemDetails.PackageButtonPadding", FMargin{0.f, 6.f, 4.f, 6.f});
	Set("MetaHumanManager.ItemDetails.VerifyButtonPadding", FMargin{4.f, 6.f, 0.f, 6.f});
	Set("MetaHumanManager.ItemDetails.DetailRowPadding", 6.f);
	Set("MetaHumanManager.ItemDetails.DetailsTextMargin", FMargin{0.f, 0.f, 0.f, 6.f});
	Set("MetaHumanManager.ItemDetails.DetailFileIcon", new IMAGE_BRUSH_SVG(TEXT("File"), Icon16x16));
	Set("MetaHumanManager.ItemDetails.DetailIconMargin", FMargin{0.f, 0.f, 4.f, 0.f});
	Set("MetaHumanManager.ItemDetails.DetailColumnMargin", FMargin{8.f, 0.f, 8.f, 0.f});
	Set("MetaHumanManager.ItemDetails.NormalTextSize", 10.f);
	Set("MetaHumanManager.ItemDetails.LargeTextSize", 12.f);
}
} // namespace UE::MetaHuman
