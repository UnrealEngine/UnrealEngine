// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Widgets/SCharacterUVColorPicker.h"

#include "CharacterEditToolsLog.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ImageUtils.h"
#include "MaterialEdit/Widgets/UVColorSliceValueTypeInterface.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SUVColorPicker"

namespace
{
	/**
	 * Normalizes an accumulated local swatch position into a [0,1] UV, guarding against a zero-sized geometry
	 * (a bare division would otherwise yield a NaN/Inf UV). A zero extent maps that axis to 0.
	 */
	FVector2f SwatchPositionToUV(const FVector2f& InLocalPosition, const FVector2f& InLocalSize)
	{
		return FVector2f(
			InLocalSize.X > 0.0f ? InLocalPosition.X / InLocalSize.X : 0.0f,
			InLocalSize.Y > 0.0f ? InLocalPosition.Y / InLocalSize.Y : 0.0f);
	}

	/** The digits the axis sliders show. */
	constexpr int32 AxisFractionalDigits = 2;

	/** Whether an axis slider showing InValue shows InNewValue too, so that InNewValue is no edit of it. */
	bool IsShownAxisValue(float InNewValue, float InValue)
	{
		const float Scale = FMath::Pow(10.0f, static_cast<float>(AxisFractionalDigits));
		return FMath::RoundToFloat(InNewValue * Scale) == FMath::RoundToFloat(InValue * Scale);
	}

	/** Builds one [0,1] axis spin slider for the picker. The label is laid out separately so the axes can align. */
	TSharedRef<SWidget> MakeAxisSlider(const TAttribute<EVisibility>& InVisibility, TFunction<float()> InGetValue,
		TFunction<void(float /*InNewValue*/, bool /*bInIsInteractive*/)> InSetValue)
	{
		return SNew(SNumericEntryBox<float>)
			.Visibility(InVisibility)
			.AllowSpin(true)
			.EditableTextBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
			.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			.SpinBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FSpinBoxStyle>("SpinBox"))
			.MinValue(0.0f)
			.MaxValue(1.0f)
			.MinSliderValue(0.0f)
			.MaxSliderValue(1.0f)
			.PreventThrottling(true)
			.MaxFractionalDigits(AxisFractionalDigits)
			.LinearDeltaSensitivity(1.0)
			.Value_Lambda([InGetValue]() { return TOptional<float>(InGetValue()); })
			// The entry also reports its own text, rounded to the digits shown, whenever the value changes elsewhere (the
			// text box raises OnTextChanged for a new bound text); a value the entry shows already is not an edit, and
			// taking it would snap the UV to the shown digits.
			.OnValueChanged_Lambda([InGetValue, InSetValue](float InNewValue)
			{
				if (!IsShownAxisValue(InNewValue, InGetValue()))
				{
					InSetValue(InNewValue, /*bInIsInteractive*/ true);
				}
			})
			.OnValueCommitted_Lambda([InGetValue, InSetValue](float InNewValue, ETextCommit::Type)
			{
				if (!IsShownAxisValue(InNewValue, InGetValue()))
				{
					InSetValue(InNewValue, /*bInIsInteractive*/ false);
				}
			});
	}
}

void SCharacterUVColorSwatch::Construct(const FArguments& InArgs)
{
	// A null texture is tolerated (consistent with SCharacterUVColorPicker, which survives a missing texture): the brush
	// resource is simply left unset and the swatch draws empty rather than asserting.
	UV = InArgs._UV;
	OnUVChangedDelegate = InArgs._OnUVChanged;
	SwatchImage = InArgs._SwatchImage;
	bVIsUp = InArgs._bVIsUp;

	CrosshairBrush = FCoreStyle::Get().GetBrush("ColorWheel.Selector");

	ColorPickerTexture.Reset(InArgs._ColorPickerTexture);

	ColorPickerBrush.SetResourceObject(ColorPickerTexture.Get());
	ColorPickerBrush.SetImageSize(InArgs._SwatchSize);

	if (SwatchImage.IsSet())
	{
		// A caller's image may change size (e.g. while it is made), so the swatch keeps its own.
		ChildSlot
		[
			SNew(SImage)
			.Image(SwatchImage)
			.DesiredSizeOverride(FVector2D(InArgs._SwatchSize))
		];
	}
	else
	{
		ChildSlot
		[
			SNew(SImage)
			.Image(&ColorPickerBrush)
		];
	}
}

FVector2f SCharacterUVColorSwatch::FlipUV(const FVector2f& InUV) const
{
	return bVIsUp ? FVector2f(InUV.X, 1.0f - InUV.Y) : InUV;
}

