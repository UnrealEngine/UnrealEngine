// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseContentBrowserStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AssertionMacros.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"

TUniquePtr<FVerseContentBrowserStyle> FVerseContentBrowserStyle::Instance;

const FName FVerseContentBrowserStyle::VerseClassThumbnail("VerseContentBrowser.VerseClassThumbnail");
const FName FVerseContentBrowserStyle::VerseIcon("VerseContentBrowser.VerseIcon");

FName FVerseContentBrowserStyle::GetVerseContentBrowserStyleSetName()
{
	static const FName StyleSetName(TEXT("VerseContentBrowserStyle"));
	return StyleSetName;
}

void FVerseContentBrowserStyle::Register()
{
	if (!Instance.IsValid())
	{
		Instance = TUniquePtr<FVerseContentBrowserStyle>(new FVerseContentBrowserStyle());
		FSlateStyleRegistry::RegisterSlateStyle(*Instance);
	}
}

void FVerseContentBrowserStyle::Unregister()
{
	if (Instance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*Instance);
		Instance.Reset();
	}
}

FVerseContentBrowserStyle::FVerseContentBrowserStyle()
	: FSlateStyleSet(GetVerseContentBrowserStyleSetName())
{
	const TSharedPtr<IPlugin> SolarisPlugin = IPluginManager::Get().FindPlugin(TEXT("Solaris"));
	// Solaris is a dependency of this plugin, so FindPlugin always finds it
	check(SolarisPlugin.IsValid());
	SetContentRoot(SolarisPlugin->GetBaseDir() / TEXT("Resources"));

	// Borrows the Verse icon of Solaris. We did not use 'SolarisEditor.VerseIcon' because its size and color are made for a toolbar
	Set(VerseClassThumbnail, new IMAGE_BRUSH_SVG(TEXT("Icons/Icon_Verse"), FVector2f(64.f, 64.f), FStyleColors::AccentGray));
	Set(VerseIcon, new IMAGE_BRUSH_SVG(TEXT("Icons/Icon_Verse"), FVector2f(16.f, 16.f)));
}
