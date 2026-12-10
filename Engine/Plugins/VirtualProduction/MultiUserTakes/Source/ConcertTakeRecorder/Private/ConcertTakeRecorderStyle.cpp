// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConcertTakeRecorderStyle.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/SlateStyleRegistry.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"

#define RootToPluginContentDir FConcertTakeRecorderStyle::InContent

FString FConcertTakeRecorderStyle::InContent(const FString& RelativePath, const TCHAR* Extension)
{
	static FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("MultiUserTakes"))->GetContentDir();
	return (ContentDir / RelativePath) + Extension;
}

TSharedPtr< class FSlateStyleSet > FConcertTakeRecorderStyle::StyleSet;

FName FConcertTakeRecorderStyle::GetStyleSetName()
{
	return FName(TEXT("ConcertTakeRecorderStyle"));
}

void FConcertTakeRecorderStyle::Initialize()
{
	// Only register once
	if (StyleSet.IsValid())
	{
		return;
	}

	StyleSet = MakeShared<FSlateStyleSet>(GetStyleSetName());
	StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
	StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	// Most icons were designed to be used at 80% opacity.
	constexpr FLinearColor IconColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, 0.8f));

	// 24x24/48x48 -> For take recorder toolbar.
	StyleSet->Set("Concert.TakeRecorder.SyncTakes",       new IMAGE_PLUGIN_BRUSH("icon_TakeRecorderSync_48x", CoreStyleConstants::Icon48x48, IconColorAndOpacity)); // Enable/disable take syncing on a remote client.
	StyleSet->Set("Concert.TakeRecorder.SyncTakes.Small", new IMAGE_PLUGIN_BRUSH("icon_TakeRecorderSync_48x", CoreStyleConstants::Icon24x24, IconColorAndOpacity));
	StyleSet->Set("Concert.TakeRecorder.SyncTakes.Tiny", new IMAGE_PLUGIN_BRUSH("icon_TakeRecorderSync_48x", CoreStyleConstants::Icon16x16, IconColorAndOpacity));
	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
};

void FConcertTakeRecorderStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
		ensure(StyleSet.IsUnique());
		StyleSet.Reset();
	}
}

TSharedPtr<class ISlateStyle> FConcertTakeRecorderStyle::Get()
{
	return StyleSet;
}

#undef RootToPluginContentDir
