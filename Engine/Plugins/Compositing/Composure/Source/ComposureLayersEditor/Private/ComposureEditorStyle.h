// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Brushes/SlateColorBrush.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/SlateStyleRegistry.h"
#include "Brushes/SlateNoResource.h"
#include "Styling/SlateTypes.h"
#include "Misc/Paths.h"

class FComposureEditorStyle final
	: public FSlateStyleSet
{
public:
	FComposureEditorStyle()
		: FSlateStyleSet("ComposureEditorStyle")
	{
		SetContentRoot(FPaths::EnginePluginsDir() / TEXT("Compositing/Composure/Content"));

		const FSlateColor DefaultForeground(FLinearColor(0.72f, 0.72f, 0.72f, 1.f)); 

		// Class Icons
		{
			Set("ClassIcon.CompositingElement", new IMAGE_BRUSH("Editor/Slate/Icons/icon_CompShot_16px", CoreStyleConstants::Icon16x16));
			Set("ClassIcon.BP_CgCaptureCompElement_C", new IMAGE_BRUSH("Editor/Slate/Icons/icon_CompElement_16x", CoreStyleConstants::Icon16x16));
			Set("ClassIcon.BP_MediaPlateCompElement_C", new IMAGE_BRUSH("Editor/Slate/Icons/icon_MediaPlate_16x", CoreStyleConstants::Icon16x16));
			Set("ClassIcon.BP_CgMatteCompElement_C", new IMAGE_BRUSH("Editor/Slate/Icons/icon_MaskLayer_16x", CoreStyleConstants::Icon16x16));
			Set("ClassIcon.BP_CgCaptureCompElement_C", new IMAGE_BRUSH("Editor/Slate/Icons/icon_CgCaptureLayer_16x", CoreStyleConstants::Icon16x16));
		}

		// Button Icons
		{
			Set("ComposureProperties.Button_ChromaPicker", new IMAGE_BRUSH("Editor/Slate/Icons/icon_ChromaPicker_12x", CoreStyleConstants::Icon12x12));

			Set("ComposureTree.FrameFrozenIcon16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_FrameFrozen_16px", CoreStyleConstants::Icon16x16));

			Set("ComposureTree.FrameFrozenHighlightIcon16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_FrameFrozen_hi_16px", CoreStyleConstants::Icon16x16));
			Set("ComposureTree.NoFreezeFrameIcon16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_FrameNotFreezed_16px", CoreStyleConstants::Icon16x16));
			Set("ComposureTree.NoFreezeFrameHighlightIcon16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_FrameNotFreezed_hi_16px", CoreStyleConstants::Icon16x16));

			Set("ComposureTree.MediaCaptureOn16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_MediaCapture_Active_16x", CoreStyleConstants::Icon16x16));
			Set("ComposureTree.MediaCaptureOff16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_MediaCapture_Inactive_16x", CoreStyleConstants::Icon16x16));
			Set("ComposureTree.NoMediaCapture16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_EmptyCheckbox_16x", CoreStyleConstants::Icon16x16));

			Set("CompPreviewPane.MaximizeWindow16x", new IMAGE_BRUSH("Editor/Slate/Icons/icon_MaximizeWindow_16px", CoreStyleConstants::Icon16x16));
		}

		// Button Styles
		{
			FButtonStyle ColorPickerPreviewButton = FButtonStyle()
				.SetNormal(FSlateNoResource())
				.SetHovered(FSlateNoResource())
				.SetPressed(FSlateNoResource())
				.SetNormalPadding(FMargin(0, 0, 0, 0))
				.SetPressedPadding(FMargin(0, 0, 0, 0));
			Set("ColorPickerPreviewButton", ColorPickerPreviewButton);
		}

		{
			Set("ComposureTree.AlphaHandle", new IMAGE_BRUSH("Editor/Slate/Images/AlphaHandle", FVector2f(11.f, 18.f)));
			const FSlateBrush* SliderHandle = GetBrush("ComposureTree.AlphaHandle");

			Set("ComposureTree.AlphaScrubber", FSliderStyle()
				.SetNormalBarImage(FSlateColorBrush(FColor::White))
				.SetHoveredBarImage(FSlateColorBrush(FColor::White))
				.SetDisabledBarImage(FSlateColorBrush(FLinearColor::Gray))
				.SetNormalThumbImage(*SliderHandle)
				.SetHoveredThumbImage(*SliderHandle)
				.SetDisabledThumbImage(*SliderHandle)
				.SetBarThickness(2.0f)
			);
		}

		FSlateStyleRegistry::RegisterSlateStyle(*this);
	}

	static FComposureEditorStyle& Get()
	{
		static FComposureEditorStyle Inst;
		return Inst;
	}
	
	~FComposureEditorStyle()
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*this);
	}
};
