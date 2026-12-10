// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Interfaces/IPluginManager.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

/**
 * Implements the visual style of the Groom asset editor UI.
 */
class FGroomEditorStyle	final : public FSlateStyleSet
{
public:

	/** Default constructor. */
	FGroomEditorStyle()
		: FSlateStyleSet(GetStyleName())
	{
		const FString BaseDir = IPluginManager::Get().FindPlugin(TEXT("HairStrands"))->GetBaseDir();
		SetContentRoot(BaseDir / TEXT("Content/Icons"));

		// Set the icon and thumbnail for this class
		Set("Icon16x16.GroomAsset", new IMAGE_BRUSH("S_Groom_16", CoreStyleConstants::Icon16x16));
		Set("ClassThumbnail.GroomAsset", new IMAGE_BRUSH("S_Groom_64", CoreStyleConstants::Icon40x40));
		// Set("HairToolsManagerCommands.BeginAddPrimitiveTool", new IMAGE_BRUSH("HairSpray128", CoreStyleConstants::Icon40x40));
		Set("GroomEditor.SimulationOptions", new IMAGE_BRUSH("S_SimulationOptions_40x", CoreStyleConstants::Icon40x40));
		Set("GroomEditor.SimulationOptions.Small", new IMAGE_BRUSH("S_SimulationOptions_40x", CoreStyleConstants::Icon20x20));
		Set("GroomEditor.GroomCardGenerator", new IMAGE_BRUSH_SVG("S_GroomCardGenerator", CoreStyleConstants::Icon16x16));
		// Set("GroomEditor.GroomCardGenerator", new IMAGE_BRUSH("S_GroomCardGenerator_128", CoreStyleConstants::Icon16x16));
		if (FSlateStyleRegistry::FindSlateStyle(GetStyleName()) == nullptr)
		{
			FSlateStyleRegistry::RegisterSlateStyle(*this);
		}
	}

	/** Return the name of this style */
	static FName GetStyleName()
	{
		static FName StyleSetName(TEXT("GroomEditorStyle"));
		return StyleSetName;
	}

	/** Destructor. */
	~FGroomEditorStyle()
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*this);
	}
};
