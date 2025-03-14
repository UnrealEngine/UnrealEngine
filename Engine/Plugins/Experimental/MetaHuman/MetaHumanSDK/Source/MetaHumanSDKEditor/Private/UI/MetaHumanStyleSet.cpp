// Copyright Epic Games, Inc. All Rights Reserved.
#include "UI/MetaHumanStyleSet.h"

#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyleMacros.h"

namespace UE::MetaHuman
{
const FName FMetaHumanStyleSet::MenuItemName = TEXT("MenuIcon");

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
	SetContentRoot(IPluginManager::Get().FindPlugin("MetaHumanSDK")->GetContentDir());
	Set(MenuItemName, new IMAGE_BRUSH_SVG(TEXT("MetaHuman"), Icon16x16));
}
} // namespace UE::MetaHuman
