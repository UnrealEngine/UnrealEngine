// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Audio::WidgetToolkit
{
	namespace SAudioToolkitValueTextWidgetPrivate
	{
		// Decimal places needed to render InValue exactly, capped at 3 (the readout's maximum).
		int32 CountDecimals(float InValue)
		{
			int32 Decimals = 0;
			float Scaled = InValue;

			// The relative tolerance absorbs float scaling error (a few 1e-7) but must stay well below 0.5
			// relative, or real fractions at larger magnitudes (e.g. 500.25) read as whole numbers.
			while (Decimals < 3 && !FMath::IsNearlyEqual(Scaled, FMath::RoundToFloat(Scaled), FMath::Abs(Scaled) * 1.0e-6f))
			{
				Scaled *= 10.0f;
				++Decimals;
			}

			return Decimals;
		}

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
		OnValueCommitted = InArgs._OnValueCommitted;

		ChildSlot
		[
			// Rounded background behind the value/units pair
			SAssignNew(Border, SBorder)
			.BorderImage(&BackgroundBrush)
			.BorderBackgroundColor(FSlateColor(ValueControlSettingsDefaults::LabelBackgroundColor))
			.Padding(FMargin(4.0f, 2.0f))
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
					.Visibility_Lambda([this]() { return UnitsTextBlock.IsValid() && UnitsTextBlock->GetText().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				]
			]
		];

		ShowValue(CurrentValue);
	}

	void SAudioToolkitValueTextWidget::SetValue(float InValue)
	{
		CurrentValue = InValue;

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

	void SAudioToolkitValueTextWidget::SetStepSize(float InStepSize, float InGridAnchor)
	{
		using namespace SAudioToolkitValueTextWidgetPrivate;

		TOptional<int32> NewFixedDecimals;

		if (InStepSize > 0.0f)
		{
			// Every reachable grid value is InGridAnchor + N * InStepSize, so the finer of the two
			// precisions is exactly the precision worth showing. Capped at 3, the readout's usual maximum.
			NewFixedDecimals = FMath::Max(CountDecimals(InStepSize), CountDecimals(InGridAnchor));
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
		if (!ValueText.IsValid() || !FSlateApplication::IsInitialized())
		{
			return;
		}

		// Measure with the default SEditableText style's font, the one the readout renders with.
		const FSlateFontInfo& Font = FCoreStyle::Get().GetWidgetStyle<FEditableTextStyle>("NormalEditableText").Font;
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

		// One extra '-' glyph of slack, so a sign or rounding flip never clips.
		const float StartWidth = FontMeasure->Measure(FormatValue(InRange.Start), Font).X;
		const float EndWidth   = FontMeasure->Measure(FormatValue(InRange.End), Font).X;
		const float SlackWidth = FontMeasure->Measure(TEXT("-"), Font).X;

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
		const bool bTextEdited = !InText.ToString().Equals(DisplayedText.ToString());
		const bool bCommitRequested = InCommitType == ETextCommit::OnEnter || InCommitType == ETextCommit::OnUserMovedFocus;

		if (bCommitRequested && bTextEdited)
		{
			float ParsedValue = 0.0f;

			if (ParseValueText(InText.ToString(), ParsedValue))
			{
				OnValueCommitted.ExecuteIfBound(ParsedValue);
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
		DisplayedText = FormatValue(InValue);

		ValueText->SetText(DisplayedText);
	}
}
