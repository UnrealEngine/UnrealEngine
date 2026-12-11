// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Attribute.h"
#include "Layout/SlateRect.h"
#include "Layout/Geometry.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Rendering/RenderingCommon.h"
#include "Curves/KeyHandle.h"
#include "Curves/RichCurve.h"
#include "Widgets/SCompoundWidget.h"

class FCurveOwnerInterface;
struct FLinearColorRamp;
class FPaintArgs;
class FSlateWindowElementList;
class SColorGradientEditorStopBar;
class SBorder;
struct FColorGradientEditorGeometrySolver;

struct FGradientStopMark
{
public:

	UNREALED_API FGradientStopMark();
	UNREALED_API FGradientStopMark( float InTime, FKeyHandle InRedKeyHandle, FKeyHandle InGreenKeyHandle, FKeyHandle InBlueKeyHandle, FKeyHandle InAlphaKeyHandle = FKeyHandle() );


	UNREALED_API bool operator==( const FGradientStopMark& Other ) const;
	UNREALED_API bool IsValid( FCurveOwnerInterface& CurveOwner );
	UNREALED_API bool IsValidAlphaMark( const TArray<FRichCurveEditInfo>& Curves ) const;
	UNREALED_API bool IsValidColorMark( const TArray<FRichCurveEditInfo>& Curves ) const;
	UNREALED_API FLinearColor GetColor( FCurveOwnerInterface& CurveOwner ) const;
	UNREALED_API float GetTime(FCurveOwnerInterface& CurveOwner) const;
	UNREALED_API void SetColor( const FLinearColor& InColor, FCurveOwnerInterface& CurveOwner );
	UNREALED_API void SetTime(float NewTime, FCurveOwnerInterface& CurveOwner);

public:
	float Time;
	FKeyHandle RedKeyHandle;
	FKeyHandle GreenKeyHandle;
	FKeyHandle BlueKeyHandle;
	FKeyHandle AlphaKeyHandle;

};

/**
 * Edits a color gradient: a color bar with a row of color stops above it and, optionally, a row of opacity stops below it,
 * plus an inspector row under the bar that always shows the selected stop's settings.
 *
 * Stops that would overlap the selected stop slide sideways so every stop stays visible and clickable; their real times never change.
 */
class SColorGradientEditor : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS( SColorGradientEditor )
		: _ViewMinInput(0.0f)
		, _ViewMaxInput(0.0f)
		, _IsEditingEnabled( true )
		, _ClampStopsToViewRange( false )
		, _WithAlphaChannel( true )
		, _DrawColorAndAlphaSeparate( true )
	{}
		SLATE_ATTRIBUTE( float, ViewMinInput )
		SLATE_ATTRIBUTE( float, ViewMaxInput )
		SLATE_ATTRIBUTE( bool, IsEditingEnabled )
		SLATE_ATTRIBUTE(bool, HideStops)
		SLATE_ARGUMENT( bool, ClampStopsToViewRange )
		SLATE_ARGUMENT( bool, WithAlphaChannel )
		SLATE_ARGUMENT(bool, DrawColorAndAlphaSeparate )
		SLATE_ATTRIBUTE(TOptional<FVector2D>, DesiredSizeOverride)
		/** Id of the built-in preset (see Curves/ColorRampPresets.h) that "Reset to default" in the presets menu applies. Leave unset to hide that entry. */
		SLATE_ARGUMENT(FName, DefaultPreset)
	SLATE_END_ARGS()

	UNREALED_API SColorGradientEditor();
	UNREALED_API virtual ~SColorGradientEditor();

	UNREALED_API void Construct( const FArguments& InArgs );

	/** SWidget Interface */
	UNREALED_API virtual void Tick( const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime ) override;

	/**
	 * Sets the curve that is being edited by this editor
	 *
	 * @param InCurveOwner Interface to the curves to edit
	 */
	UNREALED_API void SetCurveOwner( FCurveOwnerInterface* InCurveOwner );

	/** Width of a stop handle. The gradient is drawn inset by half of this on each side, so handles at the ends stay inside the widget. */
	static UNREALED_API float GetStopHandleWidth();

