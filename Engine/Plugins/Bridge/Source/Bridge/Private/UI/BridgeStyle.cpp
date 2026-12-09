// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "UI/BridgeStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/Paths.h"
#include "Styling/SlateStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/SlateStyleRegistry.h"

TUniquePtr<FSlateStyleSet> FBridgeStyle::MSStyleInstance;

void FBridgeStyle::Initialize()
{
	if (!MSStyleInstance.IsValid())
	{
		MSStyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*MSStyleInstance);
	}
}

void FBridgeStyle::Shutdown()
{
	if (MSStyleInstance.IsValid())
	{
		
		FSlateStyleRegistry::UnRegisterSlateStyle(*MSStyleInstance);
		MSStyleInstance.Reset();
	}
}

FName FBridgeStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("BridgeStyle"));
	return StyleSetName;
}

FName FBridgeStyle::GetContextName()
{
	//static FName ContextName(TEXT("Megascans"));
	return FName(TEXT("Bridge"));
}

// SlateStyleMacros.h expects RootToContentDir/RootToCoreContentDir to be reachable unqualified; alias them onto this style set.
#define RootToContentDir Style->RootToContentDir

TUniquePtr< FSlateStyleSet > FBridgeStyle::Create()
{
	TUniquePtr< FSlateStyleSet > Style = MakeUnique<FSlateStyleSet>(GetStyleSetName());
	Style->SetContentRoot(FPaths::EnginePluginsDir() / TEXT("Bridge/Resources"));
	return Style;
}

void FBridgeStyle::SetIcon(const FString& StyleName, const FString& ResourcePath)
{
	FSlateStyleSet* Style = MSStyleInstance.Get();

	FString Name(GetContextName().ToString());
	Name = Name + "." + StyleName;
	Style->Set(*Name, new IMAGE_BRUSH(ResourcePath, CoreStyleConstants::Icon40x40));

	Name += ".Small";
	Style->Set(*Name, new IMAGE_BRUSH(ResourcePath, CoreStyleConstants::Icon20x20));
}

void FBridgeStyle::SetSVGIcon(const FString& StyleName, const FString& ResourcePath)
{
	FSlateStyleSet* Style = MSStyleInstance.Get();

	FString Name(GetContextName().ToString());
	Name = Name + "." + StyleName;
	Style->Set(*Name, new IMAGE_BRUSH_SVG(ResourcePath, CoreStyleConstants::Icon40x40));

	Name += ".Small";
	Style->Set(*Name, new IMAGE_BRUSH_SVG(ResourcePath, CoreStyleConstants::Icon20x20));
}

#undef RootToContentDir

const ISlateStyle& FBridgeStyle::Get()
{
	check(MSStyleInstance);
	return *MSStyleInstance;
}
