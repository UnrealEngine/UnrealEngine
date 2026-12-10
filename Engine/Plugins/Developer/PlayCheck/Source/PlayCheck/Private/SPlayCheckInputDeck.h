// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Layout/Margin.h"
#include "Layout/SlateRect.h"
#include "PlayCheckInputRecord.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"

// The Deck: one panel showing every input a player can trigger, discs for 2D axes, then sliders for triggers and other 1D
// axes, then a chip grid for Booleans filled column by column. Drawing only: the widget, its layout and
// its labels work from the controls, view state and settings they are handed, never from the input record, the drive
// manager or a capture, so the live display and the burn-in draw the same thing from the same inputs.

enum class EPlayCheckDeckWidget : uint8
{
	Disc,
	Slider,
	Chip,
};

// capture.InputDisplay.LabelStyle.
enum class EPlayCheckInputLabelStyle : uint8
{
	// A key's short name (UE::PlayCheck::MakeKeyShortName), or an action's name with a leading IA_ dropped and underscores
	// as spaces, its case kept.
	Name,
	// The input's raw name.
	Asset,
	// "Name (raw)", or the raw name alone when the two are equal.
	Both,
};

// capture.InputDisplay.Anchor: the corner or edge the panel sits against.
enum class EPlayCheckDeckAnchor : uint8
{
	TopLeft,
	Top,
	TopRight,
	Left,
	Right,
	BottomLeft,
	Bottom,
	BottomRight,
};

// One control the Deck draws.
struct FPlayCheckDeckControl
{
	FString InputName;
	FString Label;
	EPlayCheckInputValueType ValueType = EPlayCheckInputValueType::Boolean;
	bool bTriggerAxis = false;

	// Orders controls within their display group.
	int32 DeclarationIndex = INDEX_NONE;

	bool operator==(const FPlayCheckDeckControl& Other) const = default;
};

// One control's state on the frame being drawn.
struct FPlayCheckDeckControlState
{
	// In the input's own value type: a Boolean or an Axis1D is X, an Axis2D X/Y; an Axis3D shows X/Y.
	FVector Value = FVector::ZeroVector;
	bool bHeld = false;

	// 1 on the frame that shows a change, 0 otherwise.
	float Strike = 0.0f;

	// The after-effect of the last change, fading from 1 to 0 over the frames that follow it.
	float AfterEffect = 0.0f;

	// The change happened on a frame that was not shown.
	bool bBetween = false;

	// The game did not register the input.
	bool bUnregistered = false;

	// The driving key or keys as UE::PlayCheck::MakeKeyCaption gives them; empty when no key drives the control.
	FString KeyCaption;
};

// Parallel to the controls the Deck was given.
struct FPlayCheckDeckViewState
{
	TArray<FPlayCheckDeckControlState> Controls;
};

// Every look setting, read from the capture.InputDisplay.* console variables. The defaults here are the variables'
// defaults.
struct FPlayCheckDeckSettings
{
	float Scale = 1.0f;
	bool bTestPattern = false;
	EPlayCheckInputLabelStyle LabelStyle = EPlayCheckInputLabelStyle::Name;
	EPlayCheckDeckAnchor Anchor = EPlayCheckDeckAnchor::BottomLeft;
	FVector2f Offset = FVector2f(24.0f, 24.0f);
	float MaxWidthFraction = 0.45f;
	float MaxHeightFraction = 0.4f;
	int32 ChipRows = 3;
	float MinChipWidth = 80.0f;
	float FontSize = 8.0f;
	float PanelOpacity = 0.58f;
	FLinearColor Accent = FLinearColor(FColor(255, 201, 74));

	// Every value clamped to its documented range.
	static FPlayCheckDeckSettings FromConsoleVariables();

	bool operator==(const FPlayCheckDeckSettings& Other) const = default;
};

struct FPlayCheckDeckPlacedControl
{
	// Index into the controls the layout was built from.
	int32 ControlIndex = INDEX_NONE;
	EPlayCheckDeckWidget Widget = EPlayCheckDeckWidget::Chip;

	// The control's whole slot in panel space, its caption included, origin at the panel's top-left.
	FSlateRect Rect;
};

// A line between two groups of controls, in panel space: vertical between groups side by side, horizontal above or below a
// chip grid stacked in a tier of its own.
struct FPlayCheckDeckSeparator
{
	FVector2f Start = FVector2f::ZeroVector;
	FVector2f End = FVector2f::ZeroVector;
};

struct FPlayCheckDeckLayout
{
	FVector2f Size = FVector2f::ZeroVector;

	// In display order.
	TArray<FPlayCheckDeckPlacedControl> Placed;

	TArray<FPlayCheckDeckSeparator> Separators;

	int32 ChipRows = 0;
	float ChipWidth = 0.0f;

	// The chip grid sits in a tier of its own, across the panel, rather than beside the discs and sliders.
	bool bChipsStacked = false;

	// The settings' scale the layout was built at, which the painter's line widths and fonts follow.
	float Scale = 1.0f;
};

struct FPlayCheckDeckAlignment
{
	EHorizontalAlignment Horizontal = HAlign_Left;
	EVerticalAlignment Vertical = VAlign_Bottom;
	FMargin Padding;
};

// What the Deck draws one placed control with that only its content changes, worked out once in SetContent.
struct FPlayCheckDeckPlacedPaint
{
	// The label as FitDeckLabels fitted it to its slot, distinct from every other placed label, and its width in the label
	// font.
	FString Label;
	float LabelWidth = 0.0f;

