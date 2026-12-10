// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Brushes/SlateColorBrush.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Styling/StarshipCoreStyle.h"

class FInterchangeImportDialogStyle final : public FSlateStyleSet
{
public:
	static const ISlateStyle& Get()
	{
		if (!StyleInstance.IsValid())
		{
			StyleInstance = MakeShared<FInterchangeImportDialogStyle>();
			FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
		}

		return *StyleInstance;
	}

	/** Unregisters and releases the style set. Must be called from ShutdownModule*/
	static void Shutdown()
	{
		if (StyleInstance.IsValid())
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
			ensure(StyleInstance.IsUnique());
			StyleInstance.Reset();
		}
	}

	/** Default constructor. */
	FInterchangeImportDialogStyle() : FSlateStyleSet("InterchangeNewDialogStyle")
	{
		{
			FSlateFontInfo FontInfo = FStyleFonts::Get().LargeBold;
			Set("FontStyle.LargeBoldFont", FontInfo);
		}

		{
			FSlateFontInfo FontInfo = FStyleFonts::Get().Large;
			Set("FontStyle.LargeFont", FontInfo);
		}

		{
			FSlateFontInfo FontInfo = FStyleFonts::Get().NormalBold;
			FontInfo.Size = 10.0f;
			Set("FontStyle.NormalBoldFont", FontInfo);
		}

		{
			FSlateFontInfo FontInfo = FStyleFonts::Get().Normal;
			FontInfo.Size = 10.0f;
			Set("FontStyle.NormalFont", FontInfo);
		}

		{
			Set("Splitter.Section", FSplitterStyle()
				.SetHandleNormalBrush(FSlateColorBrush(FLinearColor::Transparent))
				.SetHandleHighlightBrush(FSlateColorBrush(FStyleColors::Secondary)));
		}
	}

private:

	static inline TSharedPtr<FInterchangeImportDialogStyle> StyleInstance;
};
