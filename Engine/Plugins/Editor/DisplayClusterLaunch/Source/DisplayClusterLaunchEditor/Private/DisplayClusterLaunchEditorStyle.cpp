// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DisplayClusterLaunchEditorStyle.h"

#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"

TSharedPtr<FSlateStyleSet> FDisplayClusterLaunchEditorStyle::StyleInstance = nullptr;

void FDisplayClusterLaunchEditorStyle::Initialize()
{
	if (!StyleInstance.IsValid())
	{
		StyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	}
}

void FDisplayClusterLaunchEditorStyle::Shutdown()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
	ensure(StyleInstance.IsUnique());
	StyleInstance.Reset();
}

void FDisplayClusterLaunchEditorStyle::ReloadTextures()
{
	FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
}

const ISlateStyle& FDisplayClusterLaunchEditorStyle::Get()
{
	return *StyleInstance;
}

const FName& FDisplayClusterLaunchEditorStyle::GetStyleSetName() const
{
	static FName DisplayClusterLaunchStyleSetName(TEXT("DisplayClusterLaunchEditor"));
	return DisplayClusterLaunchStyleSetName;
}

const FSlateBrush* FDisplayClusterLaunchEditorStyle::GetBrush(const FName PropertyName, const ANSICHAR* Specifier, const ISlateStyle* RequestingStyle) const
{
	return StyleInstance->GetBrush(PropertyName, Specifier);
}

#define RootToContentDir Style->RootToContentDir

FString FDisplayClusterLaunchEditorStyle::GetExternalPluginContent(const FString& PluginName, const FString& RelativePath, const TCHAR* Extension)
{
	FString ContentDir = IPluginManager::Get().FindPlugin(PluginName)->GetBaseDir() / RelativePath + Extension;
	return ContentDir;
}

TSharedRef< FSlateStyleSet > FDisplayClusterLaunchEditorStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShared<FSlateStyleSet>("DisplayClusterLaunchEditor");
	
	if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DisplayClusterLaunch")))
	{
		Style->SetContentRoot(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources")));
	}

	Style->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	// Icons
	Style->Set("Icons.DisplayClusterLaunchPlay", new IMAGE_BRUSH_SVG("Icons/nDisplayQuickLaunchPlay_20", CoreStyleConstants::Icon16x16));
	Style->Set("Icons.DisplayClusterLaunchStop", new IMAGE_BRUSH_SVG("Icons/nDisplayQuickLaunchX_20", CoreStyleConstants::Icon16x16));

	// External plugin icons
	Style->Set("Icons.MultiUser", new FSlateVectorImageBrush(GetExternalPluginContent(TEXT("ConcertSharedSlate"), TEXT("Content/Icons/icon_MultiUser"), TEXT(".svg")), CoreStyleConstants::Icon16x16));
	Style->Set("Icons.DisplayCluster", new FSlateVectorImageBrush(GetExternalPluginContent(TEXT("nDisplay"), TEXT("Content/Icons/RootActor/nDisplay"), TEXT(".svg")), CoreStyleConstants::Icon16x16));
	Style->Set("Icons.DisplayClusterNode", new FSlateVectorImageBrush(GetExternalPluginContent(TEXT("nDisplay"), TEXT("Content/Icons/Cluster/ClusterNode"), TEXT(".svg")), CoreStyleConstants::Icon16x16));
	
	return Style;
}

#undef RootToContentDir
