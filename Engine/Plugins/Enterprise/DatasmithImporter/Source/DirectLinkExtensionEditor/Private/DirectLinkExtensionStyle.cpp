// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DirectLinkExtensionStyle.h"

#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Interfaces/IPluginManager.h"

#define RootToPluginContentDir FDirectLinkExtensionStyle::InContent

namespace UE::DatasmithImporter
{
	TUniquePtr<FSlateStyleSet> FDirectLinkExtensionStyle::StyleSet;

	FString FDirectLinkExtensionStyle::InContent(const FString& RelativePath, const TCHAR* Extension)
	{
		static FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("DatasmithImporter"))->GetContentDir();
		return (ContentDir / RelativePath) + Extension;
	}

	FName FDirectLinkExtensionStyle::GetStyleSetName()
	{
		return FName(TEXT("DirectLinkExtensionStyle"));
	}

	void FDirectLinkExtensionStyle::Initialize()
	{
		// Only register once
		if (StyleSet.IsValid())
		{
			return;
		}

		StyleSet = MakeUnique<FSlateStyleSet>(GetStyleSetName());
		StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
		StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

		// 16x16
		StyleSet->Set("DirectLinkExtension.NotAvailable", new IMAGE_PLUGIN_BRUSH_SVG(TEXT("Icons/DirectLinkBadgeNotAvailable"), CoreStyleConstants::Icon16x16));
		StyleSet->Set("DirectLinkExtension.OutOfSync", new IMAGE_PLUGIN_BRUSH_SVG(TEXT("Icons/DirectLinkBadgeOutOfSync"), CoreStyleConstants::Icon16x16));
		StyleSet->Set("DirectLinkExtension.UpToDate", new IMAGE_PLUGIN_BRUSH_SVG(TEXT("Icons/DirectLinkBadgeUpToDate"), CoreStyleConstants::Icon16x16));
		StyleSet->Set("DirectLinkExtension.AutoReimport", new IMAGE_PLUGIN_BRUSH_SVG(TEXT("Icons/DirectLinkBadgeAutoReimport"), CoreStyleConstants::Icon16x16));
		StyleSet->Set("DirectLinkExtension.AutoReimportGrayscale", new IMAGE_PLUGIN_BRUSH_SVG(TEXT("Icons/DirectLinkAutoReimport_16"), CoreStyleConstants::Icon16x16));

		FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
	};

	void FDirectLinkExtensionStyle::Shutdown()
	{
		if (StyleSet.IsValid())
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
			StyleSet.Reset();
		}
	}

	const ISlateStyle& FDirectLinkExtensionStyle::Get()
	{
		return *StyleSet.Get();
	}
}

#undef RootToPluginContentDir
