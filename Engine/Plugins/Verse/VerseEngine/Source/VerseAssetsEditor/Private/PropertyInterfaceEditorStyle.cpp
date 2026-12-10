// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceEditorStyle.h"

#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

void FPropertyInterfaceEditorStyle::InitClassIcon()
{
	const FVector2f Icon16x16(16.0f, 16.0f);
	const FVector2f Icon64x64(64.0f, 64.0f);
	Set("ClassThumbnail.PropertyInterfaceBlueprint", new IMAGE_BRUSH_SVG("Icons/AssetIcons/PropertyInterface_64", Icon64x64));
	Set("ClassIcon.PropertyInterface", new IMAGE_BRUSH_SVG("Icons/AssetIcons/PropertyInterface_16", Icon16x16));
	Set("ClassThumbnail.PropertyInterface", new IMAGE_BRUSH_SVG("Icons/AssetIcons/PropertyInterface_64", Icon64x64));
}

FPropertyInterfaceEditorStyle::FPropertyInterfaceEditorStyle() 
	: FSlateStyleSet("PropertyInterfaceEditorStyle")
{
	TSharedPtr<IPlugin> VerseEnginePlugin = IPluginManager::Get().FindPlugin("VerseEngine");
	if (VerseEnginePlugin.IsValid())
	{
		SetContentRoot(VerseEnginePlugin->GetBaseDir() / TEXT("Content"));
	}
	SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));

	InitClassIcon();

	const FVector2f Icon16x16(16.0f, 16.0f);
	Set("BindingMode.OneWay", new IMAGE_BRUSH_SVG("Icons/PropertyInterface/BindingMode_OneWay", Icon16x16));
	Set("BindingMode.TwoWay", new IMAGE_BRUSH_SVG("Icons/PropertyInterface/BindingMode_TwoWay", Icon16x16));

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FPropertyInterfaceEditorStyle::~FPropertyInterfaceEditorStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}