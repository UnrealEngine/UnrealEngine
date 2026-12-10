// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SAudioMeterWidget.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SAudioMeterWidget"

namespace SAudioMeterWidgetPrivate
{
	// Domain shared by the context menu entries and the SetDisplayOptions clamps
	constexpr int32 MinDisplayValueDb  = -160;
	constexpr int32 MaxDisplayValueDb  = 10;
	constexpr int32 MinDecibelsPerHash = 3;
	constexpr int32 MaxDecibelsPerHash = 10;

	TSharedRef<SWidget> MakeDisplayOptionValueEntry(
		const int32 InMinValue,
		const int32 InMaxValue,
		const TAttribute<FAudioMeterDisplayOptions>& InDisplayOptions,
		const SAudioMeterWidget::FOnDisplayOptionsChanged& InOnDisplayOptionsPreviewed,
		const SAudioMeterWidget::FOnDisplayOptionsChanged& InOnDisplayOptionsCommitted,
		const TFunction<int32(const FAudioMeterDisplayOptions&)>& InGetValue,
		const TFunction<void(FAudioMeterDisplayOptions&, int32)>& InSetValue)
	{
		const auto ApplyValue = [InDisplayOptions, InSetValue](const int32 InValue, const SAudioMeterWidget::FOnDisplayOptionsChanged& InOnApplyDisplayOptions)
		{
			FAudioMeterDisplayOptions DisplayOptions = InDisplayOptions.Get();
			InSetValue(DisplayOptions, InValue);

			InOnApplyDisplayOptions.ExecuteIfBound(DisplayOptions);
		};

		return SNew(SNumericEntryBox<int32>)
			.MinDesiredValueWidth(100.0f)
			.MinValue(InMinValue)
			.MaxValue(InMaxValue)
			.MinSliderValue(InMinValue)
			.MaxSliderValue(InMaxValue)
			.AllowSpin(true)
			.Value_Lambda([InDisplayOptions, InGetValue]() { return InGetValue(InDisplayOptions.Get()); })
			.OnValueChanged_Lambda([ApplyValue, InOnDisplayOptionsPreviewed](const int32 InNewValue) { ApplyValue(InNewValue, InOnDisplayOptionsPreviewed); })
			.OnValueCommitted_Lambda([ApplyValue, InOnDisplayOptionsCommitted](const int32 InNewValue, ETextCommit::Type) { ApplyValue(InNewValue, InOnDisplayOptionsCommitted); });
	}
}

void SAudioMeterWidget::Construct(const SAudioMeterWidget::FArguments& InArgs)
{
	check(InArgs._Style);

	Orientation = InArgs._Orientation;

	BackgroundColor = InArgs._BackgroundColor;
	MeterBackgroundColor = InArgs._MeterBackgroundColor;
	MeterValueColor = InArgs._MeterValueColor;
	MeterPeakColor = InArgs._MeterPeakColor;
	MeterScaleColor = InArgs._MeterScaleColor;
	MeterScaleLabelColor = InArgs._MeterScaleLabelColor;
	MeterClippingColor = InArgs._MeterClippingColor;

	Style = InArgs._Style;

	MeterChannelInfoAttribute = InArgs._MeterChannelInfo;

	bEnableContextMenu = InArgs._bEnableContextMenu;
	OnDisplayOptionsChanged = InArgs._OnDisplayOptionsChanged;
}

