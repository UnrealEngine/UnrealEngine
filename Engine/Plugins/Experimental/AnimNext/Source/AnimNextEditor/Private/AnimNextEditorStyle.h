// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Interfaces/IPluginManager.h"

#define IMAGE_PLUGIN_BRUSH_SVG( RelativePath, ... ) FSlateVectorImageBrush( FAnimNextEditorStyle::InContent(RelativePath, ".svg"), __VA_ARGS__)
#define PLUGIN_BOX_BRUSH_BRUSH( RelativePath, ... ) FSlateBoxBrush( FAnimNextEditorStyle::InContent(RelativePath, ".png"), __VA_ARGS__)

class FAnimNextEditorStyle final : public FSlateStyleSet
{
public:	
	FAnimNextEditorStyle() : FSlateStyleSet("AnimNextEditorStyle")
	{
		const FVector2D Icon16x16(16.0f, 16.0f);
		
		SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
		SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

		// Class Icons
		{
			Set("ClassIcon.AnimNextSharedVariables", new IMAGE_PLUGIN_BRUSH_SVG("Slate/Archive_16", Icon16x16));
			Set("ClassIcon.AnimNextModule", new IMAGE_BRUSH_SVG( "Starship/Common/Modules", Icon16x16 ) );
			Set("ClassIcon.AnimNextAnimationGraph", new IMAGE_BRUSH_SVG("Starship/Blueprints/icon_BlueprintEditor_EventGraph", Icon16x16));
			Set("ClassIcon.AnimNextStateTree", new IMAGE_BRUSH_SVG(TEXT("UMG/TreeView"), Icon16x16));
		}

		Set("VariablesOutliner.SharedVariablesPill.Border", new PLUGIN_BOX_BRUSH_BRUSH("Slate/NamespaceBorder", FMargin(4.0f / 16.0f)));

		const FTextBlockStyle NormalText = FAppStyle::GetWidgetStyle<FTextBlockStyle>("NormalText");
		Set("VariablesOutliner.SharedVariablesPill.Text", FTextBlockStyle(NormalText)
			.SetFont(DEFAULT_FONT("Regular", 8))
			.SetColorAndOpacity(FSlateColor::UseForeground()));

		const FVector2D Icon14x14(14.0f, 14.0f);
		const FButtonStyle CloseButtonStyle = FButtonStyle()
		.SetNormal(CORE_IMAGE_BRUSH_SVG("Starship/Common/close-small", Icon14x14, FStyleColors::Foreground))
		.SetPressed(CORE_IMAGE_BRUSH_SVG("Starship/Common/close-small", Icon14x14, FStyleColors::Foreground))
		.SetHovered(CORE_IMAGE_BRUSH_SVG("Starship/Common/close-small", Icon14x14, FStyleColors::ForegroundHover));
		Set("VariablesOutliner.SharedVariablesPill.CloseButton", CloseButtonStyle);

		FSlateStyleRegistry::RegisterSlateStyle(*this);
	}

	static FAnimNextEditorStyle& Get()
	{ 
		static FAnimNextEditorStyle Instance;
		return Instance;
	}
	
	static FString InContent(const FString& RelativePath, const ANSICHAR* Extension)
	{
		static FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("AnimNext"))->GetContentDir();
		return (ContentDir / RelativePath) + Extension;
	}

	virtual ~FAnimNextEditorStyle() override
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*this);
	}
};