FReply SCharacterUVColorSwatch::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bIsDragging = true;
		DragUserIndex = InMouseEvent.GetUserIndex();

		// Seed the virtual cursor from the click location, clamped into the swatch bounds. From here
		// on it is advanced by raw deltas in OnMouseMove rather than read from the screen position.
		const FVector2f LocalSize = InGeometry.GetLocalSize();
		FVector2f LocalPos = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
		LocalPos.X = FMath::Clamp(LocalPos.X, 0.0f, LocalSize.X);
		LocalPos.Y = FMath::Clamp(LocalPos.Y, 0.0f, LocalSize.Y);
		LastSwatchPosition = LocalPos;

		const FVector2f NewUV = SwatchPositionToUV(LastSwatchPosition, LocalSize);

		OnUVChangedDelegate.ExecuteIfBound(FlipUV(NewUV), bIsDragging);

		return FReply::Handled()
		.PreventThrottling()
		.CaptureMouse(SharedThis(this))
		.UseHighPrecisionMouseMovement(SharedThis(this))
		.SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}

	return FReply::Unhandled();
}

FReply SCharacterUVColorSwatch::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
	{
		bIsDragging = false;

		// LastSwatchPosition was kept clamped to the swatch bounds throughout the drag.
		const FVector2f NewUV = SwatchPositionToUV(LastSwatchPosition, InGeometry.GetLocalSize());

		OnUVChangedDelegate.ExecuteIfBound(FlipUV(NewUV), bIsDragging);

		// Before showing the mouse position again, set the cursor position to be where the UV cursor is.
		// See SColorWheel::OnMouseButtonUp for how to position the cursor in a sensible location.
		return FReply::Handled()
		.ReleaseMouseCapture()
		.SetMousePos(InGeometry.LocalToAbsolute(LastSwatchPosition).IntPoint());
	}

	return FReply::Unhandled();
}

void SCharacterUVColorSwatch::OnMouseLeave(const FPointerEvent& InMouseEvent)
{
	SCompoundWidget::OnMouseLeave(InMouseEvent);

	if (!bIsDragging)
	{
		return;
	}

	// Slate delivers this to the capturing widget as soon as the cursor moves outside it, and hit-testing uses the
	// real cursor position rather than the virtual one advanced by raw deltas in OnMouseMove. So an ordinary drag
	// leaves the swatch constantly, and ending it here would defeat that clamping, whose whole purpose is to hold
	// the selection at the edge while the cursor carries on past it. While the button is still held there is
	// nothing to end.
	if (InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		return;
	}

	// The button is no longer held, yet OnMouseButtonUp never arrived, so the press was consumed elsewhere: input
	// was stolen mid-drag, e.g. by the high-resolution-texture confirmation dialog popped by the edit. End the drag
	// exactly as OnMouseButtonUp would: commit the final value (bIsDragging == false maps to a committed,
	// non-interactive edit) and release the capture taken on mouse-down. Both are required: without the commit the
	// edit is left as a dangling interactive change, and without releasing capture the widget holds it indefinitely
	// while OnMouseMove keeps re-asserting bIsDragging (it runs only while capture is held).
	bIsDragging = false;

	const FVector2f NewUV = SwatchPositionToUV(LastSwatchPosition, GetTickSpaceGeometry().GetLocalSize());
	OnUVChangedDelegate.ExecuteIfBound(FlipUV(NewUV), bIsDragging);

	if (HasMouseCapture())
	{
		FSlateApplication::Get().ReleaseAllPointerCapture(DragUserIndex);
	}
}

FReply SCharacterUVColorSwatch::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!HasMouseCapture())
	{
		return FReply::Unhandled();
	}

	if (!bIsDragging)
	{
		bIsDragging = true;
	}

	const FVector2f LocalSize = InGeometry.GetLocalSize();

	// Advance our own virtual cursor by the raw movement delta and clamp it back into the swatch
	// bounds, storing the clamped result. This makes the selection saturate (hold) at the edge
	// instead of tracking the cursor off the swatch (mirrors SColorWheel::ProcessMouseAction).
	// The delta is in screen pixels; a swatch scaled down to fit the panel moves by the same distance on screen.
	LastSwatchPosition += InGeometry.GetAccumulatedLayoutTransform().Inverse().TransformVector(InMouseEvent.GetCursorDelta());
	LastSwatchPosition.X = FMath::Clamp(LastSwatchPosition.X, 0.0f, LocalSize.X);
	LastSwatchPosition.Y = FMath::Clamp(LastSwatchPosition.Y, 0.0f, LocalSize.Y);

	const FVector2f NewUV = SwatchPositionToUV(LastSwatchPosition, LocalSize);
	OnUVChangedDelegate.ExecuteIfBound(FlipUV(NewUV), bIsDragging);

	return FReply::Handled().PreventThrottling();
}

