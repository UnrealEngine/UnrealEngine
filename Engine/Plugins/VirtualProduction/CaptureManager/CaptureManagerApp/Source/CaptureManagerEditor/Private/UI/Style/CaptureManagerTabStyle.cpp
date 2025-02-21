// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerTabStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/SlateGameResources.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyleMacros.h"

FName FCaptureManagerTabStyle::StyleName = TEXT("CaptureManagerTabStyle");

FCaptureManagerTabStyle::FCaptureManagerTabStyle()
	: FSlateStyleSet(FCaptureManagerTabStyle::StyleName)
{
	const FVector2D Icon16x16(16.0f, 16.0f);

	SetContentRoot(IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME)->GetContentDir());

	Set("CaptureManager.Tabs.CaptureManager", new IMAGE_BRUSH_SVG("Icons/CaptureManager_16", Icon16x16));
}

const FName& FCaptureManagerTabStyle::GetStyleSetName() const
{
	return StyleName;
}

const FCaptureManagerTabStyle& FCaptureManagerTabStyle::Get()
{
	static FCaptureManagerTabStyle StyleInstance;

	return StyleInstance;
}

void FCaptureManagerTabStyle::ReloadTextures()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
	}
}
