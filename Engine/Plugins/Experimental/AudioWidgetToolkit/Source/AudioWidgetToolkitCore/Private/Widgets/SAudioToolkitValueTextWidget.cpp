// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitValueTextWidget.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Math/BasicMathExpressionEvaluator.h"
#include "Math/NumericLimits.h"
#include "Rendering/SlateRenderer.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Utils/AudioToolkitValueFormatUtils.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Audio::WidgetToolkit
{
	namespace SAudioToolkitValueTextWidgetPrivate
	{
		// Parses a numeric string the way engine numeric entry does: current-culture formatting rules
		// first, culture-agnostic as a fallback; the whole string must parse.
		bool ParseValueText(const FString& InText, float& OutValue)
		{
			const FNumberParsingOptions ParsingOptions = FNumberParsingOptions().SetUseGrouping(false).SetUseClamping(true);

			int32 ParsedLen = 0;

			if (FastDecimalFormat::StringToNumber(*InText, InText.Len(), ExpressionParser::GetLocalizedNumberFormattingRules(), ParsingOptions, OutValue, &ParsedLen) && ParsedLen == InText.Len())
			{
				return true;
			}

			return FastDecimalFormat::StringToNumber(*InText, InText.Len(), FastDecimalFormat::GetCultureAgnosticFormattingRules(), ParsingOptions, OutValue, &ParsedLen) && ParsedLen == InText.Len();
		}
	}

	void SAudioToolkitValueTextWidget::Construct(const FArguments& InArgs)
	{
		OnValueCommitted     = InArgs._OnValueCommitted;
		OnValueTextCommitted = InArgs._OnValueTextCommitted;
		ValueTextOverride    = InArgs._ValueText;

		// SEditableText's default style, the one the value text renders with until SetTextFont.
		TextFont = FCoreStyle::Get().GetWidgetStyle<FEditableTextStyle>("NormalEditableText").Font;

		ChildSlot
		[
			// Rounded background behind the value/units pair
			SAssignNew(Border, SBorder)
			.BorderImage(&BackgroundBrush)
			.BorderBackgroundColor(FSlateColor(ValueControlSettingsDefaults::LabelBackgroundColor))
			.Padding(ValueControlSettingsDefaults::LabelPadding)
			[
				// Value + units row
				SNew(SHorizontalBox)
				// Value
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SAssignNew(ValueText, SEditableText)
					.Justification(ETextJustify::Right)
					.IsReadOnly(InArgs._ValueTextReadOnly)
					.SelectAllTextWhenFocused(true)
					.OnTextCommitted(this, &SAudioToolkitValueTextWidget::HandleTextCommitted)
				]
				// Units
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.0f, 0.0f, 0.0f, 0.0f)
				[
					SAssignNew(UnitsTextBlock, STextBlock)
					.Text(InArgs._UnitsText)
					.Visibility_Lambda([this]() { return ValueTextOverride.IsSet() || (UnitsTextBlock.IsValid() && UnitsTextBlock->GetText().IsEmpty()) ? EVisibility::Collapsed : EVisibility::Visible; })
				]
			]
		];

		ShowValue(CurrentValue);
	}

	void SAudioToolkitValueTextWidget::SetValue(float InValue)
	{
		CurrentValue = InValue;

		// An owner's text stays bound to the field, so there is nothing to write.
		if (ValueTextOverride.IsSet())
		{
			return;
		}

		// Never stomp an in-progress edit; the commit handler re-renders from CurrentValue once editing ends.
		// A read-only field can hold focus for selection, but has no edit to protect.
		if (ValueText.IsValid() && (ValueText->IsTextReadOnly() || !ValueText->HasKeyboardFocus()))
		{
			ShowValue(InValue);
		}
	}

	void SAudioToolkitValueTextWidget::SetUnitsText(const TAttribute<FText>& InUnitsText)
	{
		if (UnitsTextBlock.IsValid())
		{
			UnitsTextBlock->SetText(InUnitsText);
		}
	}

	void SAudioToolkitValueTextWidget::SetValueTextReadOnly(bool bInReadOnly)
	{
		if (ValueText.IsValid())
		{
			ValueText->SetIsReadOnly(bInReadOnly);
		}
	}

	void SAudioToolkitValueTextWidget::SetBackgroundColor(const FLinearColor& InColor)
	{
		if (Border.IsValid())
		{
			Border->SetBorderBackgroundColor(FSlateColor(InColor));
		}
	}

	void SAudioToolkitValueTextWidget::SetPadding(const FMargin& InPadding)
	{
		if (Border.IsValid())
		{
			Border->SetPadding(InPadding);
		}
	}

	void SAudioToolkitValueTextWidget::SetTextColor(const TAttribute<FSlateColor>& InColor)
	{
		// SEditableText keeps its last color when handed an unset attribute, so the style's color is restored explicitly;
		// STextBlock falls back to its style on its own.
		if (ValueText.IsValid())
		{
			ValueText->SetColorAndOpacity(InColor.IsSet() ? InColor : TAttribute<FSlateColor>(FCoreStyle::Get().GetWidgetStyle<FEditableTextStyle>("NormalEditableText").ColorAndOpacity));
		}

		if (UnitsTextBlock.IsValid())
		{
			UnitsTextBlock->SetColorAndOpacity(InColor);
		}
	}

	void SAudioToolkitValueTextWidget::SetTextFont(const FSlateFontInfo& InFont)
	{
		TextFont = InFont;

		if (ValueText.IsValid())
		{
			ValueText->SetFont(TextFont);
		}

		if (UnitsTextBlock.IsValid())
		{
			UnitsTextBlock->SetFont(TextFont);
		}
	}

	void SAudioToolkitValueTextWidget::SetStepSize(float InStepSize, float InGridAnchor)
	{
		TOptional<int32> NewFixedDecimals;

		if (InStepSize > 0.0f)
		{
			// Every reachable grid value is InGridAnchor + N * InStepSize, so the finer of the two
			// precisions is exactly the precision worth showing. Capped at 3, the readout's usual maximum.
			NewFixedDecimals = FMath::Max(ValueFormatUtils::CountDecimals(InStepSize), ValueFormatUtils::CountDecimals(InGridAnchor));
		}

		if (NewFixedDecimals != FixedDecimals)
		{
			FixedDecimals = NewFixedDecimals;

			// Re-render the current value under the new precision.
			SetValue(CurrentValue);
		}
	}

	void SAudioToolkitValueTextWidget::UpdateWidthForRange(const FAudioToolkitValueRange& InRange)
	{
		// An owner's text has no range to size against.
		if (!ValueText.IsValid() || ValueTextOverride.IsSet() || !FSlateApplication::IsInitialized())
		{
			return;
		}

		// Measure with the font the readout renders with.
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

		// One extra '-' glyph of slack, so a sign or rounding flip never clips.
		const float StartWidth = FontMeasure->Measure(FormatValue(InRange.Start), TextFont).X;
		const float EndWidth   = FontMeasure->Measure(FormatValue(InRange.End), TextFont).X;
		const float SlackWidth = FontMeasure->Measure(TEXT("-"), TextFont).X;

		ValueText->SetMinDesiredWidth(FMath::Max(StartWidth, EndWidth) + SlackWidth);
	}

	FText SAudioToolkitValueTextWidget::FormatValue(float InValue) const
	{
		int32 FractionalDigits = 3;

		if (FixedDecimals.IsSet())
		{
			// Discrete slider: the step grid's precision.
			FractionalDigits = FixedDecimals.GetValue();
		}
		else
		{
			// Matches AudioWidgets' FVariablePrecisionNumericInterface: fixed (zero-padded) decimals,
			// with more precision as the numbers get closer to zero.
			const float AbsValue = FMath::Abs(InValue);

			// Special case because FastDecimalFormat does not parse decimal points with 0 fractional digits when a value is greater than uint64 max.
			if (AbsValue >= static_cast<float>(TNumericLimits<uint64>::Max()))
			{
				FractionalDigits = 1;
			}
			else if (AbsValue >= 1000.0f)
			{
				FractionalDigits = 0;
			}
			else if (AbsValue >= 100.0f)
			{
				FractionalDigits = 1;
			}
			else if (AbsValue >= 10.0f)
			{
				FractionalDigits = 2;
			}
		}

		FNumberFormattingOptions Options;
		Options.SetUseGrouping(false);
		Options.SetMinimumFractionalDigits(FractionalDigits);
		Options.SetMaximumFractionalDigits(FractionalDigits);

		return FText::AsNumber(InValue, &Options);
	}

	void SAudioToolkitValueTextWidget::HandleTextCommitted(const FText& InText, ETextCommit::Type InCommitType)
	{
		using namespace SAudioToolkitValueTextWidgetPrivate;

		// Untouched text is a rounded (possibly stale) display; committing it would overwrite the value without an edit.
		const FText& ShownText = ValueTextOverride.IsSet() ? ValueTextOverride.Get() : DisplayedText;
		const bool bTextEdited = !InText.ToString().Equals(ShownText.ToString());
		const bool bCommitRequested = InCommitType == ETextCommit::OnEnter || InCommitType == ETextCommit::OnUserMovedFocus;

		if (bCommitRequested && bTextEdited)
		{
			if (OnValueTextCommitted.IsBound())
			{
				OnValueTextCommitted.Execute(InText);
			}
			else
			{
				float ParsedValue = 0.0f;

				if (ParseValueText(InText.ToString(), ParsedValue))
				{
					OnValueCommitted.ExecuteIfBound(ParsedValue);
				}
			}
		}

		// Re-render from the authoritative value: a successful commit already updated CurrentValue through
		// SetValue, so this either confirms it or reverts unparseable/aborted input. Direct, because on the
		// Enter path the commit fires while the text still has focus, which SetValue deliberately skips.
		if (ValueText.IsValid())
		{
			ShowValue(CurrentValue);
		}
	}

	void SAudioToolkitValueTextWidget::ShowValue(float InValue)
	{
		if (ValueTextOverride.IsSet())
		{
			ValueText->SetText(ValueTextOverride);

			return;
		}

		DisplayedText = FormatValue(InValue);

		ValueText->SetText(DisplayedText);
	}
}
