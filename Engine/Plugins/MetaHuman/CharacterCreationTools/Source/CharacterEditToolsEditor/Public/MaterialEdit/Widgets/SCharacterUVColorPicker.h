// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ImageCore.h"
#include "Misc/Optional.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

DECLARE_DELEGATE_TwoParams(FOnCharacterUVChanged, const FVector2f& InUV, bool bInIsDragging);
DECLARE_DELEGATE_RetVal_OneParam(FLinearColor, FOnSampleUVColor, const FVector2f& /*InUV*/);
DECLARE_DELEGATE_TwoParams(FOnUVColorSliceChanged, int32 /*InSlice*/, bool /*bInIsInteractive*/);
DECLARE_DELEGATE_RetVal_OneParam(double, FOnGetUVColorSliceValue, int32 /*InSlice*/);
DECLARE_DELEGATE_RetVal_OneParam(bool, FOnUVColorValueEntered, const FColor& /*InColor*/);

/** How SCharacterUVColorPicker shows its swatch. */
enum class ECharacterUVColorPickerDisplay : uint8
{
	/** A color block whose click opens the swatch and its sliders in a window. */
	Collapsed,
	/** The color block over the swatch and its sliders, in place; the swatch is the window's size, scaled down to fit. */
	Expanded,
};

/**
 * Widget that displays a texture used as a color swatch. It allows selecting
 * a UV within the swatch area.
 */
class SCharacterUVColorSwatch : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCharacterUVColorSwatch)
		: _ColorPickerTexture(nullptr)
		, _SwatchSize(256.0f, 128.0f)
		, _bVIsUp(false)
	{}

		// The UV attribute used to get the current UV value to display
		SLATE_ATTRIBUTE(FVector2f, UV)

		// The texture to use as the color swatch
		SLATE_ARGUMENT(class UTexture2D*, ColorPickerTexture)

		// Optional: the image to draw instead of ColorPickerTexture, for swatches that change (e.g. one per slice)
		SLATE_ATTRIBUTE(const FSlateBrush*, SwatchImage)

		// The desired size of the swatch
		SLATE_ARGUMENT(FVector2f, SwatchSize)

		// Whether V grows upward (V = 0 at the bottom edge) rather than downward like texture coordinates
		SLATE_ARGUMENT(bool, bVIsUp)

		// Called when the UV in the swatch changes
		SLATE_EVENT(FOnCharacterUVChanged, OnUVChanged);

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	//~Begin SCompoundWidget overrides
	virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;
	virtual int32 OnPaint(const FPaintArgs& InArgs,
						  const FGeometry& InAllottedGeometry,
						  const FSlateRect& InWidgetClippingRect,
						  FSlateWindowElementList& OutDrawElements,
						  int32 InLayerId,
						  const FWidgetStyle& InWidgetStyle,
						  bool bInParentEnabled) const override;
	//~End SCompoundWidget overrides


private:

	/** Converts between the caller's UV and the swatch's top-down UV; the same flip both ways. */
	FVector2f FlipUV(const FVector2f& InUV) const;

	// Slate Attributes
	TAttribute<FVector2f> UV;

	// Optional image drawn instead of ColorPickerBrush
	TAttribute<const FSlateBrush*> SwatchImage;

	// Whether the caller's V grows upward
	bool bVIsUp = false;

	// Delegate to execute when the UV changes in the swatch area
	FOnCharacterUVChanged OnUVChangedDelegate;

	// Brush drawn to be used as a color picker
	FSlateBrush ColorPickerBrush;

	// The texture used as the color swatch
	TStrongObjectPtr<class UTexture2D> ColorPickerTexture;

	// True if the user is selecting a color using the picker
	bool bIsDragging = false;

	/** The user whose press started the drag, whose pointer capture an interrupted drag releases. */
	int32 DragUserIndex = 0;

	// The accumulated cursor position in local (pixel) space while dragging. It is advanced by the
	// raw mouse delta and clamped back into the swatch bounds each move, so the selection "holds"
	// at the edge instead of running off the swatch (mirrors SColorWheel's LastWheelPosition).
	FVector2f LastSwatchPosition = FVector2f::ZeroVector;

	// The brush used to draw the cross hair showing which color is selected
	const FSlateBrush* CrosshairBrush = nullptr;
};

/**
 * Widget that selects a color from a texture (or the caller's swatches) by UV. Collapsed, it displays a color block that,
 * when clicked, creates a pop-up window with the swatch; expanded, it shows the swatch in place. It can show the color's
 * value as text (hex sRGB and R, G, B), which can be copied, and typed or pasted to move the picker to the nearest color
 * it holds. The U and V sliders under the swatch can be hidden, leaving the swatch to pick by.
 */
