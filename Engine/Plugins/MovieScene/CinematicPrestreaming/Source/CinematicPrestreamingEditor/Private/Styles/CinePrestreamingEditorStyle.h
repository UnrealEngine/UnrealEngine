// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"

/**
 * Implements the visual style of the cinematic prestreaming sequence editor.
 */
class FCinePrestreamingEditorStyle final : public FSlateStyleSet
{
public:
	
	FCinePrestreamingEditorStyle()
		: FSlateStyleSet("CinePrestreamingEditorStyle")
	{
		SetContentRoot(FPaths::EnginePluginsDir() / TEXT("MovieScene/CinematicPrestreaming/Resources"));

		Set("Sequencer.Tracks.CinePrestreaming_16", new IMAGE_BRUSH_SVG("CinePrestreaming_16", CoreStyleConstants::Icon16x16));
		Set("Sequencer.Tracks.CinePrestreaming_64", new IMAGE_BRUSH_SVG("CinePrestreaming_64", CoreStyleConstants::Icon64x64));

		FSlateStyleRegistry::RegisterSlateStyle(*this);
	}

	virtual ~FCinePrestreamingEditorStyle()
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*this);
	}

	static TSharedRef<FCinePrestreamingEditorStyle> Get()
	{
		if (!Singleton.IsValid())
		{
			Singleton = MakeShareable(new FCinePrestreamingEditorStyle);
		}
		return Singleton.ToSharedRef();
	}

private:

	static TSharedPtr<FCinePrestreamingEditorStyle> Singleton;
};