FCursorReply SCharacterUVColorSwatch::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	return bIsDragging ?
		FCursorReply::Cursor(EMouseCursor::None) :
		FCursorReply::Cursor(EMouseCursor::Default);
}

int32 SCharacterUVColorSwatch::OnPaint(const FPaintArgs& InArgs,
							  const FGeometry& InAllottedGeometry,
							  const FSlateRect& InWidgetClippingRect,
							  FSlateWindowElementList& OutDrawElements,
							  int32 InLayerId,
							  const FWidgetStyle& InWidgetStyle,
							  bool bInParentEnabled) const
{
	int32 LayerId = SCompoundWidget::OnPaint(InArgs,
											 InAllottedGeometry,
											 InWidgetClippingRect,
											 OutDrawElements,
											 InLayerId,
											 InWidgetStyle,
											 bInParentEnabled);

	LayerId++;

	const FVector2f LocalSize = InAllottedGeometry.GetLocalSize();
	const FVector2f UVPixelPos = FMath::Lerp(FVector2f::ZeroVector, LocalSize, FlipUV(UV.Get()));
	const FVector2f CrosshairBrushSize = CrosshairBrush->GetImageSize();
	const FVector2f CrosshairPos = UVPixelPos - (CrosshairBrushSize / 2.0f);
	const FGeometry CrosshairGeometry = InAllottedGeometry.MakeChild(CrosshairBrushSize, FSlateLayoutTransform{ CrosshairPos });

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, CrosshairGeometry.ToPaintGeometry(), CrosshairBrush);

	return LayerId;
}

void SCharacterUVColorPicker::Construct(const FArguments& InArgs)
{
	UV = InArgs._UV;
	ColorPickerTexture = TStrongObjectPtr<UTexture2D>{ InArgs._ColorPickerTexture };
	ColorPickerLabel = InArgs._ColorPickerLabel;
	ULabelOverride = InArgs._ULabelOverride;
	VLabelOverride = InArgs._VLabelOverride;
	OnUVChangedDelegate = InArgs._OnUVChanged;
	OnSampleColorDelegate = InArgs._OnSampleColor;
	SwatchImage = InArgs._SwatchImage;
	bVIsUp = InArgs._bVIsUp;
	bUseSRGBInColorBlock = InArgs._bUseSRGBInColorBlock;
	SwatchSize = InArgs._SwatchSize;
	Slice = InArgs._Slice;
	NumSlices = InArgs._NumSlices;
	SliceLabel = InArgs._SliceLabel;
	OnSliceChangedDelegate = InArgs._OnSliceChanged;
	OnGetSliceValueDelegate = InArgs._OnGetSliceValue;
	Display = InArgs._Display;
	bShowValue = InArgs._bShowValue;
	bShowUVSliders = InArgs._bShowUVSliders;
	OnColorValueEnteredDelegate = InArgs._OnColorValueEntered;

	// A missing texture or an unreadable source image leaves TextureImageData empty; SampleTexture() handles
	// that case (returns a neutral color) rather than crashing. Log so the misconfiguration is still visible.
	// A caller that supplies both the colors and the swatch image needs no texture at all.
	const bool bNeedsTexture = !OnSampleColorDelegate.IsBound() || !SwatchImage.IsSet();
	if (bNeedsTexture && !ColorPickerTexture)
	{
		UE_LOGF(LogCharacterEditTools, Warning, "UV color picker has no color picker texture; the swatch will be empty.");
	}
	else if (bNeedsTexture && !OnSampleColorDelegate.IsBound())
	{
		// Only the colors are sampled from the texture's source image; a bound OnSampleColor supplies them instead.
		if (!FImageUtils::GetTexture2DSourceImage(ColorPickerTexture.Get(), TextureImageData))
		{
			UE_LOGF(LogCharacterEditTools, Warning, "Failed to read the source image from color picker texture '%ls'; the swatch will be empty.", *ColorPickerTexture->GetName());
		}
		else if (TextureImageData.Format != ERawImageFormat::BGRA8)
		{
			// The source image comes back in the texture's native raw format (G8, RGBA16, BGRE8, ...), but
			// SampleTexture() accesses the pixels as BGRA8. Convert once here (preserving the gamma space) so the
			// sample-time AsBGRA8() is always valid rather than asserting on a format mismatch.
			TextureImageData.ChangeFormat(ERawImageFormat::BGRA8, TextureImageData.GammaSpace);
		}
	}

	const TAttribute<EVisibility> ValueVisibility = TAttribute<EVisibility>::CreateSPLambda(this, [this]()
	{
		return IsValueShown() ? EVisibility::Visible : EVisibility::Collapsed;
	});

	// Both displays are built once and switched by the attribute, so a change of the view options rebuilds nothing.
	TSharedPtr<SWidgetSwitcher> Switcher;
	ChildSlot
	[
		SAssignNew(Switcher, SWidgetSwitcher)
		.WidgetIndex(this, &SCharacterUVColorPicker::GetDisplayIndex)

		+ SWidgetSwitcher::Slot()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.MinDesiredWidth(InArgs._ColorBlockMinWidth > 0.0f ? FOptionalSize(InArgs._ColorBlockMinWidth) : FOptionalSize())
				.MaxDesiredWidth(InArgs._ColorBlockMaxWidth > 0.0f ? FOptionalSize(InArgs._ColorBlockMaxWidth) : FOptionalSize())
				[
					MakeColorBlock(/*bInOpensWindow*/ true)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.Visibility(ValueVisibility)
				[
					MakeValueBoxes()
				]
			]
		]

		+ SWidgetSwitcher::Slot()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 2.0f, 0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.HeightOverride(18.0f)
					[
						MakeColorBlock(/*bInOpensWindow*/ false)
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SBox)
					.Visibility(ValueVisibility)
					[
						MakeValueBoxes()
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakePickerContent(ULabelOverride.Get(), VLabelOverride.Get(), /*bInPlace*/ true, &InlineSwatch)
			]
		]
	];

	// Slate reads a bound attribute at the widget's first prepass, not when it is bound, so the first layout would
	// otherwise be the collapsed one.
	Switcher->UpdateAllAttributes();
}