	// A disc's rings: at its radius, and just outside it for the strike and the after-effect.
	TArray<FVector2f> Ring;
	TArray<FVector2f> OuterRing;
};

namespace UE::PlayCheck
{
	// The one layout rule: controls ordered by GetInputDisplayGroup then DeclarationIndex, whatever order they
	// arrive in; discs for Axis2D and Axis3D, sliders for Axis1D (triggers first), chips for Booleans filled column by
	// column from the top of a grid of at least ChipRows rows. Chips narrow to keep the panel within MaxWidthFraction and
	// MaxHeightFraction of AvailableSize, but never below MinChipWidth: the grid gains rows instead, taking the first row
	// count that fits. The grid sits beside the discs and sliders, or, when that would spill further past the fractions, in
	// a tier of its own across the panel, farther from the anchored edge than the discs and sliders; when nothing fits, the
	// arrangement and row count that spill least. The panel grows away from the edges its anchor holds:
	// controls run from the right edge for a right anchor and from the left otherwise, and sit against the top for a top
	// anchor and the bottom otherwise, so appending a control to a group moves no control of that group or an earlier one
	// on screen, unless the grid has to change its chip width, its rows or its tier to fit.
	FPlayCheckDeckLayout BuildDeckLayout(TConstArrayView<FPlayCheckDeckControl> Controls, FVector2f AvailableSize, const FPlayCheckDeckSettings& Settings);

	// An input's label, from its own name: bKey for a driven key, which Name style gives its short name.
	FString MakeInputLabel(const FString& InputName, bool bKey, EPlayCheckInputLabelStyle Style);

	// A key's short name from its engine name: PlayCheck's own for gamepad buttons, sticks, triggers, extra mouse buttons,
	// the wheel, the mouse axes and the modifier keys (A, LT, LS X, D and an arrow, M4, Mouse X, LShift), else the engine's
	// short display name (W, F6, Space, LMB, Esc).
	FString MakeKeyShortName(const FString& KeyName);

	// The keys driving one control, in order, as one caption: short names deduplicated and joined with "+" ("W+D"), the two
	// axes of one pair as the pair's short name (MouseX and MouseY read "Mouse"). Empty for no keys.
	FString MakeKeyCaption(TConstArrayView<FString> KeyNames);

	// Folds one entry's state into the state of the control it is drawn on: held when any entry is held, the value of a
	// held game reading winning over an injected one in either order (the value the game combined), the larger strike and
	// after-effect, and between or unregistered when any entry is. bControlHoldsReading remembers whether Control.Value came
	// from a held reading; callers keep one per control, starting false. KeyCaption is left to the caller.
	void FoldDeckControlState(FPlayCheckDeckControlState& Control, bool& bControlHoldsReading, const FPlayCheckDeckControlState& InputState, bool bGameReading);

	// Every label fitted to its parallel MaxWidths entry, no two results alike. Identical labels are numbered ("Jump",
	// "Jump 2"); every label is then fitted (leading words, then trailing letters, give way to an ellipsis); labels whose
	// fits still collide keep their head and lose their end, then keep their head and their last word; anything still
	// alike is numbered. A number is never cut, and nothing is cut below one letter and an ellipsis, so a slot narrower
	// than that is overrun. Pure, so it is measured by whatever Measure is handed.
	TArray<FString> FitDeckLabels(TConstArrayView<FString> Labels, TConstArrayView<float> MaxWidths, TFunctionRef<float(const FString&)> Measure);

	// The panel's top-left corner in a frame of FrameSize: the rule the live overlay's alignment follows and the burn-in
	// reuses. Offset is kept from the anchored edges; an anchor centred on an axis ignores that axis's offset.
	FVector2f ComputeDeckOrigin(EPlayCheckDeckAnchor Anchor, FVector2f Offset, FVector2f PanelSize, FVector2f FrameSize);

	// The live overlay's alignment and padding for an anchor, which places the panel where ComputeDeckOrigin says.
	FPlayCheckDeckAlignment GetDeckAlignment(EPlayCheckDeckAnchor Anchor, FVector2f Offset);

	// top-left, top, top-right, left, right, bottom-left, bottom or bottom-right, any case. False for anything else.
	bool ParseDeckAnchor(const FString& Text, EPlayCheckDeckAnchor& OutAnchor);

	// name (role is accepted as name), asset or both, any case. False for anything else.
	bool ParseInputLabelStyle(const FString& Text, EPlayCheckInputLabelStyle& OutStyle);
}

// The Deck widget. ComputeDesiredSize is the layout's size; OnPaint draws from the layout, the controls, the view state and
// the settings only. Volatile, since the view state changes every frame a control is lit.
class SPlayCheckInputDeck : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPlayCheckInputDeck) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Replaces what is drawn, fitting and measuring every label once; the view state goes back to every control idle.
	void SetContent(const FPlayCheckDeckLayout& InLayout, TConstArrayView<FPlayCheckDeckControl> InControls, const FPlayCheckDeckSettings& InSettings);

	// One state per control SetContent was given.
	void SetViewState(const FPlayCheckDeckViewState& InViewState);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	FPlayCheckDeckLayout Layout;
	TArray<FPlayCheckDeckControl> Controls;
	FPlayCheckDeckSettings Settings;
	FPlayCheckDeckViewState ViewState;

	// Parallel to Layout.Placed; empty for the test pattern, which draws no text.
	TArray<FPlayCheckDeckPlacedPaint> PlacedPaint;
	FSlateFontInfo LabelFont;
	FSlateFontInfo ValueFont;
	float LabelLineHeight = 0.0f;
};