private:
	friend class SColorGradientEditorStopBar;

	/** Everything needed to draw and hit-test one stop marker. Built fresh from the curves whenever it is needed. */
	struct FStopVisual
	{
		FGradientStopMark Mark;
		bool bIsAlpha = false;
		/** The stop's position along the color bar (its true time), in bar-local units */
		double X = 0.0;
		/** How far the marker is drawn from X so it doesn't hide other stops */
		double Dx = 0.0;
		/** Draw and hit-test order. Higher is on top. */
		int32 Z = 0;
		bool bSelected = false;
		bool bHovered = false;
		FLinearColor Color = FLinearColor::White;
	};

	/** What the inspector row shows about the selected stop. */
	struct FSelectedStopInfo
	{
		bool bValid = false;
		bool bIsAlpha = false;
		/** 1-based position of the stop within its row, in time order */
		int32 PositionInRow = 0;
		int32 RowCount = 0;
		float Time = 0.0f;
		FLinearColor Color = FLinearColor::White;
	};

	// Stop bar (the area with the color bar and stop markers). The bar widget forwards its events here.
	int32 PaintStopBar( const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const;
	FReply OnStopBarMouseButtonDown( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent );
	FReply OnStopBarMouseButtonDoubleClick( const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent );
	FReply OnStopBarMouseMove( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent );
	FReply OnStopBarMouseButtonUp( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent );
	FReply OnStopBarKeyDown( const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent );
	void OnStopBarMouseLeave( const FPointerEvent& MouseEvent );
	void OnStopBarMouseCaptureLost();
	FVector2D ComputeStopBarDesiredSize() const;

	/** Builds the inspector row shown under the stop bar */
	TSharedRef<SWidget> MakeInspectorRow();

	/** Fills OutVisuals with every visible stop and where its marker is drawn, for a stop bar of the given size */
	void GetStopVisuals( const FVector2f& BarAreaSize, TArray<FStopVisual>& OutVisuals ) const;

	/** Information about the selected stop for the inspector row */
	FSelectedStopInfo GetSelectedStopInfo() const;

	/** All stops in display order: the color row in time order, then the opacity row in time order */
	void GetStopsInDisplayOrder( TArray<FGradientStopMark>& OutMarks ) const;

	/** Selects the stop Offset steps away from the selected one in display order, wrapping around */
	void StepSelection( int32 Offset );

	/** Selects the next stop at the selected stop's time, in the same row (click the selected stop again) */
	void CycleSelectionAtSameTime();

	/** Makes sure a stop is selected whenever any stop exists */
	void ValidateSelection();

	/** Selects the first stop in the given row, or the first stop at all if that row is empty */
	void SelectFirstStopInRow( bool bAlphaRow );

	/** True if the stop can be removed (each row keeps at least one stop) */
	bool CanDeleteStop( const FGradientStopMark& InMark ) const;

	/** Moves the selected stop by Delta in time (keyboard nudge) */
	void NudgeSelectedStop( float Delta );

	/** Time for a stop being dragged to MouseTime, after clamping and snapping */
	float GetSnappedDragTime( float MouseTime, bool bSnap ) const;

	/** Inspector callbacks */
	FText GetSelectedStopNameText() const;
	FText GetSelectedStopTimeText() const;
	FText GetSelectedStopOpacityText() const;
	FLinearColor GetSelectedStopDisplayColor() const;
	void OnInspectorTimeCommitted( const FText& NewText, ETextCommit::Type CommitType );
	void OnInspectorOpacityCommitted( const FText& NewText, ETextCommit::Type CommitType );
	FReply OnInspectorColorSwatchClicked( const FGeometry& SwatchGeometry, const FPointerEvent& MouseEvent );

	/** Parts of the inspector row that leave it when it's too narrow, in the order they leave. Labels and Name are simply hidden; the rest move into the overflow ("more") menu. */
	enum class EInspectorItem : uint8
	{
		/** The "Time" and "Color"/"Opacity" captions. The fields have tooltips, so these are simply hidden. */
		Labels,
		/** For example "Color 3/5". Only useful next to the stop's marker, so it's hidden rather than moved. */
		Name,
		Help,
		Snapping,
		Presets,
		Remove,
		Num
	};

	/** Measures the inspector row's items and decides which fit, keeping the ones that leave last */
	void UpdateInspectorOverflow();
	bool IsInspectorItemShown( EInspectorItem Item ) const { return bInspectorItemShown[(int32)Item]; }
	TSharedRef<SWidget> MakeInspectorOverflowMenu();
	TSharedRef<SWidget> MakeShortcutsGrid() const;
	TSharedRef<SWidget> MakeIncrementSnapBox();
	void SetIncrementSnapEnabled( bool bEnabled );

	/**
	 * Opens a context menu with options for how we display the gradient
	 *
	 * @param MouseEvent	The mouse event that raised this handler (containing the location and widget path of the click)
	 */
	void OpenGradientOptionsMenu(const FPointerEvent& MouseEvent);

	/** Builds the presets menu: reset to default, the built-in presets and the user's saved presets */
	TSharedRef<SWidget> MakePresetsMenu();

	/** Replaces the edited curves with Source's, in one undoable step. Opacity is only replaced when the widget has an opacity row. */
	void ApplyRamp( const FLinearColorRamp& Source, const FText& TransactionText );

	/** Copies the edited curves */
	void CopyCurrentRamp( FLinearColorRamp& OutRamp ) const;

	/**
	 * Opens a color picker to change the color of the selected stop
	 */
	void OpenGradientStopColorPicker();

	/**
	 * Called when the selected stop color changes from the color picker
	 *
	 * @param InNewColor	The new color
	 */
	void OnSelectedStopColorChanged( FLinearColor InNewColor );

	/**
	 * Called when canceling out of the color picker
	 *
	 * @param PreviousColor	The color before anything was changed
	 */
	void OnCancelSelectedStopColorChange( FLinearColor PreviousColor );

	/**
	 * Called right before a user begins using the slider to change the alpha value of a stop
	 */
	void OnBeginChangeAlphaValue();

	/**
	 * Called right after a user ends using the slider to change the alpha value of a stop
	 */
	void OnEndChangeAlphaValue( float NewValue );

	/**
	 * Called when the alpha value of a stop changes
	 */
	void OnAlphaValueChanged( float NewValue );

	/**
	 * Called when the alpha value of a stop changes by typing into the sliders text box
	 */
	void OnAlphaValueCommitted( float NewValue, ETextCommit::Type );

	/**
	 * Called to remove the selected gradient stop
	 */
	void OnRemoveSelectedGradientStop();

	/**
	 * Called when the gradient stop time is changed by typing into the text box
	 */
	void OnTimeValueCommited( float NewValue, ETextCommit::Type Type );

	/**
	 * Draws a single gradient stop marker
	 *
	 * @param Visual			The stop to draw and where
	 * @param BarAreaGeometry	The geometry of the stop bar
	 * @param DrawElements		List of draw elements to add to
	 * @param LayerId			The layer to start drawing on
	 * @param DrawEffects		Any draw effects to apply
	 * @param bShowFocus		True to show the keyboard focus cue on the selected marker
	 */
	void DrawGradientStopMark( const FStopVisual& Visual, const FGeometry& BarAreaGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffects, bool bShowFocus ) const;

	/**
	 * Gets the gradient stop (if any) at the given position, using where markers are drawn and their draw order
	 *
	 * @param MousePos		The screen space mouse position to check
	 * @param MyGeometry	The geometry of the stop bar
	 * @return				The stop mark at MousePos or invalid if none was found
	 */
	FGradientStopMark GetGradientStopAtPoint( const FVector2f& MousePos, const FGeometry& MyGeometry ) const;

	/**
	 * Get all gradient stop marks on the curve, each row in time order
	 */
	void GetGradientStopMarks( TArray<FGradientStopMark>& OutColorMarks, TArray<FGradientStopMark>& OutAlphaMarks ) const;

	/**
	 * Removes a gradient stop. Does nothing if it is the last stop in its row.
	 *
	 * @param InMark	The stop to remove
	 */
	void DeleteStop( const FGradientStopMark& InMark );

	/**
	 * Adds a gradient stop
	 *
	 * @param Position		The position to add the stop at
	 * @param MyGeometry	The geometry of the stop bar
	 * @param bColorStop	If true a color stop is added, otherwise an alpha stop is added
	 */
	FGradientStopMark AddStop( const FVector2f& Position, const FGeometry& MyGeometry, bool bColorStop, TOptional<FLinearColor> Color );

	/**
	 * Moves a gradient stop to a new time
	 *
	 * @param Mark		The gradient stop to move
	 * @param NewTime	The new time to move to
	 */
	void MoveStop( FGradientStopMark& Mark, float NewTime );

	bool ShouldHideStops() const;

	/** True if the selected stop is a valid stop on the current curves */
	bool HasValidSelection() const;

private:
	/** The currently selected stop */
	FGradientStopMark SelectedStop;
	/** The stop an open color picker, context menu or inspector edit applies to (the selection can change while a picker is open) */
	FGradientStopMark EditedStop;
	/** The stop under the mouse, for the hover cue */
	FGradientStopMark HoveredStop;
	/** interface to the curves being edited */
	FCurveOwnerInterface* CurveOwner;
	/** Current min input value that is visible */
	TAttribute<float> ViewMinInput;
	/** Current max input value that is visible */
	TAttribute<float> ViewMaxInput;
	/** Whether or not the gradient is editable or just viewed */
	TAttribute<bool> IsEditingEnabled;
	/** Whether or not to clamp the time value of stops to the view range. */
	bool bClampStopsToViewRange;
	/** Whether the widget has an opacity row */
	bool bWithAlphaChannel;
	/** Cached position where context menus should appear */
	FVector2f ContextMenuPosition;
	/** Whether or not the color gradient stop area is hovered */
	bool bColorAreaHovered;
	/** Whether or not the alpha gradient stop area is hovered */
	bool bAlphaAreaHovered;
	/** Current distance dragged since we captured the mouse */
	float DistanceDragged;
	/** True if an alpha value is being dragged */
	bool bDraggingAlphaValue;
	/** True if a gradient stop is being dragged */
	bool bDraggingStop;
	/** True if the left button went down on empty space in a stop row (no stop is dragged then) */
	bool bMouseDownOnEmptyRow;
	/** True if the left button went down on the stop that was already selected (a click there cycles through stops at the same time) */
	bool bMouseDownOnSelectedStop;
	/** True if the right button went down on a stop */
	bool bRightMouseDownOnStop;
	/** True while the stop bar has keyboard focus that came from keyboard navigation */
	bool bShowKeyboardFocus;
	/** Do we draw a gradient for color and alpha separate or combined? */
	bool bDrawColorAndAlphaSeparate;
	/** True to request hide stops (will only be fullfilled when IsEditingEnabled = false) */
	TAttribute<bool> bRequestHideStops;
	/** desired size override */
	TAttribute<TOptional<FVector2D>> DesiredSizeOverride;
	/** When true, dragged stops snap to multiples of IncrementSnapValue instead of to the ends and other stops. Saved in the editor's per-project settings and shared by all ramps. */
	bool bIncrementSnapEnabled;
	/** The increment dragged stops snap to when bIncrementSnapEnabled is on */
	float IncrementSnapValue;
	/** The built-in preset "Reset to default" applies, or none */
	FName DefaultPresetId;
	/** Which inspector row items fit, and whether the overflow menu button is needed for the rest */
	bool bInspectorItemShown[(int32)EInspectorItem::Num] = { true, true, true, true, true, true };
	bool bInspectorOverflowShown = false;
	/** The inspector row's widgets, measured to decide what fits */
	TArray<TSharedPtr<SWidget>> InspectorFixedWidgets;
	TArray<TSharedPtr<SWidget>> InspectorItemWidgets[(int32)EInspectorItem::Num];
	TSharedPtr<SWidget> InspectorOverflowButton;
	/** The inspector row's background, whose width is what the items have to fit in */
	TSharedPtr<SBorder> InspectorContent;

	/** The area with the color bar and the stop markers */
	TSharedPtr<SColorGradientEditorStopBar> StopBar;

	/** Solver for the geometry in this widget */
	TPimplPtr<FColorGradientEditorGeometrySolver> GeometrySolver;
};