int32 SAudioMeterWidget::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	// we draw the meter like a horizontal meter regardless of the orientation, and apply a render transform to make it display correctly.
	// However, the AllottedGeometry is computed as it will be rendered, so we have to use the "horizontal orientation" when doing drawing computations.
	const float AllottedWidth  = Orientation == Orient_Horizontal ? AllottedGeometry.GetLocalSize().X : AllottedGeometry.GetLocalSize().Y;
	const float AllottedHeight = Orientation == Orient_Horizontal ? AllottedGeometry.GetLocalSize().Y : AllottedGeometry.GetLocalSize().X;

	FGeometry MeterGeometry = AllottedGeometry;

	// rotate the meter 90deg if it's vertical. The 0 side goes on the bottom, the 1 side on the top.
	if (Orientation == Orient_Vertical)
	{
		// Do this by translating along -X by the width of the geometry, then rotating 90 degrees CCW (left-hand coords)
		const FSlateRenderTransform SlateRenderTransform = TransformCast<FSlateRenderTransform>(Concatenate(Inverse(FVector2D(AllottedWidth, 0)), FQuat2D(FMath::DegreesToRadians(-90.0f))));

		// create a child geometry matching this one, but with the render transform.
		MeterGeometry = AllottedGeometry.MakeChild(FVector2f(AllottedWidth, AllottedHeight), FSlateLayoutTransform(), SlateRenderTransform, FVector2f::ZeroVector);
	}
 
 	// We clamp to make sure that the meter cannot go out of the meter Length.
 	const FAudioMeterDisplayOptions DisplayOptions = GetDisplayOptions();
 	const int32 DecibelsPerHash = DisplayOptions.DecibelsPerHash;

 	const int32 MinValueDb = DisplayOptions.MinValueDb;
 	const int32 MaxValueDb = DisplayOptions.MaxValueDb;
 
 	const float ValueDeltaDb = MaxValueDb - MinValueDb;

	// Draw the background image
	{
		const FVector2f BackgroundImageTopLeft(0.0f, 0.0f);
		const FVector2f BackgroundImageSize(AllottedWidth, AllottedHeight);

		// Draw background image
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId,
			MeterGeometry.ToPaintGeometry(BackgroundImageSize, FSlateLayoutTransform(BackgroundImageTopLeft)),
			&Style->MeterBackgroundImage,
			ESlateDrawEffect::None,
			Style->BackgroundImage.GetTint(InWidgetStyle) * BackgroundColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint()
		);
	}
 	++LayerId;

	float ScaleOffset = 0.0f;
	if (DisplayOptions.bShowScale && DisplayOptions.bScaleSide)
	{
		 ScaleOffset = GetScaleHeight();
	}

	const TArray<FAudioMeterChannelInfo> ChannelInfos = MeterChannelInfoAttribute.Get();
	const int32 NumChannels = ChannelInfos.Num();

	// Draw the meter backgrounds
	for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
	{		
		const FVector2D MeterBackgroundTopLeft(Style->MeterPadding.X, Style->MeterPadding.Y + ScaleOffset + ChannelIndex * (Style->MeterSize.Y + Style->MeterPadding.Y));
		const FVector2D MeterBackgroundSize(AllottedWidth - 2.0f * Style->MeterPadding.X, Style->MeterSize.Y);

 		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId,
			MeterGeometry.ToPaintGeometry(FVector2f(MeterBackgroundSize), FSlateLayoutTransform(FVector2f(MeterBackgroundTopLeft))),
			&Style->MeterBackgroundImage,
			ESlateDrawEffect::None,
			Style->MeterBackgroundImage.GetTint(InWidgetStyle) * MeterBackgroundColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint()
		);
	}
	++LayerId;

	if (ValueDeltaDb == 0.0f)
	{
		// ValueRangeDb is zero, don't draw any values.
		return LayerId;
	}

	// Draw the meter value
	for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
	{
		const float ChannelMeterValueDb = ChannelInfos[ChannelIndex].MeterValue;
		const float ChannelMeterValue = FMath::Clamp((ChannelMeterValueDb - MinValueDb) / ValueDeltaDb, 0.0f, 1.0f);

		const float ChannelMeterValueBarStartDb = ChannelInfos[ChannelIndex].MeterValueBarStart.Get(MinValueDb);
		const float ChannelMeterValueBarStart = FMath::Clamp((ChannelMeterValueBarStartDb - MinValueDb) / ValueDeltaDb, 0.0f, 1.0f);

		const FFloatInterval MeterValueBarInterval(
			FMath::Min(ChannelMeterValueBarStart, ChannelMeterValue),
			FMath::Max(ChannelMeterValueBarStart, ChannelMeterValue));

		const float AllottedWidthMinusPadding = AllottedWidth - 2.0f * Style->MeterPadding.X;

		const FVector2D MeterValueTopLeft(Style->MeterPadding.X + MeterValueBarInterval.Min * AllottedWidthMinusPadding,
									Style->MeterPadding.Y + ScaleOffset + Style->MeterValuePadding + ChannelIndex * (Style->MeterSize.Y + Style->MeterPadding.Y));
		
		const FVector2D MeterValueSize(MeterValueBarInterval.Size() * AllottedWidthMinusPadding,
								 Style->MeterSize.Y - 2.0f * Style->MeterValuePadding);
 
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId,
			MeterGeometry.ToPaintGeometry(FVector2f(MeterValueSize), FSlateLayoutTransform(FVector2f(MeterValueTopLeft))),
			&Style->MeterValueImage,
			ESlateDrawEffect::None,
			Style->MeterValueImage.GetTint(InWidgetStyle) * MeterValueColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint()
		);
	}
	++LayerId;

	// Draw the meter peak value
	for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
	{	
		const float ChannelPeakValueDb = ChannelInfos[ChannelIndex].PeakValue;
		const float ChannelPeakValue = FMath::Clamp((ChannelPeakValueDb - MinValueDb) / ValueDeltaDb, 0.0f, 1.0f);

		const float PeakPixel = ChannelPeakValue * (AllottedWidth - 2.0f * Style->MeterPadding.X);

		FVector2D MeterPeakValueTopLeft(Style->MeterPadding.X + PeakPixel - 0.5f * Style->PeakValueWidth, 
										Style->MeterPadding.Y + ScaleOffset + Style->MeterValuePadding + ChannelIndex * (Style->MeterSize.Y + Style->MeterPadding.Y));
		
		FVector2D MeterPeakValueSize(Style->PeakValueWidth, 
									 Style->MeterSize.Y - 2.0f * Style->MeterValuePadding);

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId,
			MeterGeometry.ToPaintGeometry(FVector2f(MeterPeakValueSize), FSlateLayoutTransform(FVector2f(MeterPeakValueTopLeft))),
			&Style->MeterPeakImage,
			ESlateDrawEffect::None,
			Style->MeterPeakImage.GetTint(InWidgetStyle) * MeterPeakColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint()
		);
	}
	++LayerId;

	// Draw the meter clipping value
	const FLinearColor ClippingColor = MeterClippingColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint();
	if (ClippingColor.A > 0.0f)
	{
		for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
		{
			const float ChannelClippingValueDb = ChannelInfos[ChannelIndex].ClippingValue;
			const float ChannelClippingValue   = FMath::Clamp((ChannelClippingValueDb - MinValueDb) / ValueDeltaDb, 0.0f, 1.0f);

			const float ClippingPixel = ChannelClippingValue * (AllottedWidth - 2.0f * Style->MeterPadding.X);

			const FVector2D ClippingValueTopLeft(Style->MeterPadding.X + ClippingPixel - 0.5f * Style->ClippingValueWidth,
												 Style->MeterPadding.Y + ScaleOffset + Style->MeterValuePadding + ChannelIndex * (Style->MeterSize.Y + Style->MeterPadding.Y));

			const FVector2D ClippingValueSize(Style->ClippingValueWidth,
											  Style->MeterSize.Y - 2.0f * Style->MeterValuePadding);

			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				MeterGeometry.ToPaintGeometry(FVector2f(ClippingValueSize), FSlateLayoutTransform(FVector2f(ClippingValueTopLeft))),
				&Style->MeterClippingImage,
				ESlateDrawEffect::None,
				Style->MeterClippingImage.GetTint(InWidgetStyle) * ClippingColor
			);
		}
	}
	++LayerId;

	// Draw the scale hash
	if (DisplayOptions.bShowScale)
	{
		const float ScaleHashHalfWidth = 0.5f * Style->ScaleHashWidth;
		const FVector2f HashSize(Style->ScaleHashWidth, Style->ScaleHashHeight);

		const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

		// Measure the widest extreme value label size so we can right-justify if needed; either extreme can be the widest (e.g. "10" vs "0")
		const FVector2f MinValueLabelSize = FontMeasureService->Measure(FString::FromInt(MinValueDb), Style->Font);
		const FVector2f MaxValueLabelSize = FontMeasureService->Measure(FString::FromInt(MaxValueDb), Style->Font);
		const FVector2f WidestValueLabelSize = FVector2f::Max(MinValueLabelSize, MaxValueLabelSize);

		// Get the size of the negative sign to use to offset the label text in horizontal mode
		FVector2f NegativeSignSize = FVector2f::ZeroVector;
		if (Orientation == Orient_Horizontal)
		{
			NegativeSignSize = FontMeasureService->Measure(TEXT("-"), Style->Font);
		}

		const int32 ValueDelta = MaxValueDb - MinValueDb;

		// Round down MaxValueDb to find the first hash mark to draw:
		int32 CurrentHashValue = DecibelsPerHash * FMath::FloorToInt32(float(MaxValueDb) / float(DecibelsPerHash));
		while (CurrentHashValue >= MinValueDb)
		{
			// Get the fractional value for hash mark
			const float CurrentHashMeterValuePercent = FMath::Clamp((static_cast<float>(CurrentHashValue) - static_cast<float>(MinValueDb)) / ValueDelta, 0.0f, 1.0f);

			// Draw hash
			const float HashPixelCenter = CurrentHashMeterValuePercent * (AllottedWidth - 2.0f * Style->MeterPadding.X);

			FVector2D HashTopLeft;
			HashTopLeft.X = Style->MeterPadding.X + HashPixelCenter - ScaleHashHalfWidth;
			HashTopLeft.Y = DisplayOptions.bScaleSide
							? Style->MeterPadding.Y + ScaleOffset - Style->ScaleHashOffset - Style->ScaleHashHeight
							: (Style->MeterSize.Y + Style->MeterPadding.Y) * NumChannels + Style->ScaleHashOffset;


			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				MeterGeometry.ToPaintGeometry(HashSize, FSlateLayoutTransform(FVector2f(HashTopLeft))),
				&Style->MeterPeakImage,
				ESlateDrawEffect::None,
				MeterScaleColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint()
			);
		
			const FString LabelString = FString::FromInt(CurrentHashValue);
			bool bIsNegative = (CurrentHashValue < 0);

			FVector2f LabelSize;
			if (Orientation == Orient_Horizontal && bIsNegative)
			{
				// We want to center the text on just the positive portion of the number
				FString LabelStringPositive = FString::FromInt(FMath::Abs(CurrentHashValue));
				LabelSize = FontMeasureService->Measure(LabelStringPositive, Style->Font);
			}
			else
			{
				LabelSize = FontMeasureService->Measure(LabelString, Style->Font);
			}
			
			const FText LabelText = FText::FromString(LabelString);

			if (Orientation == Orient_Vertical)
			{
				FVector2D LabelTopLeft;
				
				LabelTopLeft.X = Style->MeterPadding.X + HashPixelCenter + 0.5f * LabelSize.Y;
				LabelTopLeft.Y = DisplayOptions.bScaleSide
								 ? Style->MeterPadding.Y - 2.0f + (WidestValueLabelSize.X - LabelSize.X)
								 : (Style->MeterSize.Y + Style->MeterPadding.Y) * NumChannels + Style->ScaleHashOffset + Style->ScaleHashHeight + 2.0f;
				
				// Undo the rotation for vertical right before we do the rendering of the scale value 
				const FSlateRenderTransform RotationTransform = FSlateRenderTransform(FQuat2D(FMath::DegreesToRadians(90.0f)));

				const FSlateLayoutTransform ChildLayoutTransform(1.0f, TransformPoint(1.0f, FVector2f(LabelTopLeft)));

				const FGeometry TextGeometry = MeterGeometry.MakeChild(
					LabelSize,
					ChildLayoutTransform,
					RotationTransform,
					FVector2f(0.0f, 0.0f)
				);

				FSlateDrawElement::MakeText(
					OutDrawElements,
					LayerId,
					TextGeometry.ToOffsetPaintGeometry(FVector2f(0.0f, 0.0f)),
					LabelText,
					Style->Font,
					ESlateDrawEffect::None,
					MeterScaleLabelColor.Get().GetColor(InWidgetStyle)* InWidgetStyle.GetColorAndOpacityTint()
				);
			}
			else
			{
				FVector2D LabelTopLeft;

				// Center it based off the positive value width, then subtract from there the size of the negative sign
				LabelTopLeft.X = Style->MeterPadding.X + HashPixelCenter - 0.5f * LabelSize.X;
				if (bIsNegative)
				{
					LabelTopLeft.X -= NegativeSignSize.X;
				}

				LabelTopLeft.Y = DisplayOptions.bScaleSide
								 ? Style->MeterPadding.Y + ScaleOffset - LabelSize.Y - Style->ScaleHashOffset - Style->ScaleHashHeight
								 : (Style->MeterSize.Y + Style->MeterPadding.Y) * NumChannels + Style->ScaleHashOffset + Style->ScaleHashHeight + 2.0f;

				// Draw text label
				FSlateDrawElement::MakeText(
					OutDrawElements,
					LayerId,
					MeterGeometry.ToOffsetPaintGeometry(FVector2f(LabelTopLeft)),
					LabelText,
					Style->Font,
					ESlateDrawEffect::None,
					MeterScaleLabelColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint()
				);

			}

			CurrentHashValue -= DecibelsPerHash;
		}
	}

	return LayerId;
}