class SCharacterUVColorPicker : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SCharacterUVColorPicker)
		: _bUseSRGBInColorBlock(true)
		, _ColorPickerTexture(nullptr)
		, _bVIsUp(false)
		, _Display(ECharacterUVColorPickerDisplay::Collapsed)
		, _bShowValue(false)
		, _bShowUVSliders(true)
		, _ColorBlockMinWidth(0.0f)
		, _ColorBlockMaxWidth(0.0f)
	{}

		// The UV value currently displayed by the widget
		SLATE_ATTRIBUTE(FVector2f, UV)

		// The label of the color picker. Also used in the color swatch window title
		SLATE_ATTRIBUTE(FText, ColorPickerLabel)

		// Override for the U label in the picker window
		SLATE_ATTRIBUTE(FText, ULabelOverride)

		// Override for the V label in the picker window
		SLATE_ATTRIBUTE(FText, VLabelOverride)

		// Whether or not to use sRGB in the color block
		SLATE_ARGUMENT(bool, bUseSRGBInColorBlock)

		// The texture to use in the color swatch
		SLATE_ARGUMENT(class UTexture2D*, ColorPickerTexture)

		// Delegate called when the UV changes
		SLATE_EVENT(FOnCharacterUVChanged, OnUVChanged)

		// The arguments below let a caller back the picker with its own swatches and colors instead of a texture,
		// as texture synthesis does: its swatches are rendered per slice and have no source image to sample.

		// Optional: the color at a UV, used instead of sampling ColorPickerTexture
		SLATE_EVENT(FOnSampleUVColor, OnSampleColor)

		// Optional: the swatch image, used instead of ColorPickerTexture
		SLATE_ATTRIBUTE(const FSlateBrush*, SwatchImage)

		// Whether V grows upward in UV (the marker is drawn at 1 - V from the top)
		SLATE_ARGUMENT(bool, bVIsUp)

		// Optional: a third axis cut into slices, each with its own swatch. A slice slider is shown when NumSlices > 1
		SLATE_ATTRIBUTE(int32, Slice)
		SLATE_ATTRIBUTE(int32, NumSlices)
		SLATE_ATTRIBUTE(FText, SliceLabel)
		SLATE_EVENT(FOnUVColorSliceChanged, OnSliceChanged)

		// Optional: the value the slice slider shows for a slice (e.g. a tint); unbound shows the slice index
		SLATE_EVENT(FOnGetUVColorSliceValue, OnGetSliceValue)

		// Whether the swatch and sliders are shown in place or in a window opened from the color block
		SLATE_ATTRIBUTE(ECharacterUVColorPickerDisplay, Display)

		// Whether the color's value is shown beside the color block
		SLATE_ATTRIBUTE(bool, bShowValue)

		// Whether the U and V sliders are shown under the swatch, in place or in the window; the slice slider is not affected
		SLATE_ATTRIBUTE(bool, bShowUVSliders)

		// Optional: moves the picker to a color typed or pasted as its value (e.g. to the nearest color of the caller's
		// swatches) and returns whether it could. Unbound, the picker moves to the texture's nearest texel.
		SLATE_EVENT(FOnUVColorValueEntered, OnColorValueEntered)

		// The width range of the collapsed color block; 0 leaves that end open
		SLATE_ARGUMENT(float, ColorBlockMinWidth)
		SLATE_ARGUMENT(float, ColorBlockMaxWidth)

		// Optional: the size of the swatch; unset fills the window's width at the texture's aspect
		SLATE_ARGUMENT(TOptional<FVector2f>, SwatchSize)

	SLATE_END_ARGS()

	// Exported because the vtable emitted where the widget is constructed references it.
	UE_API virtual ~SCharacterUVColorPicker() override;

	UE_API void Construct(const FArguments& InArgs);

	/**
	 * Opens the picker window as a click on the color block does, replacing one already open. When the picker is not in
	 * a window (drawn offscreen), the window is made but not shown, so its content can still be drawn.
	 */
	UE_API void OpenPickerWindow();

	/** The picker window opened last, or null; it may have been closed since. */
	UE_API TSharedPtr<class SWindow> GetPickerWindow() const;

	UE_API ECharacterUVColorPickerDisplay GetDisplay() const;

	UE_API bool IsValueShown() const;

	UE_API bool AreUVSlidersShown() const;

	/** The swatch shown in place, which the picker has while it is expanded; null while collapsed. */
	UE_API TSharedPtr<SCharacterUVColorSwatch> GetInlineSwatch() const;

	/** The color shown, as the color block draws it: encoded sRGB unless the block is linear, alpha 255. */
	UE_API FColor GetColorValue() const;

	/** The shown color as text: hex RRGGBBAA as the engine color picker's Hex sRGB shows it, and R, G, B from 0 to 255. */
	UE_API FText GetHexText() const;
	UE_API FText GetRGBText() const;

	/**
	 * Moves the picker to InColor or, when it holds no such color, to the nearest one it holds, in one committed change.
	 * Returns false when nothing was changed (e.g. no swatch data to search).
	 */
	UE_API bool SetColorValue(const FColor& InColor);

	/** Copies the hex text of the shown color to the clipboard. */
	UE_API void CopyColorValue() const;

	/** Reads InText as a color (ParseColorValue) and moves the picker to it (SetColorValue). */
	UE_API bool PasteColorValue(const FString& InText);

	/** Reads the clipboard as PasteColorValue does. */
	UE_API bool PasteColorValueFromClipboard();

	/**
	 * Reads a color value as the engine writes and copies colors: hex RGB, RRGGBB or RRGGBBAA with or without '#' (the
	 * color picker's Hex sRGB), R, G, B from 0 to 255 separated by commas or spaces, a copied FColor property
	 * ("(R=..,G=..,B=..,A=..)") or a copied FLinearColor property, which is linear and so is encoded to sRGB. Alpha is
	 * dropped (255).
	 */
	static UE_API bool ParseColorValue(const FString& InText, FColor& OutColor);

	static UE_API FString FormatHex(const FColor& InColor);
	static UE_API FString FormatRGB(const FColor& InColor);

