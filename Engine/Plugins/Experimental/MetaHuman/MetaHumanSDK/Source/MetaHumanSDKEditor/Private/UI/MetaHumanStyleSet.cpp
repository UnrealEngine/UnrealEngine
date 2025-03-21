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
}
} // namespace UE::MetaHuman
