// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialEdit/Widgets/SUVColorPicker.h"

// Core
#include "Misc/Optional.h"
#include "Templates/Function.h"

// CoreUObject
#include "UObject/ObjectKey.h"

// CharacterEditTools
#include "CharacterEditToolsLog.h"

// Engine
#include "Engine/Texture2D.h"
#include "ImageUtils.h"

// Slate
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Input/SNumericEntryBox.h"

#define LOCTEXT_NAMESPACE "SUVColorPicker"

namespace
{
	/**
	 * Normalises an accumulated local swatch position into a [0,1] UV, guarding against a zero-sized geometry
	 * (a bare division would otherwise yield a NaN/Inf UV). A zero extent maps that axis to 0.
	 */
	FVector2f SwatchPositionToUV(const FVector2f& InLocalPosition, const FVector2f& InLocalSize)
	{
		return FVector2f(
			InLocalSize.X > 0.0f ? InLocalPosition.X / InLocalSize.X : 0.0f,
			InLocalSize.Y > 0.0f ? InLocalPosition.Y / InLocalSize.Y : 0.0f);
	}

	/** Builds one [0,1] axis spin slider for the picker. The label is laid out separately so the axes can align. */
	TSharedRef<SWidget> MakeAxisSlider(TFunction<float()> InGetValue, TFunction<void(float /*InNewValue*/, bool /*bInIsInteractive*/)> InSetValue)
	{
		return SNew(SNumericEntryBox<float>)
			.AllowSpin(true)
			.EditableTextBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
			.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
			.SpinBoxStyle(&FCoreStyle::Get().GetWidgetStyle<FSpinBoxStyle>("SpinBox"))
			.MinValue(0.0f)
			.MaxValue(1.0f)
			.MinSliderValue(0.0f)
			.MaxSliderValue(1.0f)
			.PreventThrottling(true)
			.MaxFractionalDigits(2)
			.LinearDeltaSensitivity(1.0)
			.Value_Lambda([InGetValue]() { return TOptional<float>(InGetValue()); })
			.OnValueChanged_Lambda([InSetValue](float InNewValue) { InSetValue(InNewValue, /*bInIsInteractive*/ true); })
			.OnValueCommitted_Lambda([InSetValue](float InNewValue, ETextCommit::Type) { InSetValue(InNewValue, /*bInIsInteractive*/ false); });
	}
}

void SUVColorSwatch::Construct(const FArguments& InArgs)
{
	// A null texture is tolerated (consistent with SUVColorPicker, which survives a missing texture): the brush
	// resource is simply left unset and the swatch draws empty rather than asserting.
	UV = InArgs._UV;
	OnUVChangedDelegate = InArgs._OnUVChanged;

	CrosshairBrush = FCoreStyle::Get().GetBrush("ColorWheel.Selector");

	ColorPickerTexture.Reset(InArgs._ColorPickerTexture);

	const FVector2f TextureSize(256.0f, 128.0f);
	
	ColorPickerBrush.SetResourceObject(ColorPickerTexture.Get());
	ColorPickerBrush.SetImageSize(TextureSize);

	ChildSlot
	[
		SNew(SImage)
		.Image(&ColorPickerBrush)
	];
}

FReply SUVColorSwatch::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bIsDragging = true;

		// Seed the virtual cursor from the click location, clamped into the swatch bounds. From here
		// on it is advanced by raw deltas in OnMouseMove rather than read from the screen position.
		const FVector2f LocalSize = InGeometry.GetLocalSize();
		FVector2f LocalPos = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
		LocalPos.X = FMath::Clamp(LocalPos.X, 0.0f, LocalSize.X);
		LocalPos.Y = FMath::Clamp(LocalPos.Y, 0.0f, LocalSize.Y);
		LastSwatchPosition = LocalPos;

		const FVector2f NewUV = SwatchPositionToUV(LastSwatchPosition, LocalSize);

		OnUVChangedDelegate.ExecuteIfBound(NewUV, bIsDragging);

		return FReply::Handled()
		.PreventThrottling()
		.CaptureMouse(SharedThis(this))
		.UseHighPrecisionMouseMovement(SharedThis(this))
		.SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}

	return FReply::Unhandled();
}