private:

	/** Called when the color block is clicked */
	FReply OnUVColorBlockClicked(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent);

	/** Samples the texture image data using the current UV values */
	FLinearColor SampleTexture() const;

	/** The swatch with its sliders, shown in the window or in place. */
	TSharedRef<SWidget> MakePickerContent(const FText& InULabel, const FText& InVLabel, bool bInPlace, TSharedPtr<SCharacterUVColorSwatch>* OutSwatch = nullptr);

	/** The color block showing the current color; clicking it opens the window when bInOpensWindow. */
	TSharedRef<SWidget> MakeColorBlock(bool bInOpensWindow);

	/** The hex and R, G, B text boxes, shown when bShowValue is. */
	TSharedRef<SWidget> MakeValueBoxes();

	void HandleValueCommitted(const FText& InText, ETextCommit::Type InCommitType, bool bInHex);

	/** The UV of the texel of the texture's source image nearest InColor as the color block draws it; unset without one. */
	TOptional<FVector2f> FindNearestTexel(const FColor& InColor) const;

	/** The widget switcher's index of the content of the current display. */
	int32 GetDisplayIndex() const;

	/** Makes HexText and RGBText of the shown color when it changed. */
	void UpdateValueTexts() const;

private:

	// The window to display the color picker
	TSharedPtr<class SWindow> Window;

	// Delegate called when the UV changes from the sliders
	FOnCharacterUVChanged OnUVChangedDelegate;

	// Label to use for the color block and the color picker window
	TAttribute<FText> ColorPickerLabel;

	// Overrides for the UV labels displayed in the color picker window
	TAttribute<FText> ULabelOverride;
	TAttribute<FText> VLabelOverride;

	// Get the current UV value
	TAttribute<FVector2f> UV;

	// Color picker texture to be used in the color swatch window
	TStrongObjectPtr<class UTexture2D> ColorPickerTexture;

	// Image data to be sampled by the color block
	FImage TextureImageData;

	// Optional overrides of the texture: the color at a UV and the swatch image
	FOnSampleUVColor OnSampleColorDelegate;
	TAttribute<const FSlateBrush*> SwatchImage;
	bool bVIsUp = false;
	bool bUseSRGBInColorBlock = true;
	TOptional<FVector2f> SwatchSize;

	TAttribute<ECharacterUVColorPickerDisplay> Display;
	TAttribute<bool> bShowValue;
	TAttribute<bool> bShowUVSliders;
	FOnUVColorValueEntered OnColorValueEnteredDelegate;
	TSharedPtr<SCharacterUVColorSwatch> InlineSwatch;

	// The value texts of the color they were made for
	mutable TOptional<FColor> ValueTextsColor;
	mutable FText HexText;
	mutable FText RGBText;

	// Optional slice axis
	TAttribute<int32> Slice;
	TAttribute<int32> NumSlices;
	TAttribute<FText> SliceLabel;
	FOnUVColorSliceChanged OnSliceChangedDelegate;
	FOnGetUVColorSliceValue OnGetSliceValueDelegate;
};

#undef UE_API
