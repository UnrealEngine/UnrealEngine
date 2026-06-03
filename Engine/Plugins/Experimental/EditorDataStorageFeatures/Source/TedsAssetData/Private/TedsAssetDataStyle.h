// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Layout/Margin.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyle.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::TedsAssetData
{
	/**
	 * Slate stylesheet for TedsAssetData widgets. 
	 * Defines the visual style keys the widgets look up by composing: e.g. "<StyleName>.AssetFont"
	 */
	class FTedsAssetDataStyle final : public FSlateStyleSet
	{
	public:
		/** Name of the registered style set, used with FSlateStyleRegistry::FindSlateStyle. */
		static FName GetTedsAssetDataStyleSetName();

		// Default facet values, registered into the style set and reused as widget fallbacks when a key is absent.
		static const FSlateColor& GetDefaultLabelColor();
		static const FSlateColor& GetDefaultValueColor();
		static const FMargin& GetDefaultLabelPadding();
		static const FMargin& GetDefaultValuePadding();
		static float GetDefaultIconSize();

		/** Creates the style set and registers it with the global Slate style registry. */
		static void Register();

		/** Unregisters and destroys the style set. */
		static void Unregister();

	private:
		FTedsAssetDataStyle();

		static TSharedPtr<FTedsAssetDataStyle> Instance;
	};
}