FReply SUVColorSwatch::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
	{
		bIsDragging = false;

		// LastSwatchPosition was kept clamped to the swatch bounds throughout the drag.
		const FVector2f NewUV = SwatchPositionToUV(LastSwatchPosition, InGeometry.GetLocalSize());

		OnUVChangedDelegate.ExecuteIfBound(NewUV, bIsDragging);

		// Before showing the mouse position again, set the cursor position to be where the UV cursor is.
		// See SColorWheel::OnMouseButtonUp for how to position the cursor in a sensible location.
		return FReply::Handled()
		.ReleaseMouseCapture()
		.SetMousePos(InGeometry.LocalToAbsolute(LastSwatchPosition).IntPoint());
	}

	return FReply::Unhandled();
}

void SUVColorSwatch::OnMouseLeave(const FPointerEvent& InMouseEvent)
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
	OnUVChangedDelegate.ExecuteIfBound(NewUV, bIsDragging);

	if (HasMouseCapture())
	{
		FSlateApplication::Get().ReleaseAllPointerCapture();
	}
}

FReply SUVColorSwatch::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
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
	LastSwatchPosition += InMouseEvent.GetCursorDelta();
	LastSwatchPosition.X = FMath::Clamp(LastSwatchPosition.X, 0.0f, LocalSize.X);
	LastSwatchPosition.Y = FMath::Clamp(LastSwatchPosition.Y, 0.0f, LocalSize.Y);

	const FVector2f NewUV = SwatchPositionToUV(LastSwatchPosition, LocalSize);
	OnUVChangedDelegate.ExecuteIfBound(NewUV, bIsDragging);

	return FReply::Handled().PreventThrottling();
}

FCursorReply SUVColorSwatch::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	return bIsDragging ?
		FCursorReply::Cursor(EMouseCursor::None) :
		FCursorReply::Cursor(EMouseCursor::Default);
}

int32 SUVColorSwatch::OnPaint(const FPaintArgs& InArgs,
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
	const FVector2f UVPixelPos = FMath::Lerp(FVector2f::ZeroVector, LocalSize, UV.Get());
	const FVector2f CrosshairBrushSize = CrosshairBrush->GetImageSize();
	const FVector2f CrosshairPos = UVPixelPos - (CrosshairBrushSize / 2.0f);
	const FGeometry CrosshairGeometry = InAllottedGeometry.MakeChild(CrosshairBrushSize, FSlateLayoutTransform{ CrosshairPos });

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, CrosshairGeometry.ToPaintGeometry(), CrosshairBrush);

	return LayerId;
}

void SUVColorPicker::Construct(const FArguments& InArgs)
{
	UV = InArgs._UV;
	ColorPickerTexture = TStrongObjectPtr<UTexture2D>{ InArgs._ColorPickerTexture };
	ColorPickerLabel = InArgs._ColorPickerLabel;
	ULabelOverride = InArgs._ULabelOverride;
	VLabelOverride = InArgs._VLabelOverride;
	OnUVChangedDelegate = InArgs._OnUVChanged;

	// A missing texture or an unreadable source image leaves TextureImageData empty; SampleTexture() handles
	// that case (returns a neutral colour) rather than crashing. Log so the misconfiguration is still visible.
	if (!ColorPickerTexture)
	{
		UE_LOGF(LogCharacterEditTools, Warning, "UV color picker has no color picker texture; the swatch will be empty.");
	}
	else if (!FImageUtils::GetTexture2DSourceImage(ColorPickerTexture.Get(), TextureImageData))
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

	ChildSlot
	[
		SNew(SColorBlock)
		.Color(this, &SUVColorPicker::SampleTexture)
		.UseSRGB(InArgs._bUseSRGBInColorBlock)
		.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
		.AlphaBackgroundBrush(FAppStyle::Get().GetBrush("ColorPicker.RoundedAlphaBackground"))
		.ShowBackgroundForAlpha(true)
		.CornerRadius(FVector4(2.f, 2.f, 2.f, 2.f))
		.OnMouseButtonDown(this, &SUVColorPicker::OnUVColorBlockClicked)
	];
}

