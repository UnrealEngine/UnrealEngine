// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/SlateFontInfo.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Styling/SlateColor.h"
#include "Utils/AudioToolkitValueMapper.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

class SBorder;
class SEditableText;
class STextBlock;

namespace UE::Audio::WidgetToolkit
{
	DECLARE_DELEGATE_OneParam(FOnAudioToolkitValueTextCommitted, float);

	// The typed text of an edited commit, unparsed.
	DECLARE_DELEGATE_OneParam(FOnAudioToolkitValueTextRawCommitted, const FText& /*InText*/);

	/**
	 * Editable numeric readout with a read-only units suffix (hidden while the units text is empty).
	 * Precision: on a discrete step grid (SetStepSize > 0) the decimals follow the grid's own precision
	 * (step and anchor, e.g. 0.5 -> 1, 0.01 -> 2, 1 -> 0, capped at 3); otherwise AudioWidgets-style fixed
	 * precision by magnitude (3 zero-padded decimals below 10, 2 below 100, 1 below 1000, 0 above).
	 */
	class SAudioToolkitValueTextWidget : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitValueTextWidget)
			: _ValueTextReadOnly(false)
		{}
			SLATE_ATTRIBUTE(FText, UnitsText) // Units shown after the value ("dB", "Hz", ...). Hidden when empty.
			SLATE_ARGUMENT(bool, ValueTextReadOnly)
			SLATE_EVENT(FOnAudioToolkitValueTextCommitted, OnValueCommitted)

			// Owner-supplied text shown instead of the formatted value; when set, the units are hidden and the width is not
			// sized to the range. The owner's text can show a value the control cannot reach (e.g. "off" past a range end).
			SLATE_ATTRIBUTE(FText, ValueText)

			// When bound, an edited commit forwards the typed text here instead of parsing it, and OnValueCommitted does not fire.
			SLATE_EVENT(FOnAudioToolkitValueTextRawCommitted, OnValueTextCommitted)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

		// Displays the value using the current formatting. Does not fire OnValueCommitted.
		UE_API void SetValue(float InValue);

		UE_API void SetUnitsText(const TAttribute<FText>& InUnitsText);
		UE_API void SetValueTextReadOnly(bool bInReadOnly);
		UE_API void SetBackgroundColor(const FLinearColor& InColor);
		UE_API void SetPadding(const FMargin& InPadding);

		// Color of the value and units text; unset restores the style's color.
		UE_API void SetTextColor(const TAttribute<FSlateColor>& InColor);

		// Font of the value and units text, also used by UpdateWidthForRange.
		UE_API void SetTextFont(const FSlateFontInfo& InFont);

		// Slider step grid driving the readout precision: reachable values are InGridAnchor + N * InStepSize,
		// so decimals cover both. A step of 0 (continuous) falls back to the magnitude ladder.
		UE_API void SetStepSize(float InStepSize, float InGridAnchor);

		// Sizes the value text to fit the widest formatted extreme of the range, so layout does not jitter while dragging.
		UE_API void UpdateWidthForRange(const FAudioToolkitValueRange& InRange);

	private:
		FText FormatValue(float InValue) const;
		void HandleTextCommitted(const FText& InText, ETextCommit::Type InCommitType);

		// Writes the formatted value into the text field and remembers it as DisplayedText. With an owner's text, binds
		// that instead: an editable text re-reads its binding only when the bound text changes, so a commit that wrote
		// nothing would otherwise leave the typed text showing.
		void ShowValue(float InValue);

		TSharedPtr<SBorder> Border;
		TSharedPtr<SEditableText> ValueText;
		TSharedPtr<STextBlock> UnitsTextBlock;

		// White rounded box tinted by the border's background color.
		FSlateRoundedBoxBrush BackgroundBrush{ FLinearColor::White, 4.0f };

		FOnAudioToolkitValueTextCommitted OnValueCommitted;
		FOnAudioToolkitValueTextRawCommitted OnValueTextCommitted;

		// The owner's text shown in place of the formatted value; unset means the readout formats CurrentValue itself.
		TAttribute<FText> ValueTextOverride;

		// The font the value text renders with; starts as the style's font.
		FSlateFontInfo TextFont;

		float CurrentValue = 0.0f;

		// Text last written into the field. A commit whose text still matches it was not edited by the user, even
		// when CurrentValue moved on while the field had focus.
		FText DisplayedText;

		// Set while on a discrete step grid; unset means the magnitude ladder decides.
		TOptional<int32> FixedDecimals;
	};
}

#undef UE_API