int32 SCharacterUVColorPicker::GetDisplayIndex() const
{
	return GetDisplay() == ECharacterUVColorPickerDisplay::Expanded ? 1 : 0;
}

ECharacterUVColorPickerDisplay SCharacterUVColorPicker::GetDisplay() const
{
	return Display.Get(ECharacterUVColorPickerDisplay::Collapsed);
}

bool SCharacterUVColorPicker::IsValueShown() const
{
	return bShowValue.Get(false);
}

bool SCharacterUVColorPicker::AreUVSlidersShown() const
{
	return bShowUVSliders.Get(true);
}

TSharedPtr<SCharacterUVColorSwatch> SCharacterUVColorPicker::GetInlineSwatch() const
{
	return GetDisplay() == ECharacterUVColorPickerDisplay::Expanded ? InlineSwatch : nullptr;
}

TSharedRef<SWidget> SCharacterUVColorPicker::MakeColorBlock(bool bInOpensWindow)
{
	return SNew(SColorBlock)
		.Color(this, &SCharacterUVColorPicker::SampleTexture)
		.UseSRGB(bUseSRGBInColorBlock)
		.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
		.AlphaBackgroundBrush(FAppStyle::Get().GetBrush("ColorPicker.RoundedAlphaBackground"))
		.ShowBackgroundForAlpha(true)
		.CornerRadius(FVector4(2.f, 2.f, 2.f, 2.f))
		.ToolTipText(bInOpensWindow
			? TAttribute<FText>::CreateSPLambda(this, [this]()
			{
				return FText::Format(LOCTEXT("ColorBlockToolTip", "{0}: {1}. Click to pick the color."), ColorPickerLabel.Get(), GetHexText());
			})
			: TAttribute<FText>::CreateSPLambda(this, [this]()
			{
				return FText::Format(LOCTEXT("InlineColorBlockToolTip", "{0}: {1}"), ColorPickerLabel.Get(), GetHexText());
			}))
		.OnMouseButtonDown(bInOpensWindow ? FPointerEventHandler::CreateSP(this, &SCharacterUVColorPicker::OnUVColorBlockClicked) : FPointerEventHandler());
}

TSharedRef<SWidget> SCharacterUVColorPicker::MakeValueBoxes()
{
	const FSlateFontInfo Font = FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont"));
	const FText ValueToolTip = LOCTEXT("ValueToolTip", "Copy this value, or type or paste a color (hex RRGGBB or RRGGBBAA, R, G, B from 0 to 255, or a copied color) and press Enter to move the picker to the nearest color it holds.");

	// As the engine color picker's Hex sRGB box: an editable text box of FColor::ToHex, read with FColor::FromHex.
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SEditableTextBox)
			.MinDesiredWidth(76.0f)
			.Font(Font)
			.Text(this, &SCharacterUVColorPicker::GetHexText)
			.ToolTipText(FText::Format(LOCTEXT("HexToolTip", "Hex sRGB (RRGGBBAA). {0}"), ValueToolTip))
			.SelectAllTextWhenFocused(true)
			.ClearKeyboardFocusOnCommit(true)
			.OnTextCommitted(this, &SCharacterUVColorPicker::HandleValueCommitted, /*bInHex*/ true)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SEditableTextBox)
			.MinDesiredWidth(88.0f)
			.Font(Font)
			.Text(this, &SCharacterUVColorPicker::GetRGBText)
			.ToolTipText(FText::Format(LOCTEXT("RGBToolTip", "R, G, B (sRGB, 0 to 255). {0}"), ValueToolTip))
			.SelectAllTextWhenFocused(true)
			.ClearKeyboardFocusOnCommit(true)
			.OnTextCommitted(this, &SCharacterUVColorPicker::HandleValueCommitted, /*bInHex*/ false)
		];
}