FReply SUVColorPicker::OnUVColorBlockClicked(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent)
{
	if (Window.IsValid())
	{
		Window->RequestDestroyWindow();
	}

	// Determine the position of the window so that it will spawn near the mouse, but not go off the screen.
	const FVector2D CursorPos = FSlateApplication::Get().GetCursorPos();
	const FSlateRect Anchor(CursorPos.X, CursorPos.Y, CursorPos.X, CursorPos.Y);

	const FVector2D DefaultWindowSize{ 450.0, 250.0 };
	const bool bAutoAdjustForDPIScale = true;
	const FVector2D ProposedPlacement = FVector2D::ZeroVector;
	const FVector2D AdjustedSummonLocation = FSlateApplication::Get().CalculatePopupWindowPosition(Anchor,
																								   DefaultWindowSize,
																								   bAutoAdjustForDPIScale,
																								   ProposedPlacement,
																								   Orient_Horizontal);

	const FText ULabel = (ULabelOverride.IsSet() && !ULabelOverride.Get().IsEmptyOrWhitespace()) ? ULabelOverride.Get() : LOCTEXT("DefaultULabel", "U");
	const FText VLabel = (VLabelOverride.IsSet() && !VLabelOverride.Get().IsEmptyOrWhitespace()) ? VLabelOverride.Get() : LOCTEXT("DefaultVLabel", "V");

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
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				// Pin the content to the previous fixed window width (client width minus the border padding);
				// the auto-sized window then matches the old width while still hugging the content height.
				SNew(SBox)
				.WidthOverride(static_cast<float>(DefaultWindowSize.X) - 32.0f)
				[
					SNew(SUVColorSwatch)
					.UV(UV)
					.ColorPickerTexture(ColorPickerTexture.Get())
					.OnUVChanged(OnUVChangedDelegate)
				]
			]

				// U and V sliders in a 2-column grid: an auto-width label column shared by both rows (so the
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
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Text(ULabel)
					.ToolTipText(ULabel)
				]
				+ SGridPanel::Slot(1, 0)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 2.0f, 0.0f, 2.0f)
				[
					MakeAxisSlider(
						[this]() { return UV.Get().X; },
						[this](float InNewValue, bool bInIsInteractive)
						{
							OnUVChangedDelegate.ExecuteIfBound(FVector2f{ InNewValue, UV.Get().Y }, bInIsInteractive);
						})
				]

				+ SGridPanel::Slot(0, 1)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 2.0f, 8.0f, 2.0f)
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Text(VLabel)
					.ToolTipText(VLabel)
				]
				+ SGridPanel::Slot(1, 1)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 2.0f, 0.0f, 2.0f)
				[
					MakeAxisSlider(
						[this]() { return UV.Get().Y; },
						[this](float InNewValue, bool bInIsInteractive) 
						{ 
							OnUVChangedDelegate.ExecuteIfBound(FVector2f{ UV.Get().X, InNewValue }, bInIsInteractive);
						})
				]
			]
		]
	];

	// Find the window of the parent widget
	FWidgetPath WidgetPath;
	FSlateApplication::Get().GeneratePathToWidgetChecked(SharedThis(this), WidgetPath);
	Window = FSlateApplication::Get().AddWindowAsNativeChild(Window.ToSharedRef(), WidgetPath.GetWindow());

	return FReply::Handled();
}

FLinearColor SUVColorPicker::SampleTexture() const
{
	// No (or unreadable) source image: nothing to sample. Return a neutral colour instead of indexing empty data.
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

SUVColorPicker::~SUVColorPicker()
{
	if (Window.IsValid())
	{
		Window->RequestDestroyWindow();
	}
}

#undef LOCTEXT_NAMESPACE
