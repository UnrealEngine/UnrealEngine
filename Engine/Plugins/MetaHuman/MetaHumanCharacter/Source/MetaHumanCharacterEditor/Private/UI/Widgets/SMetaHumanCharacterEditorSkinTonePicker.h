// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

struct FSlateBrush;
class UTexture2D;

DECLARE_DELEGATE_TwoParams(FOnSkinUVSettingChanged, const FVector2f& InUV, bool bInIsDragging);
DECLARE_DELEGATE_TwoParams(FOnSkinSettingChanged, float InValue, bool bInIsInteractive);

/**
 * Widget that displays the Skin Tone selection texture. It allows selecting a new
 * skin tone by dragging the mouse across the screen
 */
class SMetaHumanCharacterEditorSkinToneSwatch : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorSkinToneSwatch) {}

		/** The U attribute value. */
		SLATE_ATTRIBUTE(float, U)

		/** The V attribute value. */
		SLATE_ATTRIBUTE(float, V)

		/** Called when the UV value has changed. */
		SLATE_EVENT(FOnSkinUVSettingChanged, OnSkinUVChanged)

	SLATE_END_ARGS()

	/** Constructor of the widget. */
	void Construct(const FArguments& InArgs);

	//~Begin SCompoundWidget
	virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual int32 OnPaint(const FPaintArgs& InArgs,	const FGeometry& InAllottedGeometry, const FSlateRect& InWidgetClippingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
	//~End SCompoundWidget

	/** Gets the skin tone color, based on the given UV coordinates. */
	static FLinearColor GetSkinTone(float InU, float InV);

private:
	/** The delegate to execute when the UV value has changed. */
	FOnSkinUVSettingChanged OnSkinUVChangedDelegate;

	/** The texture drawn to get the skin tone color. */
	TStrongObjectPtr<UTexture2D> SkinTonePickerTexture;

	/** The brush drawn to be used as a color picker. */
	FSlateBrush SkinTonePickerBrush;

	/** The brush used to draw the cross hair showing which skin tone is currently selected */
	const FSlateBrush* CrosshairBrush = nullptr;

	// Slate attributes
	TAttribute<float> U;
	TAttribute<float> V;

	/** True if the user is selecting a color using the picker. */
	bool bIsSelecting = false;
};

/**
 * Custom slider class that displays a label and tracks
 * whether or not the user was dragging it
 */
class SMetaHumanCharacterEditorSkinSettingSlider : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorSkinSettingSlider) {}

		/** The text label of the slider. */
		SLATE_ARGUMENT(FText, Label)

		/** The value displayed by the slider. */
		SLATE_ATTRIBUTE(float, Value)

		/** Called when the skin setting has changed. */
		SLATE_EVENT(FOnSkinSettingChanged, OnSkinSettingChanged)

	SLATE_END_ARGS()

	/** Constructor of the widget. */
	void Construct(const FArguments& InArgs);

private:
	/** The delegate to execute when the skin setting has changed. */
	FOnSkinSettingChanged OnSettingChangedDelegate;

	/** The setting value attribute displayed by the slider. */
	TAttribute<float> SettingValueAttr;

	/** True if the slider is being dragged. */
	bool bIsDraggingSlider = false;
};

/**
 * Widget that displays a color block that when clicked creates
 * a pop-up window that allows the user to change skin tone
 * of the character being edited
 */
class SMetaHumanCharacterEditorSkinTonePicker : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorSkinTonePicker) {}

		/** The U attribute value. */
		SLATE_ATTRIBUTE(TOptional<float>, U)

		/** The V attribute value. */
		SLATE_ATTRIBUTE(TOptional<float>, V)

		/** Called when the UV value has changed. */
		SLATE_EVENT(FOnSkinUVSettingChanged, OnSkinUVChanged)

	SLATE_END_ARGS()

	/** Constructor of the widget. */
	void Construct(const FArguments& InArgs);

	/** Destructor. */
	virtual ~SMetaHumanCharacterEditorSkinTonePicker() override;

private:
	/** Gets the U attribute value. */
	float GetUValue() const;

	/** Gets the V attribute value. */
	float GetVValue() const;

	/** Called when the color block is clicked. */
	FReply OnSkinColorBlockClicked(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent);

	/** The delegate to execute when the UV value has changed. */
	FOnSkinUVSettingChanged OnSkinUVChangedDelegate;

	/** Reference to the Window opened by this widget. */
	TSharedPtr<SWindow> Window;

	// Slate attributes
	TAttribute<TOptional<float>> U;
	TAttribute<TOptional<float>> V;
};
