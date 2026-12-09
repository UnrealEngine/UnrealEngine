// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "XcodeGPUDebuggerPluginStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateStyleMacros.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"

FString FXcodeGPUDebuggerPluginStyle::InContent(const FString& RelativePath, const TCHAR* Extension)
{
	auto myself = IPluginManager::Get().FindPlugin(TEXT("XcodeGPUDebuggerPlugin"));
	check(myself.IsValid());
	static FString ContentDir = myself->GetBaseDir() / TEXT("Resources");
	return (ContentDir / RelativePath) + Extension;
}

#define RootToPluginContentDir FXcodeGPUDebuggerPluginStyle::InContent

TSharedPtr<FSlateStyleSet> FXcodeGPUDebuggerPluginStyle::StyleSet = nullptr;
TSharedPtr<class ISlateStyle> FXcodeGPUDebuggerPluginStyle::Get() { return StyleSet; }

void FXcodeGPUDebuggerPluginStyle::Initialize()
{
	// Only register once
	if (StyleSet.IsValid())
	{
		return;
	}

	StyleSet = MakeShareable(new FSlateStyleSet("XcodeGPUDebuggerPluginStyle"));

	FString ProjectResourceDir = FPaths::ProjectPluginsDir() / TEXT("XcodeGPUDebuggerPlugin/Resources");
	FString EngineResourceDir = FPaths::EnginePluginsDir() / TEXT("XcodeGPUDebuggerPlugin/Resources");

	if (IFileManager::Get().DirectoryExists(*ProjectResourceDir)) //Is the plugin in the project? In that case, use those resources
	{
		StyleSet->SetContentRoot(ProjectResourceDir);
		StyleSet->SetCoreContentRoot(ProjectResourceDir);
	}
	else //Otherwise, use the global ones
	{
		StyleSet->SetContentRoot(EngineResourceDir);
		StyleSet->SetCoreContentRoot(EngineResourceDir);
	}

	StyleSet->Set("XcodeGPUDebuggerPlugin.Icon", new IMAGE_PLUGIN_BRUSH("Icon128", FVector2f(128.0f, 128.0f)));
	StyleSet->Set("XcodeGPUDebuggerPlugin.CaptureFrame", new IMAGE_PLUGIN_BRUSH("ViewportIcon16", FVector2f(16.0f, 16.0f)));

	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
};

void FXcodeGPUDebuggerPluginStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
		ensure(StyleSet.IsUnique());
		StyleSet.Reset();
	}
}

#undef RootToPluginContentDir

#endif //WITH_EDITOR