float SAudioMeterWidget::GetScaleHeight() const
{
	const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

	// Either extreme can be the widest rendered hash label (e.g. "10" vs "0"), so measure both
	const FAudioMeterDisplayOptions DisplayOptions = GetDisplayOptions();

	const FVector2f MinValueLabelSize = FontMeasureService->Measure(FString::FromInt(DisplayOptions.MinValueDb), Style->Font);
	const FVector2f MaxValueLabelSize = FontMeasureService->Measure(FString::FromInt(DisplayOptions.MaxValueDb), Style->Font);
	const FVector2f LabelSize = FVector2f::Max(MinValueLabelSize, MaxValueLabelSize);

	float ScaleHeight = Style->ScaleHashHeight + Style->ScaleHashOffset;

	if (Orientation == Orient_Vertical)
	{
		return ScaleHeight + LabelSize.X;
	}
	return ScaleHeight + LabelSize.Y;
}

FVector2D SAudioMeterWidget::ComputeDesiredSize(float) const
{
	static const FVector2D SAudioMeterDesiredSize(50.0f, 50.0f);

	if (Style == nullptr)
	{
		return SAudioMeterDesiredSize;
	}

	TArray<FAudioMeterChannelInfo> ChannelInfo = MeterChannelInfoAttribute.Get();
	const int32 NumChannels = FMath::Max(ChannelInfo.Num(), 1);

	FVector2D Size = FVector2D(Style->MeterSize.X, (Style->MeterSize.Y + Style->MeterPadding.Y) * NumChannels);

	// Add the end padding
	Size.X += Style->MeterPadding.X;
	Size.Y += Style->MeterPadding.Y;

	// Add the width for the scale if it's been set to show
	if (GetDisplayOptions().bShowScale)
	{
		Size.Y += GetScaleHeight();
	}

	// The thickness is going to be the thickness plus the scale image width
	if (Orientation == Orient_Vertical)
	{
		return FVector2D(Size.Y, Size.X);
	}

	return Size; 
}

