// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/SlateStyle.h"
#include "Styling/SlateTypes.h"

struct FGeometry;
class UObject;
class FSlateWindowElementList;

namespace UE::UAF::StateTreeUX
{
	/**
	 * Colours and brushes of the uaf-web-ux State Tree design (src/assets/tokens.css).
	 * Fonts and panel chrome stay Unreal's so the tabs sit in the editor; only layout, shapes and hues follow the design.
	 */
	class FStyle final : public FSlateStyleSet
	{
	public:
		static void Register();
		static void Unregister();
		static const FStyle& Get();

		static FLinearColor Color(FName Name);

		/** Font with the design's letter-spacing for uppercase headers (Slate units: 1/1000 em). */
		static FSlateFontInfo Tracked(FSlateFontInfo Font, int32 LetterSpacing);

		/** One of the design's icons (Resources/Icons/<Name>.svg, from uaf-web-ux icons.js), white so it takes a tint. */
		static const FSlateBrush* Icon(FName Name);

		/** Square solid fill, tinted by the widget's background colour. */
		static const FSlateBrush* SolidBrush();

		/**
		 * The icon for an asset's type: the plugin's own art where it has one (Proxy Asset), else the class icon. The
		 * plugin's art is full colour, so draw it untinted; class icons are tinted as before.
		 */
		static const FSlateBrush* AssetIcon(const UObject* Asset, bool bLarge);

		/** True when AssetIcon gives the plugin's own full-colour art for this asset. */
		static bool HasOwnAssetIcon(const UObject* Asset);

		/** Square 1px outline in the given colour, no fill. */
		static const FSlateBrush* OutlineBrush(FName ColorName);

		/** Solid rounded box tinted by the widget's colour. Radius is one of 3, 5, 6 or 9. */
		static const FSlateBrush* RoundedBrush(float Radius);

		/** A 12px ring for the State Graph's priority pips, tinted by the draw colour. */
		static const FSlateBrush* OutlineCircleBrush();

		/** The design's drop ring: an inset 2px outline, tinted cyan where a drop is accepted and red where refused. */
		static const FSlateBrush* DropOutlineBrush();

		/** Rounded at the top corners only, for a band across the top of a rounded card. */
		static const FSlateBrush* RoundedTopBrush();

		/** Top laid over Base at Alpha, in sRGB as CSS blends, returned opaque. */
		static FLinearColor Blend(const FLinearColor& Base, const FLinearColor& Top, float Alpha);

		/** The design's rename field: near-black, a 1px amber edge, square corners, white bold text. */
		static const FEditableTextBoxStyle& RenameTextBoxStyle();
		static const FInlineEditableTextBlockStyle& InlineRenameStyle();

		/** Outliner rows: no stripes or engine highlight; the design's hover and selected fills. */
		static const FTableRowStyle& OutlinerRowStyle();

		/** The State Graph's Filters button: outlined in the select blue, filled when a filter is on. */
		static const FButtonStyle& FilterButtonStyle();

		/** The design's tb-icon: 28x26, no fill until hovered. */
		static const FButtonStyle& BarIconButtonStyle();

		/** The design's btn-primary: #3a3a3a, a 1px #4e4e4e edge, radius 3, #484848 on hover. */
		static const FButtonStyle& PrimaryButtonStyle();

		/** The Outliner toolbar's asset name: flat until focused, then an amber edge. */
		static const FEditableTextBoxStyle& AssetNameTextBoxStyle();

		/** A tree view with no background of its own, so the panel surface shows through. */
		static const FTableViewStyle& OutlinerTreeStyle();

		/** Picker rows: plain white, tinted by the picker (transparent at rest, the design's blue when hovered or highlighted). */
		static const FButtonStyle& PickerRowStyle();

		/** An outline only, in Color; brushes are made on first use and kept, one per colour, radius and width. */
		static const FSlateBrush* RoundedOutlineBrush(float Radius, const FLinearColor& Color, float Width);

		/**
		 * An edge just inside the geometry, painted as four solid boxes. Use this rather than an outline brush in OnPaint
		 * above a widget's children: a rounded-box outline brush washes over everything inside it, whatever its layer.
		 */
		static void PaintInsetFrame(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& AllottedGeometry, float Thickness, const FLinearColor& Color);

	private:
		FStyle();
	};
}
