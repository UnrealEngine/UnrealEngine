// Copyright Epic Games, Inc. All Rights Reserved.
#include "UI/MetaHumanStyleSet.h"

#include "Interfaces/IPluginManager.h"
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
	Set("MetaHumanManager.WindowSize", FVector2D(660, 800));
	Set("MetaHumanManager.WindowMinHeight", 300.f);
	Set("MetaHumanManager.WindowMinWidth", 300.f);
	Set("MetaHumanManager.NavigationWidth", 192.f);
}
} // namespace UE::MetaHuman