bool SAudioMeterWidget::ComputeVolatility() const
{
	return true; 
}

void SAudioMeterWidget::SetMeterChannelInfo(const TAttribute<TArray<FAudioMeterChannelInfo>>& InMeterChannelInfo)
{
	SetAttribute(MeterChannelInfoAttribute, InMeterChannelInfo, EInvalidateWidgetReason::Paint);
}

TArray<FAudioMeterChannelInfo> SAudioMeterWidget::GetMeterChannelInfo() const
{
	return MeterChannelInfoAttribute.Get();
}

void SAudioMeterWidget::SetOrientation(EOrientation InOrientation)
{
	if (Orientation != InOrientation)
	{
		Orientation = InOrientation;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SAudioMeterWidget::SetBackgroundColor(FSlateColor InBackgroundColor)
{
	SetAttribute(BackgroundColor, TAttribute<FSlateColor>(InBackgroundColor), EInvalidateWidgetReason::Paint);
}

void SAudioMeterWidget::SetMeterBackgroundColor(FSlateColor InMeterBackgroundColor)
{
	SetAttribute(MeterBackgroundColor, TAttribute<FSlateColor>(InMeterBackgroundColor), EInvalidateWidgetReason::Paint);
}

void SAudioMeterWidget::SetMeterValueColor(FSlateColor InMeterValueColor)
{
	SetAttribute(MeterValueColor, TAttribute<FSlateColor>(InMeterValueColor), EInvalidateWidgetReason::Paint);
}

void SAudioMeterWidget::SetMeterPeakColor(FSlateColor InMeterPeakColor)
{
	SetAttribute(MeterPeakColor, TAttribute<FSlateColor>(InMeterPeakColor), EInvalidateWidgetReason::Paint);
}

void SAudioMeterWidget::SetMeterClippingColor(FSlateColor InMeterClippingColor)
{
	SetAttribute(MeterClippingColor, TAttribute<FSlateColor>(InMeterClippingColor), EInvalidateWidgetReason::Paint);
}

void SAudioMeterWidget::SetMeterScaleColor(FSlateColor InMeterScaleColor)
{
	SetAttribute(MeterScaleColor, TAttribute<FSlateColor>(InMeterScaleColor), EInvalidateWidgetReason::Paint);
}

void SAudioMeterWidget::SetMeterScaleLabelColor(FSlateColor InMeterScaleLabelColor)
{
	SetAttribute(MeterScaleLabelColor, TAttribute<FSlateColor>(InMeterScaleLabelColor), EInvalidateWidgetReason::Paint);
}

FAudioMeterDisplayOptions SAudioMeterWidget::GetDisplayOptions() const
{
	if (DisplayOptionsOverride.IsSet())
	{
		return DisplayOptionsOverride.GetValue();
	}

	return FAudioMeterDisplayOptions
	{
		.MinValueDb      = FMath::Min(static_cast<int32>(Style->ValueRangeDb.X), static_cast<int32>(Style->ValueRangeDb.Y)),
		.MaxValueDb      = FMath::Max(static_cast<int32>(Style->ValueRangeDb.X), static_cast<int32>(Style->ValueRangeDb.Y)),
		.DecibelsPerHash = Style->DecibelsPerHash,
		.bShowScale      = Style->bShowScale,
		.bScaleSide      = Style->bScaleSide
	};
}

void SAudioMeterWidget::SetDisplayOptions(const FAudioMeterDisplayOptions& InDisplayOptions)
{
	using namespace SAudioMeterWidgetPrivate;

	// Clamp to the context menu's domain: unclamped values (e.g. from an ini-edited config) could hang the OnPaint hash loop or blank the meter
	FAudioMeterDisplayOptions DisplayOptions = InDisplayOptions;
	DisplayOptions.MinValueDb = FMath::Clamp(DisplayOptions.MinValueDb, MinDisplayValueDb, MaxDisplayValueDb - 1);
	DisplayOptions.MaxValueDb = FMath::Clamp(DisplayOptions.MaxValueDb, DisplayOptions.MinValueDb + 1, MaxDisplayValueDb);
	DisplayOptions.DecibelsPerHash = FMath::Clamp(DisplayOptions.DecibelsPerHash, MinDecibelsPerHash, MaxDecibelsPerHash);

	DisplayOptionsOverride = DisplayOptions;

	// Layout invalidation because scale visibility changes the desired size
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SAudioMeterWidget::SetEnableContextMenu(const bool bInEnableContextMenu)
{
	bEnableContextMenu = bInEnableContextMenu;
}

void SAudioMeterWidget::SetOnDisplayOptionsChanged(const FOnDisplayOptionsChanged& InOnDisplayOptionsChanged)
{
	OnDisplayOptionsChanged = InOnDisplayOptionsChanged;
}

FReply SAudioMeterWidget::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bEnableContextMenu && MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		const FWidgetPath WidgetPath = MouseEvent.GetEventPath() ? *MouseEvent.GetEventPath() : FWidgetPath();
		const TSharedPtr<IMenu> Menu = FSlateApplication::Get().PushMenu(AsShared(), WidgetPath, MakeContextMenuWidget(), MouseEvent.GetScreenSpacePosition(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));

		if (Menu.IsValid())
		{
			// Snapshot for revert on dismiss: value spins (e.g. mouse wheel) preview options without ever committing them
			MenuCommittedDisplayOptions = GetDisplayOptions();
			Menu->GetOnMenuDismissed().AddSP(this, &SAudioMeterWidget::HandleOnContextMenuDismissed);
		}

		return FReply::Handled();
	}

	return SAudioMeterWidgetBase::OnMouseButtonUp(MyGeometry, MouseEvent);
}

void SAudioMeterWidget::HandleOnContextMenuDismissed(TSharedRef<IMenu> InMenu)
{
	// Re-apply the last committed options so previewed-but-uncommitted values cannot leak into a later commit
	if (MenuCommittedDisplayOptions.IsSet())
	{
		SetDisplayOptions(MenuCommittedDisplayOptions.GetValue());
		MenuCommittedDisplayOptions.Reset();
	}
}

void SAudioMeterWidget::AddValueRangeDbMenuEntries(FMenuBuilder& InMenuBuilder, const TAttribute<FAudioMeterDisplayOptions>& InDisplayOptions, const FOnDisplayOptionsChanged& InOnDisplayOptionsPreviewed, const FOnDisplayOptionsChanged& InOnDisplayOptionsCommitted)
{
	using namespace SAudioMeterWidgetPrivate;

	// Min dB (kept below Max dB by the setter clamp)
	InMenuBuilder.AddWidget(
		MakeDisplayOptionValueEntry(MinDisplayValueDb, MaxDisplayValueDb, InDisplayOptions, InOnDisplayOptionsPreviewed, InOnDisplayOptionsCommitted,
			[](const FAudioMeterDisplayOptions& InOptions) { return InOptions.MinValueDb; },
			[](FAudioMeterDisplayOptions& OutOptions, const int32 InMinValueDb) { OutOptions.MinValueDb = FMath::Min(InMinValueDb, OutOptions.MaxValueDb - 1); }),
		LOCTEXT("AudioMeter_MinValueDb", "Min dB"), 
		false /*bInNoIndent*/, 
		true, /*bInSearchable*/
		LOCTEXT("AudioMeter_MinValueDb_ToolTip", "Minimum displayed value of the meter scale in dB"));

	// Max dB (kept above Min dB by the setter clamp)
	InMenuBuilder.AddWidget(
		MakeDisplayOptionValueEntry(MinDisplayValueDb, MaxDisplayValueDb, InDisplayOptions, InOnDisplayOptionsPreviewed, InOnDisplayOptionsCommitted,
			[](const FAudioMeterDisplayOptions& InOptions) { return InOptions.MaxValueDb; },
			[](FAudioMeterDisplayOptions& OutOptions, const int32 InMaxValueDb) { OutOptions.MaxValueDb = FMath::Max(InMaxValueDb, OutOptions.MinValueDb + 1); }),
		LOCTEXT("AudioMeter_MaxValueDb", "Max dB"), 
		false /*bInNoIndent*/,
		true, /*bInSearchable*/
		LOCTEXT("AudioMeter_MaxValueDb_ToolTip", "Maximum displayed value of the meter scale in dB"));
}

TSharedRef<SWidget> SAudioMeterWidget::MakeDisplayOptionsMenuWidget(const EOrientation InOrientation, const TAttribute<FAudioMeterDisplayOptions>& InDisplayOptions, const FOnDisplayOptionsChanged& InOnDisplayOptionsPreviewed, const FOnDisplayOptionsChanged& InOnDisplayOptionsCommitted)
{
	using namespace SAudioMeterWidgetPrivate;

	constexpr bool bShouldCloseWindowAfterMenuSelection = false;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);

	MenuBuilder.BeginSection("AudioMeterDisplayOptions", LOCTEXT("AudioMeter_Settings_HeaderText", "Settings"));
	{
		// Min dB / Max dB
		AddValueRangeDbMenuEntries(MenuBuilder, InDisplayOptions, InOnDisplayOptionsPreviewed, InOnDisplayOptionsCommitted);

		// dB Per Hash
		MenuBuilder.AddWidget(
			MakeDisplayOptionValueEntry(MinDecibelsPerHash, MaxDecibelsPerHash, InDisplayOptions, InOnDisplayOptionsPreviewed, InOnDisplayOptionsCommitted,
				[](const FAudioMeterDisplayOptions& InOptions) { return InOptions.DecibelsPerHash; },
				[](FAudioMeterDisplayOptions& OutOptions, const int32 InDecibelsPerHash) { OutOptions.DecibelsPerHash = InDecibelsPerHash; }),
			LOCTEXT("AudioMeter_DecibelsPerHash", "dB Per Hash"), 
			false /*bInNoIndent*/,
			true, /*bInSearchable*/
			LOCTEXT("AudioMeter_DecibelsPerHash_ToolTip", "Number of decibels between scale hash marks"));

		// Show Scale
		MenuBuilder.AddMenuEntry(
			LOCTEXT("AudioMeter_ShowScale", "Show Scale"),
			LOCTEXT("AudioMeter_ShowScale_ToolTip", "Show the dB scale hash marks and labels"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([InDisplayOptions, InOnDisplayOptionsCommitted]()
				{
					FAudioMeterDisplayOptions DisplayOptions = InDisplayOptions.Get();
					DisplayOptions.bShowScale = !DisplayOptions.bShowScale;

					InOnDisplayOptionsCommitted.ExecuteIfBound(DisplayOptions);
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([InDisplayOptions]() { return InDisplayOptions.Get().bShowScale; })
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);

		// Scale Side
		const bool bIsHorizontalOrientation = (InOrientation == Orient_Horizontal);

		MenuBuilder.AddMenuEntry(
			FUIAction(),
			SNew(SHorizontalBox)
			// Label
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Margin(FMargin(0.0f, 4.0f, 5.0f, 0.0f))
				.Text(LOCTEXT("AudioMeter_ScaleSide", "Scale Side"))
			]
			// Scale side control
			+ SHorizontalBox::Slot()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			.AutoWidth()
			[
				SNew(SSegmentedControl<bool>)
				.OnValueChanged_Lambda([InDisplayOptions, InOnDisplayOptionsCommitted](const bool bInScaleSide)
				{
					FAudioMeterDisplayOptions DisplayOptions = InDisplayOptions.Get();
					DisplayOptions.bScaleSide = bInScaleSide;

					InOnDisplayOptionsCommitted.ExecuteIfBound(DisplayOptions);
				})
				.Value_Lambda([InDisplayOptions]() { return InDisplayOptions.Get().bScaleSide; })
				// Top (horizontal) / Left (vertical)
				+ SSegmentedControl<bool>::Slot(true)
				.Text(bIsHorizontalOrientation ? LOCTEXT("AudioMeter_ScaleSide_Top", "Top") : LOCTEXT("AudioMeter_ScaleSide_Left", "Left"))
				// Bottom (horizontal) / Right (vertical)
				+ SSegmentedControl<bool>::Slot(false)
				.Text(bIsHorizontalOrientation ? LOCTEXT("AudioMeter_ScaleSide_Bottom", "Bottom") : LOCTEXT("AudioMeter_ScaleSide_Right", "Right"))
			],
			NAME_None,
			LOCTEXT("AudioMeter_ScaleSide_ToolTip", "Which side of the meter bars the scale is drawn on"),
			EUserInterfaceActionType::CollapsedButton
		);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SAudioMeterWidget::MakeContextMenuWidget()
{
	const TSharedRef<SAudioMeterWidget> SharedSelf = SharedThis(this);

	return MakeDisplayOptionsMenuWidget(
		Orientation,
		TAttribute<FAudioMeterDisplayOptions>::CreateSP(this, &SAudioMeterWidget::GetDisplayOptions),
		FOnDisplayOptionsChanged::CreateSP(this, &SAudioMeterWidget::SetDisplayOptions),
		FOnDisplayOptionsChanged::CreateLambda([SharedSelf](const FAudioMeterDisplayOptions& InDisplayOptions)
		{
			SharedSelf->SetDisplayOptions(InDisplayOptions);
			SharedSelf->MenuCommittedDisplayOptions = SharedSelf->GetDisplayOptions();
			SharedSelf->OnDisplayOptionsChanged.ExecuteIfBound(SharedSelf->MenuCommittedDisplayOptions.GetValue());
		})
	);
}

#undef LOCTEXT_NAMESPACE