void SCharacterUVColorPicker::HandleValueCommitted(const FText& InText, ETextCommit::Type InCommitType, bool bInHex)
{
	if (InCommitType != ETextCommit::OnEnter && InCommitType != ETextCommit::OnUserMovedFocus)
	{
		return;
	}

	// Focus leaving a box the user only selected text in to copy it is not an edit.
	const FString Shown = (bInHex ? GetHexText() : GetRGBText()).ToString();
	const FString Text = InText.ToString().TrimStartAndEnd();
	if (Text.IsEmpty() || Text.Equals(Shown, ESearchCase::IgnoreCase))
	{
		return;
	}
	PasteColorValue(Text);
}

TSharedRef<SWidget> SCharacterUVColorPicker::MakePickerContent(const FText& InULabel, const FText& InVLabel, bool bInPlace, TSharedPtr<SCharacterUVColorSwatch>* OutSwatch)
{
	const FText ULabel = !InULabel.IsEmptyOrWhitespace() ? InULabel : LOCTEXT("DefaultULabel", "U");
	const FText VLabel = !InVLabel.IsEmptyOrWhitespace() ? InVLabel : LOCTEXT("DefaultVLabel", "V");
	const TAttribute<EVisibility> SliceVisibility = TAttribute<EVisibility>::CreateSPLambda(this, [this]()
	{
		return NumSlices.Get(0) > 1 ? EVisibility::Visible : EVisibility::Collapsed;
	});
	// The window and the in-place content are built once and follow the option through this attribute.
	const TAttribute<EVisibility> UVSliderVisibility = TAttribute<EVisibility>::CreateSPLambda(this, [this]()
	{
		return AreUVSlidersShown() ? EVisibility::Visible : EVisibility::Collapsed;
	});
	const TSharedRef<UE::CharacterEditToolsEditor::Private::FUVColorSliceValueTypeInterface> SliceTypeInterface =
		MakeShared<UE::CharacterEditToolsEditor::Private::FUVColorSliceValueTypeInterface>(NumSlices, OnGetSliceValueDelegate);

	// The window is a top-level window that Slate and other holders keep, so it can outlive the picker; its widgets hold
	// the picker weakly.
	const TAttribute<TOptional<int32>> MaxSlice = TAttribute<TOptional<int32>>::CreateSPLambda(this, [this]()
	{
		return TOptional<int32>(FMath::Max(NumSlices.Get(0) - 1, 0));
	});
	const TWeakPtr<SCharacterUVColorPicker> WeakThis = SharedThis(this);

	// Pin the swatch to the previous fixed window width (client width minus the border padding) unless the caller
	// sizes it; the auto-sized window then matches the old width while still hugging the content height.
	const FVector2f DefaultWindowSize{ 450.f, 250.f };
	TSharedPtr<SCharacterUVColorSwatch> Swatch;
	TSharedRef<SBox> SwatchBox = SNew(SBox)
		.WidthOverride(SwatchSize.IsSet() ? SwatchSize->X : static_cast<float>(DefaultWindowSize.X) - 32.0f)
		[
			SAssignNew(Swatch, SCharacterUVColorSwatch)
			.UV(UV)
			.ColorPickerTexture(ColorPickerTexture.Get())
			.SwatchImage(SwatchImage)
			.SwatchSize(SwatchSize.Get(FVector2f(256.0f, 128.0f)))
			.bVIsUp(bVIsUp)
			.ToolTipText(FText::Format(LOCTEXT("SwatchToolTip", "Click or drag to pick {0}."), ColorPickerLabel.Get()))
			.OnUVChanged(OnUVChangedDelegate)
		];
	if (SwatchSize.IsSet())
	{
		SwatchBox->SetHeightOverride(SwatchSize->Y);
	}
	if (OutSwatch)
	{
		*OutSwatch = Swatch;
	}

	// In place, a column narrower than the window's swatch scales it down whole, so that it keeps the window's aspect.
	TSharedRef<SWidget> SwatchContent = SwatchBox;
	if (bInPlace)
	{
		SwatchContent = SNew(SScaleBox)
			.Stretch(EStretch::ScaleToFitX)
			.StretchDirection(EStretchDirection::DownOnly)
			.HAlign(HAlign_Left)
			[
				SwatchBox
			];
	}

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SwatchContent
		]

			// Slice, U and V sliders in a 2-column grid: an auto-width label column shared by all rows (so the
			// sliders line up and fill to the right) and a fill-width slider column. Labels centered vertically.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 6.0f, 0.0f, 4.0f)
		[
			SNew(SGridPanel)
			.FillColumn(1, 1.0f)

			+ SGridPanel::Slot(0, 0)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 2.0f, 8.0f, 2.0f)
			[
				SNew(STextBlock)
				.Visibility(SliceVisibility)
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				.Text(SliceLabel)
				.ToolTipText(SliceLabel)
			]
			+ SGridPanel::Slot(1, 0)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 2.0f, 0.0f, 2.0f)
			[
				SNew(SNumericEntryBox<int32>)
				.Visibility(SliceVisibility)
				.AllowSpin(true)
				.EditableTextBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				.SpinBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FSpinBoxStyle>("SpinBox"))
				.TypeInterface(SliceTypeInterface)
				.MinValue(0)
				.MinSliderValue(0)
				.MaxValue(MaxSlice)
				.MaxSliderValue(MaxSlice)
				.PreventThrottling(true)
				.Value(TAttribute<TOptional<int32>>::CreateSPLambda(this, [this]() { return TOptional<int32>(Slice.Get(0)); }))
				.OnValueChanged(SNumericEntryBox<int32>::FOnValueChanged::CreateSPLambda(this, [this](int32 InNewSlice)
				{
					// As the axis sliders: the entry reports the slice it shows when the slice changes elsewhere.
					if (InNewSlice != Slice.Get(0))
					{
						OnSliceChangedDelegate.ExecuteIfBound(InNewSlice, /*bInIsInteractive*/ true);
					}
				}))
				.OnValueCommitted(SNumericEntryBox<int32>::FOnValueCommitted::CreateSPLambda(this, [this](int32 InNewSlice, ETextCommit::Type)
				{
					OnSliceChangedDelegate.ExecuteIfBound(InNewSlice, /*bInIsInteractive*/ false);
				}))
			]

			+ SGridPanel::Slot(0, 1)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 2.0f, 8.0f, 2.0f)
			[
				SNew(STextBlock)
				.Visibility(UVSliderVisibility)
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				.Text(ULabel)
				.ToolTipText(ULabel)
			]
			+ SGridPanel::Slot(1, 1)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 2.0f, 0.0f, 2.0f)
			[
				MakeAxisSlider(
					UVSliderVisibility,
					[WeakThis]()
					{
						const TSharedPtr<SCharacterUVColorPicker> This = WeakThis.Pin();
						return This ? This->UV.Get().X : 0.0f;
					},
					[WeakThis](float InNewValue, bool bInIsInteractive)
					{
						if (const TSharedPtr<SCharacterUVColorPicker> This = WeakThis.Pin())
						{
							This->OnUVChangedDelegate.ExecuteIfBound(FVector2f{ InNewValue, This->UV.Get().Y }, bInIsInteractive);
						}
					})
			]

			+ SGridPanel::Slot(0, 2)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 2.0f, 8.0f, 2.0f)
			[
				SNew(STextBlock)
				.Visibility(UVSliderVisibility)
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				.Text(VLabel)
				.ToolTipText(VLabel)
			]
			+ SGridPanel::Slot(1, 2)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 2.0f, 0.0f, 2.0f)
			[
				MakeAxisSlider(
					UVSliderVisibility,
					[WeakThis]()
					{
						const TSharedPtr<SCharacterUVColorPicker> This = WeakThis.Pin();
						return This ? This->UV.Get().Y : 0.0f;
					},
					[WeakThis](float InNewValue, bool bInIsInteractive)
					{
						if (const TSharedPtr<SCharacterUVColorPicker> This = WeakThis.Pin())
						{
							This->OnUVChangedDelegate.ExecuteIfBound(FVector2f{ This->UV.Get().X, InNewValue }, bInIsInteractive);
						}
					})
			]
		];
}

