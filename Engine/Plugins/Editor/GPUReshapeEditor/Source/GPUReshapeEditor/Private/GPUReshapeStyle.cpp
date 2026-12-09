// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "GPUReshapeStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateStyleMacros.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "GPUReshapeEditorModule.h"

static TSharedPtr<FSlateStyleSet> GPUReshapeStyleSet;

/** Base path for all resources */
static FString GetAssetResourcePath()
{
	TSharedPtr<IPlugin> ThisPlugin = IPluginManager::Get().FindPlugin(TEXT("GPUReshape"));
	if (!ThisPlugin)
	{
		UE_LOGF(LogGPUReshape, Error, "Failed to find plugin");
		return "";
	}
	
	return ThisPlugin->GetBaseDir() / TEXT("Resources");
}

static FString GetAssetPath(const FString& RelativePath, const TCHAR* Extension)
{
	return GetAssetResourcePath() / RelativePath + Extension;
}

#define RootToPluginContentDir GetAssetPath

void FGPUReshapeStyle::Initialize()
{
	// Allow lazy init
	if (GPUReshapeStyleSet.IsValid())
	{
		return;
	}

	GPUReshapeStyleSet = MakeShareable(new FSlateStyleSet("GPUReshapeStyle"));

	// Always lives in the engine
	FString EngineResourceDir = FPaths::EnginePluginsDir() / TEXT("GPUReshape") / TEXT("Resources");
	GPUReshapeStyleSet->SetContentRoot(EngineResourceDir);
	GPUReshapeStyleSet->SetCoreContentRoot(EngineResourceDir);

	// Load resources
	GPUReshapeStyleSet->Set("GPUReshape.Icon", new IMAGE_PLUGIN_BRUSH("IconNoFrame", FVector2f(40.0f, 40.0f)));
	GPUReshapeStyleSet->Set("GPUReshape.OpenApp", new IMAGE_PLUGIN_BRUSH("IconNoFrame16", FVector2f(16.0f, 16.0f)));

	// Register
	FSlateStyleRegistry::RegisterSlateStyle(*GPUReshapeStyleSet.Get());
};

void FGPUReshapeStyle::Shutdown()
{
	if (GPUReshapeStyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*GPUReshapeStyleSet.Get());
		GPUReshapeStyleSet.Reset();
	}
}

TSharedPtr<ISlateStyle> FGPUReshapeStyle::Get()
{
	return GPUReshapeStyleSet;
}

#undef RootToPluginContentDir

#endif // WITH_EDITOR