FReply SCharacterUVColorPicker::OnUVColorBlockClicked(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent)
{
	OpenPickerWindow();
	return FReply::Handled();
}

TSharedPtr<SWindow> SCharacterUVColorPicker::GetPickerWindow() const
{
	return Window;
}

void SCharacterUVColorPicker::OpenPickerWindow()
{
	// A window that was never shown (the picker was offscreen) has nothing for Slate to destroy.
	if (Window.IsValid() && Window->GetNativeWindow().IsValid())
	{
		Window->RequestDestroyWindow();
	}
	Window.Reset();

	// Determine the position of the window so that it will spawn near the mouse, but not go off the screen.
	const FVector2f CursorPos = FSlateApplication::Get().GetCursorPos();
	const FSlateRect Anchor(CursorPos.X, CursorPos.Y, CursorPos.X, CursorPos.Y);

	const FVector2f DefaultWindowSize{ 450.f, 250.f };
	const bool bAutoAdjustForDPIScale = true;
	const FVector2f ProposedPlacement = FVector2f::ZeroVector;
	const FVector2f AdjustedSummonLocation = FSlateApplication::Get().CalculatePopupWindowPosition(Anchor,
																								   DefaultWindowSize,
																								   bAutoAdjustForDPIScale,
																								   ProposedPlacement,
																								   Orient_Horizontal);

	const FText ULabel = ULabelOverride.IsSet() ? ULabelOverride.Get() : FText::GetEmpty();
	const FText VLabel = VLabelOverride.IsSet() ? VLabelOverride.Get() : FText::GetEmpty();

	SAssignNew(Window, SWindow)
	.AutoCenter(EAutoCenter::None)
	.ScreenPosition(AdjustedSummonLocation)
	.SupportsMaximize(false)
	.SupportsMinimize(false)
	// Auto-size to the content (swatch + sliders) so there is no empty space below the sliders.
	.SizingRule(ESizingRule::Autosized)
	.Title(ColorPickerLabel)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
		.Padding(FMargin{ 16.0, 16.0 })
		[
			MakePickerContent(ULabel, VLabel, /*bInPlace*/ false)
		]
	];

	// The window is a child of the parent widget's window. A picker drawn offscreen has none: its window stays unshown.
	FWidgetPath WidgetPath;
	if (FSlateApplication::Get().GeneratePathToWidgetUnchecked(SharedThis(this), WidgetPath) && WidgetPath.IsValid())
	{
		Window = FSlateApplication::Get().AddWindowAsNativeChild(Window.ToSharedRef(), WidgetPath.GetWindow());
	}
}

FLinearColor SCharacterUVColorPicker::SampleTexture() const
{
	if (OnSampleColorDelegate.IsBound())
	{
		return OnSampleColorDelegate.Execute(UV.Get());
	}

	// No (or unreadable) source image: nothing to sample. Return a neutral color instead of indexing empty data.
	if (TextureImageData.GetWidth() <= 0 || TextureImageData.GetHeight() <= 0)
	{
		return FLinearColor::Black;
	}

	const FVector2f UVValue = FVector2f(FMath::Clamp(UV.Get().X, 0.f, 1.f), FMath::Clamp(UV.Get().Y, 0.f, 1.f));

	const FInt64Vector2 PixelCoords =
	{
		FMath::RoundToInt((TextureImageData.GetWidth() - 1) * UVValue.X),
		FMath::RoundToInt((TextureImageData.GetHeight() - 1) * UVValue.Y)
	};
	return TextureImageData.AsBGRA8()[PixelCoords.X + PixelCoords.Y * TextureImageData.GetWidth()];
}

FColor SCharacterUVColorPicker::GetColorValue() const
{
	FColor Color = SampleTexture().ToFColor(bUseSRGBInColorBlock);
	Color.A = 255;
	return Color;
}

FString SCharacterUVColorPicker::FormatHex(const FColor& InColor)
{
	return FColor(InColor.R, InColor.G, InColor.B, 255).ToHex();
}

FString SCharacterUVColorPicker::FormatRGB(const FColor& InColor)
{
	return FString::Printf(TEXT("%d, %d, %d"), InColor.R, InColor.G, InColor.B);
}

void SCharacterUVColorPicker::UpdateValueTexts() const
{
	// The text boxes read the value every frame; the texts are made again only when the color changes.
	const FColor Color = GetColorValue();
	if (!ValueTextsColor.IsSet() || ValueTextsColor.GetValue() != Color)
	{
		ValueTextsColor = Color;
		HexText = FText::FromString(FormatHex(Color));
		RGBText = FText::FromString(FormatRGB(Color));
	}
}

FText SCharacterUVColorPicker::GetHexText() const
{
	UpdateValueTexts();
	return HexText;
}

FText SCharacterUVColorPicker::GetRGBText() const
{
	UpdateValueTexts();
	return RGBText;
}

bool SCharacterUVColorPicker::ParseColorValue(const FString& InText, FColor& OutColor)
{
	const FString Text = InText.TrimStartAndEnd();
	if (Text.IsEmpty())
	{
		return false;
	}

	// A copied FColor or FLinearColor property: "(R=..,G=..,B=..,A=..)". A linear color has fractions.
	if (Text.Contains(TEXT("R=")) || Text.Contains(TEXT("r=")))
	{
		if (Text.Contains(TEXT(".")))
		{
			FLinearColor Linear;
			if (!Linear.InitFromString(Text))
			{
				return false;
			}
			OutColor = Linear.ToFColor(/*bSRGB*/ true);
		}
		else if (!OutColor.InitFromString(Text))
		{
			return false;
		}
		OutColor.A = 255;
		return true;
	}

	// R, G, B: three integers from 0 to 255.
	TArray<FString> Parts;
	Text.Replace(TEXT(","), TEXT(" ")).ParseIntoArrayWS(Parts);
	if (Parts.Num() == 3 || (Parts.Num() == 4 && !Text.StartsWith(TEXT("#"))))
	{
		int32 Channels[4] = { 0, 0, 0, 255 };
		bool bAllIntegers = true;
		for (int32 Index = 0; Index < Parts.Num() && bAllIntegers; ++Index)
		{
			bAllIntegers = Parts[Index].IsNumeric() && !Parts[Index].Contains(TEXT(".")) && !Parts[Index].StartsWith(TEXT("-"));
			Channels[Index] = bAllIntegers ? FCString::Atoi(*Parts[Index]) : 0;
			bAllIntegers = bAllIntegers && Channels[Index] <= 255;
		}
		if (bAllIntegers)
		{
			OutColor = FColor(static_cast<uint8>(Channels[0]), static_cast<uint8>(Channels[1]), static_cast<uint8>(Channels[2]), 255);
			return true;
		}
		return false;
	}

	// Hex, as FColor::FromHex reads it, which takes any character as a digit: only hex digits are accepted here.
	const FString Hex = Text.StartsWith(TEXT("#")) ? Text.RightChop(1) : Text;
	if (Hex.Len() != 3 && Hex.Len() != 6 && Hex.Len() != 8)
	{
		return false;
	}
	for (const TCHAR Character : Hex)
	{
		if (!FChar::IsHexDigit(Character))
		{
			return false;
		}
	}
	OutColor = FColor::FromHex(Hex);
	OutColor.A = 255;
	return true;
}

TOptional<FVector2f> SCharacterUVColorPicker::FindNearestTexel(const FColor& InColor) const
{
	const int64 Width = TextureImageData.GetWidth();
	const int64 Height = TextureImageData.GetHeight();
	if (Width <= 0 || Height <= 0)
	{
		return {};
	}

	// Compared as SampleTexture() and the color block show a texel, so that the texel found shows InColor's value.
	const TArrayView64<const FColor> Texels = TextureImageData.AsBGRA8();
	int64 BestIndex = 0;
	int32 BestDistance = MAX_int32;
	for (int64 Index = 0; Index < Texels.Num() && BestDistance > 0; ++Index)
	{
		const FColor Shown = FLinearColor(Texels[Index]).ToFColor(bUseSRGBInColorBlock);
		const int32 DR = static_cast<int32>(Shown.R) - InColor.R;
		const int32 DG = static_cast<int32>(Shown.G) - InColor.G;
		const int32 DB = static_cast<int32>(Shown.B) - InColor.B;
		const int32 Distance = DR * DR + DG * DG + DB * DB;
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			BestIndex = Index;
		}
	}
	return FVector2f(
		Width > 1 ? static_cast<float>(BestIndex % Width) / static_cast<float>(Width - 1) : 0.0f,
		Height > 1 ? static_cast<float>(BestIndex / Width) / static_cast<float>(Height - 1) : 0.0f);
}

bool SCharacterUVColorPicker::SetColorValue(const FColor& InColor)
{
	const FColor Color(InColor.R, InColor.G, InColor.B, 255);
	if (OnColorValueEnteredDelegate.IsBound())
	{
		return OnColorValueEnteredDelegate.Execute(Color);
	}

	const TOptional<FVector2f> NearestUV = FindNearestTexel(Color);
	if (!NearestUV.IsSet() || !OnUVChangedDelegate.IsBound())
	{
		return false;
	}
	OnUVChangedDelegate.Execute(NearestUV.GetValue(), /*bInIsDragging*/ false);
	return true;
}

bool SCharacterUVColorPicker::PasteColorValue(const FString& InText)
{
	FColor Color;
	if (!ParseColorValue(InText, Color))
	{
		UE_LOGF(LogCharacterEditTools, Display, "'%ls' is not a color value; the picker is left as it was.", *InText);
		return false;
	}
	return SetColorValue(Color);
}

void SCharacterUVColorPicker::CopyColorValue() const
{
	FPlatformApplicationMisc::ClipboardCopy(*FormatHex(GetColorValue()));
}

bool SCharacterUVColorPicker::PasteColorValueFromClipboard()
{
	FString Text;
	FPlatformApplicationMisc::ClipboardPaste(Text);
	return PasteColorValue(Text);
}

SCharacterUVColorPicker::~SCharacterUVColorPicker()
{
	// A window that was never shown (the picker was offscreen) has nothing for Slate to destroy.
	if (Window.IsValid() && Window->GetNativeWindow().IsValid())
	{
		Window->RequestDestroyWindow();
	}
	Window.Reset();
}

#undef LOCTEXT_NAMESPACE
