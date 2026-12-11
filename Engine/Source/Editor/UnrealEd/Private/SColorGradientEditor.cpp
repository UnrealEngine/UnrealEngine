// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SColorGradientEditor.h"
#include "ColorGradientEditorSettings.h"
#include "ColorGradientStopLayout.h"
#include "Fonts/SlateFontInfo.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Layout/WidgetPath.h"
#include "Framework/Application/MenuStack.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Textures/SlateIcon.h"
#include "Framework/Commands/UIAction.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Styling/CoreStyle.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Editor.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Colors/SColorPicker.h"
#include "SCurveEditor.h"
#include "ScopedTransaction.h"
#include "Misc/Optional.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Curves/ColorRampPresets.h"
#include "Curves/LinearColorRamp.h"

#define LOCTEXT_NAMESPACE "SColorGradientEditor"

/**
 * Layout of the stop bar, in widget-local Slate units. Values come from the design prototype.
 *
 *   color row      markers point down at the bar
 *   color bar
 *   opacity strip  (only with an alpha channel) the opacity gradient in grey
 *   opacity row    (only with an alpha channel) markers point up at the strip
 */
struct FColorGradientEditorGeometrySolver
{
	/** Constructs the solver with or without expecting an alpha channel */
	FColorGradientEditorGeometrySolver(const bool bInWithAlphaChannel)
		: bWithAlphaChannel(bInWithAlphaChannel)
	{}

	/** The bar is inset by half of this on each side, so markers at the ends stay inside the widget. Also used by SCurveEditor to line up times. */
	static constexpr float HandleWidth = 13.0f;

	static constexpr float ColorRowHeight = 22.0f;
	static constexpr float BarHeight = 30.0f;
	static constexpr float StripGap = 3.0f;
	static constexpr float StripHeight = 6.0f;
	static constexpr float AlphaRowHeight = 25.0f;
	static constexpr float BottomPaddingWithoutAlpha = 4.0f;
	static constexpr float DefaultDesiredWidth = 1000.0f;
	/** Height of the widget when stops are hidden (unchanged from before the redesign) */
	static constexpr float HiddenStopsDesiredHeight = 75.0f;

	static constexpr float InspectorHeight = 34.0f;
	/** Space between the inspector row's items, and at its ends */
	static constexpr float InspectorItemSpacing = 6.0f;
	static constexpr float InspectorSidePadding = 8.0f;

	/** Marker sizes. Width is across the bar, height is away from it. */
	static constexpr float MarkerWidth = 8.0f;
	static constexpr float MarkerHeight = 11.0f;
	static constexpr float HoveredMarkerWidth = 10.0f;
	static constexpr float HoveredMarkerHeight = 13.0f;
	static constexpr float SelectedMarkerWidth = 14.0f;
	static constexpr float SelectedMarkerHeight = 17.0f;
	static constexpr float SelectedHaloSize = 3.0f;

	/** Movement in Slate units before a press on a stop becomes a drag */
	static constexpr float DragThreshold = 3.0f;
	/** Movement before a right click no longer opens a menu */
	static constexpr float RightClickThreshold = 5.0f;
	/** While dragging, a stop snaps to 0, 1 and the other stops in its row within this fraction of the visible time range */
	static constexpr float SnapFraction = 0.012f;
	/** Keyboard nudge, and with Shift held */
	static constexpr float NudgeAmount = 0.01f;
	static constexpr float LargeNudgeAmount = 0.1f;

	float GetInset() const { return HandleWidth * 0.5f; }
	bool HasAlphaRow() const { return bWithAlphaChannel; }

	float GetStripTop() const { return ColorRowHeight + BarHeight + StripGap; }
	float GetStripBottom() const { return GetStripTop() + StripHeight; }

	float GetDesiredHeight() const
	{
		return bWithAlphaChannel
			? GetStripBottom() + AlphaRowHeight
			: ColorRowHeight + BarHeight + BottomPaddingWithoutAlpha;
	}

	/** The color bar */
	FSlateRect GetBarRect(const FVector2f& Size, bool bHideStops) const
	{
		if (bHideStops)
		{
			return FSlateRect(0.0f, 0.0f, Size.X, Size.Y);
		}
		const float Inset = GetInset();
		return FSlateRect(Inset, ColorRowHeight, FMath::Max(Size.X - Inset, Inset), ColorRowHeight + BarHeight);
	}

	/** The thin opacity strip under the bar */
	TOptional<FSlateRect> GetStripRect(const FVector2f& Size, bool bHideStops) const
	{
		if (!bWithAlphaChannel || bHideStops)
		{
			return TOptional<FSlateRect>();
		}
		const float Inset = GetInset();
		return FSlateRect(Inset, GetStripTop(), FMath::Max(Size.X - Inset, Inset), GetStripBottom());
	}

	/** Where color stops are clicked and added */
	FSlateRect GetColorRowRect(const FVector2f& Size) const
	{
		return FSlateRect(0.0f, 0.0f, Size.X, ColorRowHeight);
	}

	/** Where opacity stops are clicked and added */
	TOptional<FSlateRect> GetAlphaRowRect(const FVector2f& Size) const
	{
		if (!bWithAlphaChannel)
		{
			return TOptional<FSlateRect>();
		}
		return FSlateRect(0.0f, GetStripBottom(), Size.X, FMath::Max(Size.Y, GetStripBottom()));
	}

	/** The time scale along the bar. Local X 0 is the bar's left edge. */
	FTrackScaleInfo GetTimeScale(const FVector2f& Size, bool bHideStops, float ViewMinInput, float ViewMaxInput) const
	{
		const FSlateRect BarRect = GetBarRect(Size, bHideStops);
		return FTrackScaleInfo(ViewMinInput, ViewMaxInput, 0.0f, 1.0f, BarRect.GetSize2f());
	}

	float GetTimeForLocalX(const FVector2f& Size, bool bHideStops, float ViewMinInput, float ViewMaxInput, float LocalX) const
	{
		const FSlateRect BarRect = GetBarRect(Size, bHideStops);
		return GetTimeScale(Size, bHideStops, ViewMinInput, ViewMaxInput).LocalXToInput(LocalX - BarRect.Left);
	}

	float GetTimeForAbsolutePosition(const FGeometry& WidgetGeometry, float ViewMinInput, float ViewMaxInput, bool bHideStops, const FVector2f& AbsolutePosition) const
	{
		const FVector2f Size = FVector2f(WidgetGeometry.GetLocalSize());
		const FVector2f Local = FVector2f(WidgetGeometry.AbsoluteToLocal(AbsolutePosition));
		return GetTimeForLocalX(Size, bHideStops, ViewMinInput, ViewMaxInput, Local.X);
	}

private:
	const bool bWithAlphaChannel;
};

namespace UE::ColorGradientEditor::Private
{
	/**
	 * Draws a filled shield (a pentagon with a flat edge away from the bar and a point toward it) as a box plus a box turned 45 degrees.
	 *
	 * @param TopLeft		Top left of the shield's bounding box, in Geometry's local space
	 * @param Size			Size of the shield's bounding box
	 * @param bPointDown	True for a shield that points down (color row), false for one that points up (opacity row)
	 */
	static void DrawShield(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry, const FVector2f& TopLeft, const FVector2f& Size, bool bPointDown, const FLinearColor& Color, ESlateDrawEffect DrawEffects)
	{
		static const FSlateBrush* WhiteBrush = FAppStyle::GetBrush("WhiteBrush");

		if (Size.X <= 0.0f || Size.Y <= 0.0f)
		{
			return;
		}

		const float HalfWidth = Size.X * 0.5f;
		const float RectHeight = FMath::Max(Size.Y - HalfWidth, 0.0f);

		// The square's diagonal equals the shield width, so its side corners sit on the shield's sides and one corner is the tip.
		const float DiamondSide = HalfWidth * UE_SQRT_2;
		const FVector2f DiamondCenter = bPointDown
			? TopLeft + FVector2f(HalfWidth, Size.Y - HalfWidth)
			: TopLeft + FVector2f(HalfWidth, HalfWidth);
		const FVector2f RectTopLeft = bPointDown ? TopLeft : FVector2f(TopLeft.X, DiamondCenter.Y);

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId,
			Geometry.ToPaintGeometry(FVector2f(Size.X, RectHeight), FSlateLayoutTransform(RectTopLeft)),
			WhiteBrush,
			DrawEffects,
			Color);

		const FGeometry DiamondGeometry = Geometry.MakeChild(
			FVector2f(DiamondSide, DiamondSide),
			FSlateLayoutTransform(DiamondCenter - FVector2f(DiamondSide * 0.5f, DiamondSide * 0.5f)),
			FSlateRenderTransform(FQuat2f(UE_PI * 0.25f)),
			FVector2f(0.5f, 0.5f));

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId,
			DiamondGeometry.ToPaintGeometry(),
			WhiteBrush,
			DrawEffects,
			Color);
	}

	/** The color stored in a stop's keys (not the curve evaluated at its time, which is ambiguous when stops share a time). Alpha marks return grey. */
	static FLinearColor GetMarkKeyColor(const FGradientStopMark& Mark, const TArray<FRichCurveEditInfo>& Curves)
	{
		if (Mark.IsValidColorMark(Curves))
		{
			return FLinearColor(
				Curves[0].CurveToEdit->GetKeyValue(Mark.RedKeyHandle),
				Curves[1].CurveToEdit->GetKeyValue(Mark.GreenKeyHandle),
				Curves[2].CurveToEdit->GetKeyValue(Mark.BlueKeyHandle),
				1.0f);
		}
		if (Mark.IsValidAlphaMark(Curves))
		{
			const float Alpha = Curves[3].CurveToEdit->GetKeyValue(Mark.AlphaKeyHandle);
			return FLinearColor(Alpha, Alpha, Alpha, 1.0f);
		}
		return FLinearColor::White;
	}

	/** Stops whose times round to the same thousandth count as "at the same time" for the inspector and for click-to-cycle (as in the prototype) */
	static int64 GetSameTimeBucket(float Time)
	{
		return FMath::RoundToInt64(double(Time) * 1000.0);
	}

	static bool IsSameStop(const FGradientStopMark& A, const FGradientStopMark& B, bool bIsAlpha)
	{
		return bIsAlpha ? A.AlphaKeyHandle == B.AlphaKeyHandle : A.RedKeyHandle == B.RedKeyHandle;
	}

	static constexpr float MinIncrementSnapValue = 0.0001f;

	static void SaveIncrementSnapSettings(bool bEnabled, float Increment)
	{
		UColorGradientEditorSettings* Settings = GetMutableDefault<UColorGradientEditorSettings>();
		Settings->bIncrementSnapEnabled = bEnabled;
		Settings->IncrementSnapValue = Increment;
		Settings->SaveConfig();
	}
}

/** Small marker glyph shown in the inspector row */
class SColorGradientStopGlyph : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SColorGradientStopGlyph) {}
		SLATE_ATTRIBUTE(FLinearColor, Color)
		SLATE_ATTRIBUTE(bool, PointsUp)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Color = InArgs._Color;
		PointsUp = InArgs._PointsUp;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
		const FVector2f Size = FVector2f(GlyphWidth, GlyphHeight);
		const FVector2f TopLeft = (FVector2f(AllottedGeometry.GetLocalSize()) - Size) * 0.5f;
		const bool bPointDown = !PointsUp.Get(false);

		UE::ColorGradientEditor::Private::DrawShield(OutDrawElements, LayerId, AllottedGeometry, TopLeft, Size, bPointDown, FLinearColor::White, DrawEffects);
		UE::ColorGradientEditor::Private::DrawShield(OutDrawElements, LayerId + 1, AllottedGeometry, TopLeft + FVector2f(1.0f, 1.0f), Size - FVector2f(2.0f, 2.0f), bPointDown, Color.Get(FLinearColor::White), DrawEffects);
		return LayerId + 1;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(GlyphWidth, GlyphHeight);
	}

private:
	static constexpr float GlyphWidth = 11.0f;
	static constexpr float GlyphHeight = 14.0f;

	TAttribute<FLinearColor> Color;
	TAttribute<bool> PointsUp;
};

/** The area with the color bar and the stop markers. Forwards everything to its SColorGradientEditor, which owns the state. */
class SColorGradientEditorStopBar : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SColorGradientEditorStopBar) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, SColorGradientEditor* InOwner)
	{
		Owner = InOwner;
	}

	virtual bool SupportsKeyboardFocus() const override { return true; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		return Owner->PaintStopBar(AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, ShouldBeEnabled(bParentEnabled));
	}

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return Owner->OnStopBarMouseButtonDown(MyGeometry, MouseEvent); }
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return Owner->OnStopBarMouseButtonDoubleClick(MyGeometry, MouseEvent); }
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return Owner->OnStopBarMouseMove(MyGeometry, MouseEvent); }
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override { return Owner->OnStopBarMouseButtonUp(MyGeometry, MouseEvent); }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override { return Owner->OnStopBarKeyDown(MyGeometry, InKeyEvent); }
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override { Owner->OnStopBarMouseLeave(MouseEvent); }
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override { Owner->OnStopBarMouseCaptureLost(); }
	virtual FVector2D ComputeDesiredSize(float) const override { return Owner->ComputeStopBarDesiredSize(); }

	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override
	{
		Owner->bShowKeyboardFocus = InFocusEvent.GetCause() == EFocusCause::Navigation;
		return SLeafWidget::OnFocusReceived(MyGeometry, InFocusEvent);
	}

	virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override
	{
		Owner->bShowKeyboardFocus = false;
		SLeafWidget::OnFocusLost(InFocusEvent);
	}

	/** The selected marker shows keyboard focus itself, so don't draw a rectangle around the whole bar */
	virtual const FSlateBrush* GetFocusBrush() const override { return nullptr; }

private:
	/** Owns this widget, so it always outlives it */
	SColorGradientEditor* Owner = nullptr;
};

FGradientStopMark::FGradientStopMark()
	: Time(0.0f)
{}

FGradientStopMark::FGradientStopMark( float InTime, FKeyHandle InRedKeyHandle, FKeyHandle InGreenKeyHandle, FKeyHandle InBlueKeyHandle, FKeyHandle InAlphaKeyHandle )
	: Time( InTime )
	, RedKeyHandle( InRedKeyHandle )
	, GreenKeyHandle( InGreenKeyHandle )
	, BlueKeyHandle( InBlueKeyHandle )
	, AlphaKeyHandle( InAlphaKeyHandle )
{}

bool FGradientStopMark::operator==( const FGradientStopMark& Other ) const
{
	return Time == Other.Time &&
		( (RedKeyHandle == Other.RedKeyHandle && GreenKeyHandle == Other.GreenKeyHandle && BlueKeyHandle == Other.BlueKeyHandle ) ||
		( AlphaKeyHandle == Other.AlphaKeyHandle ) );
}

bool FGradientStopMark::IsValid( FCurveOwnerInterface& CurveOwner )
{
	TArray<FRichCurveEditInfo> Curves = CurveOwner.GetCurves();

	return IsValidColorMark( Curves ) || IsValidAlphaMark( Curves );
}

bool FGradientStopMark::IsValidAlphaMark( const TArray<FRichCurveEditInfo>& Curves ) const
{
	const FRealCurve* AlphaCurve = Curves[3].CurveToEdit;

	return AlphaCurve->IsKeyHandleValid( AlphaKeyHandle ) && AlphaCurve->GetKeyTime( AlphaKeyHandle ) == Time;
}

bool FGradientStopMark::IsValidColorMark( const TArray<FRichCurveEditInfo>& Curves ) const
{
	const FRealCurve* RedCurve = Curves[0].CurveToEdit;
	const FRealCurve* GreenCurve = Curves[1].CurveToEdit;
	const FRealCurve* BlueCurve = Curves[2].CurveToEdit;

	return	RedCurve->IsKeyHandleValid( RedKeyHandle ) && RedCurve->GetKeyTime( RedKeyHandle ) == Time &&
			GreenCurve->IsKeyHandleValid( GreenKeyHandle ) && GreenCurve->GetKeyTime( GreenKeyHandle ) == Time &&
			BlueCurve->IsKeyHandleValid( BlueKeyHandle ) && BlueCurve->GetKeyTime( BlueKeyHandle ) == Time;

}

FLinearColor FGradientStopMark::GetColor( FCurveOwnerInterface& CurveOwner ) const
{
	return CurveOwner.GetLinearColorValue(Time);
}

float FGradientStopMark::GetTime( FCurveOwnerInterface& CurveOwner ) const
{
	return Time;
}

void FGradientStopMark::SetColor( const FLinearColor& InColor, FCurveOwnerInterface& CurveOwner )
{
	TArray<FRichCurveEditInfo> Curves = CurveOwner.GetCurves();

	// Update the color component on each curve
	if( IsValidColorMark(Curves) )
	{
		FRealCurve* RedCurve = Curves[0].CurveToEdit;
		FRealCurve* GreenCurve = Curves[1].CurveToEdit;
		FRealCurve* BlueCurve = Curves[2].CurveToEdit;

		RedCurve->SetKeyValue( RedKeyHandle, InColor.R );
		GreenCurve->SetKeyValue( GreenKeyHandle, InColor.G );
		BlueCurve->SetKeyValue( BlueKeyHandle, InColor.B );
	}
	else if( IsValidAlphaMark(Curves) )
	{
		FRealCurve* AlphaCurve = Curves[3].CurveToEdit;

		AlphaCurve->SetKeyValue( AlphaKeyHandle, InColor.A );
	}
}

void FGradientStopMark::SetTime( float NewTime, FCurveOwnerInterface& CurveOwner )
{
	TArray<FRichCurveEditInfo> Curves = CurveOwner.GetCurves();

	// Update the time on each curve
	if( IsValidColorMark(Curves) )
	{
		FRealCurve* RedCurve = Curves[0].CurveToEdit;
		FRealCurve* GreenCurve = Curves[1].CurveToEdit;
		FRealCurve* BlueCurve = Curves[2].CurveToEdit;

		RedCurve->SetKeyTime( RedKeyHandle, NewTime );
		GreenCurve->SetKeyTime( GreenKeyHandle, NewTime );
		BlueCurve->SetKeyTime( BlueKeyHandle, NewTime );
	}
	else if( IsValidAlphaMark(Curves) )
	{
		FRealCurve* AlphaCurve = Curves[3].CurveToEdit;

		AlphaCurve->SetKeyTime( AlphaKeyHandle, NewTime );
	}

	Time = NewTime;
}

SColorGradientEditor::SColorGradientEditor()
	: CurveOwner(nullptr)
	, bClampStopsToViewRange(false)
	, bWithAlphaChannel(true)
	, ContextMenuPosition(FVector2f::ZeroVector)
	, bColorAreaHovered(false)
	, bAlphaAreaHovered(false)
	, DistanceDragged(0.0f)
	, bDraggingAlphaValue(false)
	, bDraggingStop(false)
	, bMouseDownOnEmptyRow(false)
	, bMouseDownOnSelectedStop(false)
	, bRightMouseDownOnStop(false)
	, bShowKeyboardFocus(false)
	, bDrawColorAndAlphaSeparate(true)
	, bIncrementSnapEnabled(false)
	, IncrementSnapValue(0.1f)
{}

SColorGradientEditor::~SColorGradientEditor() = default;

bool SColorGradientEditor::ShouldHideStops() const
{
	return (bRequestHideStops.Get() && !IsEditingEnabled.Get());
}

float SColorGradientEditor::GetStopHandleWidth()
{
	return FColorGradientEditorGeometrySolver::HandleWidth;
}

void SColorGradientEditor::Construct( const FArguments& InArgs )
{
	IsEditingEnabled = InArgs._IsEditingEnabled;
	CurveOwner = NULL;
	ViewMinInput = InArgs._ViewMinInput;
	ViewMaxInput = InArgs._ViewMaxInput;
	bClampStopsToViewRange = InArgs._ClampStopsToViewRange;
	bWithAlphaChannel = InArgs._WithAlphaChannel;
	bDraggingAlphaValue = false;
	bDrawColorAndAlphaSeparate = InArgs._WithAlphaChannel && InArgs._DrawColorAndAlphaSeparate;
	bDraggingStop = false;
	DistanceDragged = 0.0f;
	ContextMenuPosition = FVector2f::ZeroVector;
	DesiredSizeOverride = InArgs._DesiredSizeOverride;
	bRequestHideStops = InArgs._HideStops;
	DefaultPresetId = InArgs._DefaultPreset;
	checkf(DefaultPresetId.IsNone() || UE::ColorRampPresets::FindBuiltInPreset(DefaultPresetId) != nullptr, TEXT("SColorGradientEditor: DefaultPreset '%s' is not a built-in color ramp preset."), *DefaultPresetId.ToString());

	GeometrySolver = MakePimpl<FColorGradientEditorGeometrySolver>(InArgs._WithAlphaChannel);

	const UColorGradientEditorSettings* Settings = GetDefault<UColorGradientEditorSettings>();
	bIncrementSnapEnabled = Settings->bIncrementSnapEnabled;
	IncrementSnapValue = FMath::Max(Settings->IncrementSnapValue, UE::ColorGradientEditor::Private::MinIncrementSnapValue);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(StopBar, SColorGradientEditorStopBar, this)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeInspectorRow()
		]
	];
}

void SColorGradientEditor::Tick( const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime )
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	UpdateInspectorOverflow();

	// Keep a stop selected so the inspector always has something to show. Not while the mouse is pressed on the bar,
	// so a click on empty space can still add a stop, and not while a value is being dragged.
	const bool bBarBusy = StopBar.IsValid() && StopBar->HasMouseCapture();
	if (!bBarBusy && !bDraggingAlphaValue)
	{
		ValidateSelection();
	}
}

void SColorGradientEditor::SetCurveOwner( FCurveOwnerInterface* InCurveOwner )
{
	CurveOwner = InCurveOwner;
	SelectedStop = FGradientStopMark();
	HoveredStop = FGradientStopMark();
	ValidateSelection();
}

bool SColorGradientEditor::HasValidSelection() const
{
	if (!CurveOwner || CurveOwner->GetCurves().Num() != 4)
	{
		return false;
	}

	FGradientStopMark Selection = SelectedStop;
	return Selection.IsValid(*CurveOwner);
}

void SColorGradientEditor::ValidateSelection()
{
	if (!CurveOwner || !IsEditingEnabled.Get() || ShouldHideStops() || HasValidSelection())
	{
		return;
	}

	// The selected stop's keys may still exist with a new time (for example after an undo). Follow them if so.
	TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();
	if (Curves.Num() != 4)
	{
		return;
	}

	const FRealCurve* RedCurve = Curves[0].CurveToEdit;
	const FRealCurve* GreenCurve = Curves[1].CurveToEdit;
	const FRealCurve* BlueCurve = Curves[2].CurveToEdit;
	const FRealCurve* AlphaCurve = Curves[3].CurveToEdit;

	if (RedCurve->IsKeyHandleValid(SelectedStop.RedKeyHandle) && GreenCurve->IsKeyHandleValid(SelectedStop.GreenKeyHandle) && BlueCurve->IsKeyHandleValid(SelectedStop.BlueKeyHandle))
	{
		FGradientStopMark Candidate = SelectedStop;
		Candidate.Time = RedCurve->GetKeyTime(SelectedStop.RedKeyHandle);
		if (Candidate.IsValidColorMark(Curves))
		{
			SelectedStop = Candidate;
			return;
		}
	}
	else if (bWithAlphaChannel && AlphaCurve->IsKeyHandleValid(SelectedStop.AlphaKeyHandle))
	{
		FGradientStopMark Candidate = SelectedStop;
		Candidate.Time = AlphaCurve->GetKeyTime(SelectedStop.AlphaKeyHandle);
		if (Candidate.IsValidAlphaMark(Curves))
		{
			SelectedStop = Candidate;
			return;
		}
	}

	SelectFirstStopInRow(false);
}

void SColorGradientEditor::SelectFirstStopInRow( bool bAlphaRow )
{
	TArray<FGradientStopMark> ColorMarks;
	TArray<FGradientStopMark> AlphaMarks;
	GetGradientStopMarks(ColorMarks, AlphaMarks);

	const TArray<FGradientStopMark>& PreferredRow = bAlphaRow ? AlphaMarks : ColorMarks;
	const TArray<FGradientStopMark>& OtherRow = bAlphaRow ? ColorMarks : AlphaMarks;

	if (PreferredRow.Num() > 0)
	{
		SelectedStop = PreferredRow[0];
	}
	else if (OtherRow.Num() > 0)
	{
		SelectedStop = OtherRow[0];
	}
	else
	{
		SelectedStop = FGradientStopMark();
	}
}

void SColorGradientEditor::GetStopVisuals( const FVector2f& BarAreaSize, TArray<FStopVisual>& OutVisuals ) const
{
	OutVisuals.Reset();
	if (!CurveOwner)
	{
		return;
	}

	using namespace UE::ColorGradientEditor;

	TArray<FGradientStopMark> ColorMarks;
	TArray<FGradientStopMark> AlphaMarks;
	GetGradientStopMarks(ColorMarks, AlphaMarks);

	const bool bHideStops = ShouldHideStops();
	const FTrackScaleInfo ScaleInfo = GeometrySolver->GetTimeScale(BarAreaSize, bHideStops, ViewMinInput.Get(), ViewMaxInput.Get());
	const double BarWidth = GeometrySolver->GetBarRect(BarAreaSize, bHideStops).GetSize2f().X;
	const TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();
	const bool bShowSelection = IsEditingEnabled.Get() && HasValidSelection();

	auto AddVisuals = [&](const TArray<FGradientStopMark>& Marks, bool bIsAlpha)
	{
		for (const FGradientStopMark& Mark : Marks)
		{
			const double X = ScaleInfo.InputToLocalX(Mark.Time);

			// Don't show stops outside the visible time range
			if (X < -0.5 || X > BarWidth + 0.5)
			{
				continue;
			}

			FStopVisual& Visual = OutVisuals.AddDefaulted_GetRef();
			Visual.Mark = Mark;
			Visual.bIsAlpha = bIsAlpha;
			Visual.X = X;
			Visual.bSelected = bShowSelection && Mark == SelectedStop;
			Visual.bHovered = !Visual.bSelected && Mark == HoveredStop;
			Visual.Color = UE::ColorGradientEditor::Private::GetMarkKeyColor(Mark, Curves);
		}
	};
	AddVisuals(ColorMarks, false);
	if (GeometrySolver->HasAlphaRow())
	{
		AddVisuals(AlphaMarks, true);
	}

	// Lay the markers out so every stop stays visible and clickable
	TArray<FStopLayoutInput> LayoutInputs;
	LayoutInputs.Reserve(OutVisuals.Num());
	int32 SelectedIndex = INDEX_NONE;
	for (int32 Index = 0; Index < OutVisuals.Num(); ++Index)
	{
		LayoutInputs.Add({ OutVisuals[Index].bIsAlpha ? 1 : 0, OutVisuals[Index].X, Index });
		if (OutVisuals[Index].bSelected)
		{
			SelectedIndex = Index;
		}
	}

	const TArray<FStopLayoutResult> Layout = LayoutStopMarkers(LayoutInputs, SelectedIndex, BarWidth);
	for (int32 Index = 0; Index < OutVisuals.Num(); ++Index)
	{
		OutVisuals[Index].Dx = Layout[Index].Dx;
		OutVisuals[Index].Z = Layout[Index].Z;
	}
}

int32 SColorGradientEditor::PaintStopBar( const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bEnabled ) const
{
	if( !CurveOwner )
	{
		return LayerId;
	}

	const TSharedRef< FSlateFontMeasure > FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	static const FSlateBrush* WhiteBrush = FAppStyle::GetBrush("WhiteBrush");

	const bool bHideStops = ShouldHideStops();
	const ESlateDrawEffect DrawEffects = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	const FVector2f AreaSize = FVector2f(AllottedGeometry.GetLocalSize());

	const FSlateRect BarRect = GeometrySolver->GetBarRect(AreaSize, bHideStops);
	const TOptional<FSlateRect> StripRect = GeometrySolver->GetStripRect(AreaSize, bHideStops);
	const FGeometry BarGeometry = AllottedGeometry.MakeChild(BarRect.GetSize2f(), FSlateLayoutTransform(BarRect.GetTopLeft2f()));

	// Pixel to value input converter
	const FTrackScaleInfo ScaleInfo = GeometrySolver->GetTimeScale(AreaSize, bHideStops, ViewMinInput.Get(), ViewMaxInput.Get());

	// Faint highlight of the row under the mouse, where a click adds a stop
	if (!bHideStops && IsEditingEnabled.Get())
	{
		TOptional<FSlateRect> HoveredRow;
		if (bColorAreaHovered)
		{
			HoveredRow = GeometrySolver->GetColorRowRect(AreaSize);
		}
		else if (bAlphaAreaHovered)
		{
			HoveredRow = GeometrySolver->GetAlphaRowRect(AreaSize);
		}

		if (HoveredRow.IsSet())
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				AllottedGeometry.ToPaintGeometry(HoveredRow->GetSize2f(), FSlateLayoutTransform(HoveredRow->GetTopLeft2f())),
				WhiteBrush,
				DrawEffects,
				FLinearColor(.5f, .5f, .5f, .15f));
		}
	}
	++LayerId;

	// The start and end location in slate units of the area to draw
	const int32 Start = 0;
	const int32 Finish = FMath::TruncToInt( BarRect.GetSize2f().X );

	TArray<FSlateGradientStop> ColorStops;
	TArray<FSlateGradientStop> RGBStops;
	TArray<FSlateGradientStop> AlphaStops;

	// If no alpha keys are available, treat the curve as being completely opaque for drawing purposes
	const bool bHasAnyAlphaKeys = CurveOwner->HasAnyAlphaKeys();

	// If any transparency (A < 1) is found, we'll draw a checkerboard to visualize the color with alpha
	bool bHasTransparency = false;

	// Sample the curve every 2 units.  THe curve could be non-linear so sampling at each stop would display an incorrect gradient
	for (int32 CurrentStep = Start; CurrentStep < Finish; CurrentStep += 2)
	{
		// Figure out the time from the current screen unit
		const float Time = ScaleInfo.LocalXToInput(CurrentStep);

		// Sample the curve
		FLinearColor Color = CurveOwner->GetLinearColorValue(Time);
		if (!bHasAnyAlphaKeys)
		{
			// Only show alpha if there is at least one key.  For some curves, alpha may not be important
			Color.A = 1.0f;
		}
		else
		{
			bHasTransparency |= (Color.A < 1.0f);
		}

		ColorStops.Emplace(FVector2D(CurrentStep, 0.0f), Color);
		RGBStops.Emplace(FVector2D(CurrentStep, 0.0f), FLinearColor(Color.R, Color.G, Color.B));
		AlphaStops.Emplace(FVector2D(CurrentStep, 0.0f), FLinearColor(Color.A, Color.A, Color.A));
	}

	if (ColorStops.Num() > 0)
	{
		if (bHideStops)
		{
			// Stops hidden (a read-only preview): the gradient fills the whole widget, as before the redesign
			if (bDrawColorAndAlphaSeparate)
			{
				const FVector2f GradientLocalSize = BarRect.GetSize2f();
				const FGeometry ColorGradientAreaGeometry = BarGeometry.MakeChild(FVector2f(GradientLocalSize.X, GradientLocalSize.Y * 0.70f), FSlateLayoutTransform(FVector2f(0.0f, 0.0f)));
				const FGeometry AlphaGradientAreaGeometry = BarGeometry.MakeChild(FVector2f(GradientLocalSize.X, GradientLocalSize.Y * 0.30f), FSlateLayoutTransform(FVector2f(0.0f, GradientLocalSize.Y * 0.70f)));

				FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, ColorGradientAreaGeometry.ToPaintGeometry(), RGBStops, Orient_Vertical, DrawEffects);
				FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, AlphaGradientAreaGeometry.ToPaintGeometry(), AlphaStops, Orient_Vertical, DrawEffects);
			}
			else
			{
				if (bHasTransparency)
				{
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId, BarGeometry.ToPaintGeometry(), FAppStyle::GetBrush("Checkerboard"), DrawEffects);
				}
				FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, BarGeometry.ToPaintGeometry(), ColorStops, Orient_Vertical, DrawEffects);
			}
		}
		else
		{
			// A thin dark outline around the bar and the strip
			auto DrawOutline = [&](const FSlateRect& Rect)
			{
				FSlateDrawElement::MakeBox(
					OutDrawElements,
					LayerId,
					AllottedGeometry.ToPaintGeometry(Rect.GetSize2f() + FVector2f(2.0f, 2.0f), FSlateLayoutTransform(Rect.GetTopLeft2f() - FVector2f(1.0f, 1.0f))),
					WhiteBrush,
					DrawEffects,
					FLinearColor::Black);
			};

			DrawOutline(BarRect);
			if (StripRect.IsSet())
			{
				DrawOutline(StripRect.GetValue());
			}
			++LayerId;

			// The color bar. With a separate opacity strip it shows color only; otherwise it shows color with opacity over a checkerboard.
			if (bDrawColorAndAlphaSeparate)
			{
				FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, BarGeometry.ToPaintGeometry(), RGBStops, Orient_Vertical, DrawEffects);
			}
			else
			{
				if (bHasTransparency)
				{
					FSlateDrawElement::MakeBox(OutDrawElements, LayerId, BarGeometry.ToPaintGeometry(), FAppStyle::GetBrush("Checkerboard"), DrawEffects);
				}
				FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, BarGeometry.ToPaintGeometry(), ColorStops, Orient_Vertical, DrawEffects);
			}

			// The opacity strip, in grey
			if (StripRect.IsSet())
			{
				const FGeometry StripGeometry = AllottedGeometry.MakeChild(StripRect->GetSize2f(), FSlateLayoutTransform(StripRect->GetTopLeft2f()));
				FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, StripGeometry.ToPaintGeometry(), AlphaStops, Orient_Vertical, DrawEffects);
			}
		}
	}
	++LayerId;

	if (bHideStops)
	{
		return LayerId;
	}

	TArray<FStopVisual> Visuals;
	GetStopVisuals(AreaSize, Visuals);

	// Dashed guide line through the bar and the strip at the selected stop's true time
	for (const FStopVisual& Visual : Visuals)
	{
		if (!Visual.bSelected)
		{
			continue;
		}

		const float LineX = FMath::RoundToFloat((float)(BarRect.Left + Visual.X));
		const float LineTop = FColorGradientEditorGeometrySolver::ColorRowHeight - 1.0f;
		const float LineBottom = StripRect.IsSet() ? StripRect->Bottom + 2.0f : BarRect.Bottom + 1.0f;
		const FLinearColor LineColor(1.0f, 1.0f, 1.0f, 0.85f);
		constexpr float DashLength = 2.0f;
		constexpr float GapLength = 2.0f;

		for (float Y = LineTop; Y < LineBottom; Y += DashLength + GapLength)
		{
			const float Length = FMath::Min(DashLength, LineBottom - Y);
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				LayerId,
				AllottedGeometry.ToPaintGeometry(FVector2f(1.0f, Length), FSlateLayoutTransform(FVector2f(LineX, Y))),
				WhiteBrush,
				DrawEffects,
				LineColor);
		}
		break;
	}
	++LayerId;

	// Markers, lowest draw order first so the selected stop ends up on top
	TArray<int32> DrawOrder;
	DrawOrder.Reserve(Visuals.Num());
	for (int32 Index = 0; Index < Visuals.Num(); ++Index)
	{
		DrawOrder.Add(Index);
	}
	DrawOrder.StableSort([&Visuals](int32 A, int32 B) { return Visuals[A].Z < Visuals[B].Z; });

	const bool bShowFocus = bShowKeyboardFocus && StopBar.IsValid() && StopBar->HasKeyboardFocus();
	for (int32 Index : DrawOrder)
	{
		DrawGradientStopMark(Visuals[Index], AllottedGeometry, OutDrawElements, LayerId, DrawEffects, bShowFocus);
		LayerId += 3;
	}

	// Draw some hint messages about how to add stops if no stops exist
	if (Visuals.Num() == 0 && IsEditingEnabled.Get() == true)
	{
		static FString GradientColorMessage(LOCTEXT("ClickToAddColorStop", "Click in this area add color stops").ToString());
		static FString GradientAlphaMessage(LOCTEXT("ClickToAddAlphaStop", "Click in this area add opacity stops").ToString());
		const FSlateFontInfo HintFont = FCoreStyle::GetDefaultFontStyle("Regular", 8);

		auto DrawHint = [&](const FString& Message, const FSlateRect& Rect)
		{
			const FVector2f StringSize = FontMeasureService->Measure(Message, HintFont);
			const FVector2f Position(Rect.Left + (Rect.GetSize2f().X - (float)StringSize.X) * 0.5f, Rect.Top + (Rect.GetSize2f().Y - (float)StringSize.Y) * 0.5f);
			FSlateDrawElement::MakeText(
				OutDrawElements,
				LayerId,
				AllottedGeometry.ToPaintGeometry(FSlateLayoutTransform(Position)),
				Message,
				HintFont,
				DrawEffects,
				FLinearColor(.5f, .5f, .5f, .85f));
		};

		DrawHint(GradientColorMessage, GeometrySolver->GetColorRowRect(AreaSize));
		const TOptional<FSlateRect> AlphaRowRect = GeometrySolver->GetAlphaRowRect(AreaSize);
		if (AlphaRowRect.IsSet())
		{
			DrawHint(GradientAlphaMessage, AlphaRowRect.GetValue());
		}
		++LayerId;
	}

	return LayerId;
}

void SColorGradientEditor::DrawGradientStopMark( const FStopVisual& Visual, const FGeometry& BarAreaGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffects, bool bShowFocus ) const
{
	using FSolver = FColorGradientEditorGeometrySolver;

	const FVector2f Size = Visual.bSelected
		? FVector2f(FSolver::SelectedMarkerWidth, FSolver::SelectedMarkerHeight)
		: Visual.bHovered
			? FVector2f(FSolver::HoveredMarkerWidth, FSolver::HoveredMarkerHeight)
			: FVector2f(FSolver::MarkerWidth, FSolver::MarkerHeight);

	const float CenterX = GeometrySolver->GetInset() + (float)(Visual.X + Visual.Dx);
	// Color markers sit just above the bar and point down at it; opacity markers sit just under the strip and point up at it.
	const float Top = Visual.bIsAlpha
		? GeometrySolver->GetStripBottom() + 1.0f
		: FSolver::ColorRowHeight - 1.0f - Size.Y;
	const FVector2f TopLeft(CenterX - Size.X * 0.5f, Top);
	const bool bPointDown = !Visual.bIsAlpha;

	const FLinearColor AccentColor = FStyleColors::PrimaryHover.GetSpecifiedColor();

	// Selected: blue halo, white outline. Hovered: lighter outline. Otherwise a dark outline.
	if (Visual.bSelected)
	{
		const FVector2f Halo(FSolver::SelectedHaloSize, FSolver::SelectedHaloSize);
		UE::ColorGradientEditor::Private::DrawShield(OutDrawElements, LayerId, BarAreaGeometry, TopLeft - Halo, Size + Halo * 2.0f, bPointDown, AccentColor, DrawEffects);
	}

	const FLinearColor OutlineColor = Visual.bSelected
		? (bShowFocus ? AccentColor : FLinearColor::White)
		: Visual.bHovered
			? FLinearColor(1.0f, 1.0f, 1.0f, 0.8f)
			: FLinearColor(0.0f, 0.0f, 0.0f, 0.9f);
	UE::ColorGradientEditor::Private::DrawShield(OutDrawElements, LayerId + 1, BarAreaGeometry, TopLeft, Size, bPointDown, OutlineColor, DrawEffects);

	const float Inset = Visual.bSelected ? 2.0f : 1.0f;
	UE::ColorGradientEditor::Private::DrawShield(OutDrawElements, LayerId + 2, BarAreaGeometry, TopLeft + FVector2f(Inset, Inset), Size - FVector2f(Inset, Inset) * 2.0f, bPointDown, Visual.Color, DrawEffects);
}

FGradientStopMark SColorGradientEditor::GetGradientStopAtPoint( const FVector2f& MousePos, const FGeometry& MyGeometry ) const
{
	using FSolver = FColorGradientEditorGeometrySolver;

	const FVector2f AreaSize = FVector2f(MyGeometry.GetLocalSize());
	const FVector2f Local = FVector2f(MyGeometry.AbsoluteToLocal(MousePos));

	const bool bInColorRow = GeometrySolver->GetColorRowRect(AreaSize).ContainsPoint(Local);
	const TOptional<FSlateRect> AlphaRowRect = GeometrySolver->GetAlphaRowRect(AreaSize);
	const bool bInAlphaRow = AlphaRowRect.IsSet() && AlphaRowRect->ContainsPoint(Local);

	if (!bInColorRow && !bInAlphaRow)
	{
		return FGradientStopMark();
	}

	TArray<FStopVisual> Visuals;
	GetStopVisuals(AreaSize, Visuals);

	// Topmost marker first, the same order they are drawn in
	TArray<int32> HitOrder;
	for (int32 Index = 0; Index < Visuals.Num(); ++Index)
	{
		if (Visuals[Index].bIsAlpha == bInAlphaRow)
		{
			HitOrder.Add(Index);
		}
	}
	HitOrder.StableSort([&Visuals](int32 A, int32 B) { return Visuals[A].Z > Visuals[B].Z; });

	for (int32 Index : HitOrder)
	{
		const FStopVisual& Visual = Visuals[Index];
		const float Width = Visual.bSelected ? FSolver::SelectedMarkerWidth : Visual.bHovered ? FSolver::HoveredMarkerWidth : FSolver::MarkerWidth;
		const float CenterX = GeometrySolver->GetInset() + (float)(Visual.X + Visual.Dx);
		if (FMath::Abs(Local.X - CenterX) <= Width * 0.5f)
		{
			return Visual.Mark;
		}
	}

	return FGradientStopMark();
}

FReply SColorGradientEditor::OnStopBarMouseButtonDown( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	if( IsEditingEnabled.Get() == true && CurveOwner && !ShouldHideStops() )
	{
		// Move focus to the bar now, so a Time or Opacity value being typed in the inspector commits to the stop it was
		// typed for before this click changes the selection
		FSlateApplication::Get().SetUserFocus( MouseEvent.GetUserIndex(), StopBar, EFocusCause::Mouse );

		// Don't capture shift+click as the Curve Editor already handles this
		if( MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && !MouseEvent.IsShiftDown() )
		{
			// Select the stop under the mouse if any and capture the mouse to get detect dragging
			const FGradientStopMark StopUnderMouse = GetGradientStopAtPoint( MouseEvent.GetScreenSpacePosition(), MyGeometry );
			const bool bHitStop = StopUnderMouse.IsValidColorMark(CurveOwner->GetCurves()) || StopUnderMouse.IsValidAlphaMark(CurveOwner->GetCurves());

			bMouseDownOnSelectedStop = bHitStop && StopUnderMouse == SelectedStop;
			bMouseDownOnEmptyRow = !bHitStop;
			bDraggingStop = false;
			DistanceDragged = 0.0f;

			if (bHitStop)
			{
				SelectedStop = StopUnderMouse;
			}

			return FReply::Handled().CaptureMouse( StopBar.ToSharedRef() ).SetUserFocus( StopBar.ToSharedRef(), EFocusCause::Mouse );
		}
		else if( MouseEvent.GetEffectingButton() == EKeys::RightMouseButton )
		{
			FGradientStopMark PossibleSelectedStop = GetGradientStopAtPoint( MouseEvent.GetScreenSpacePosition(), MyGeometry );
			DistanceDragged = 0.0f;
			bRightMouseDownOnStop = PossibleSelectedStop.IsValid( *CurveOwner );
			if( bRightMouseDownOnStop )
			{
				// Only change selection on right click if something was selected
				SelectedStop = PossibleSelectedStop;

				return FReply::Handled().CaptureMouse( StopBar.ToSharedRef() );
			}

		}
	}

	return FReply::Unhandled();
}

FReply SColorGradientEditor::OnStopBarMouseButtonDoubleClick( const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent )
{
	if( IsEditingEnabled.Get() == true && CurveOwner && !ShouldHideStops() && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton )
	{
		// The release that follows must not count as a click on the selected stop
		bMouseDownOnSelectedStop = false;
		bMouseDownOnEmptyRow = false;

		// Double-clicking a stop opens its color picker (or opacity slider)
		FGradientStopMark StopUnderMouse = GetGradientStopAtPoint( InMouseEvent.GetScreenSpacePosition(), InMyGeometry );
		if( StopUnderMouse.IsValid( *CurveOwner ) )
		{
			SelectedStop = StopUnderMouse;
			ContextMenuPosition = InMouseEvent.GetScreenSpacePosition();
			OpenGradientStopColorPicker();
			return FReply::Handled();
		}

		// Double-clicking an empty row adds a stop. It takes a double-click so a stray click doesn't add one.
		const FVector2f AreaSize = FVector2f(InMyGeometry.GetLocalSize());
		const FVector2f Local = FVector2f(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
		const TOptional<FSlateRect> AlphaRowRect = GeometrySolver->GetAlphaRowRect(AreaSize);

		// Ctrl adds a white color stop or an opaque opacity stop; Alt adds a black color stop or a transparent opacity stop
		TOptional<FLinearColor> StopColor;
		if (InMouseEvent.IsControlDown())
		{
			StopColor = FLinearColor::White;
		}
		else if (InMouseEvent.IsAltDown())
		{
			StopColor = FLinearColor::Transparent;
		}

		if( GeometrySolver->GetColorRowRect(AreaSize).ContainsPoint(Local) )
		{
			const bool bColorStop = true;
			SelectedStop = AddStop( InMouseEvent.GetScreenSpacePosition(), InMyGeometry, bColorStop, StopColor );
			return FReply::Handled();
		}
		if( AlphaRowRect.IsSet() && AlphaRowRect->ContainsPoint(Local) )
		{
			const bool bColorStop = false;
			SelectedStop = AddStop( InMouseEvent.GetScreenSpacePosition(), InMyGeometry, bColorStop, StopColor );
			return FReply::Handled();
		}
	}

	return FReply::Unhandled();
}

FReply SColorGradientEditor::OnStopBarMouseMove( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	const FVector2f AreaSize = FVector2f(MyGeometry.GetLocalSize());
	const FVector2f Local = FVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	const TOptional<FSlateRect> AlphaRowRect = GeometrySolver->GetAlphaRowRect(AreaSize);

	bColorAreaHovered = GeometrySolver->GetColorRowRect(AreaSize).ContainsPoint(Local);
	bAlphaAreaHovered = !bColorAreaHovered && AlphaRowRect.IsSet() && AlphaRowRect->ContainsPoint(Local);

	const bool bHasCapture = StopBar.IsValid() && StopBar->HasMouseCapture();

	if (CurveOwner && !bHasCapture && IsEditingEnabled.Get() && !ShouldHideStops())
	{
		HoveredStop = GetGradientStopAtPoint(MouseEvent.GetScreenSpacePosition(), MyGeometry);
	}

	if( bHasCapture && IsEditingEnabled.Get() == true && CurveOwner )
	{
		DistanceDragged += FMath::Abs( MouseEvent.GetCursorDelta().X );

		if( MouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ) && !bMouseDownOnEmptyRow && HasValidSelection() )
		{
			if( !bDraggingStop )
			{
				if( DistanceDragged < FColorGradientEditorGeometrySolver::DragThreshold )
				{
					return FReply::Handled();
				}

				// Start a transaction, we just started dragging a stop
				bDraggingStop = true;
				HoveredStop = FGradientStopMark();
				GEditor->BeginTransaction( LOCTEXT("MoveGradientStop", "Move Gradient Stop") );
				CurveOwner->ModifyOwner();
			}

			// Move the stop to the mouse. Neighbors are laid out again on the next paint, so they slide aside while dragging.
			const float MouseTime = GeometrySolver->GetTimeForAbsolutePosition(
				MyGeometry,
				ViewMinInput.Get(),
				ViewMaxInput.Get(),
				ShouldHideStops(),
				MouseEvent.GetScreenSpacePosition());

			// Alt turns snapping off
			const bool bSnap = !MouseEvent.IsAltDown();
			MoveStop( SelectedStop, GetSnappedDragTime(MouseTime, bSnap) );

			return FReply::Handled();
		}
	}

	return FReply::Unhandled();
}

float SColorGradientEditor::GetSnappedDragTime( float MouseTime, bool bSnap ) const
{
	float Result = MouseTime;
	if (bClampStopsToViewRange)
	{
		Result = FMath::Clamp(Result, ViewMinInput.Get(), ViewMaxInput.Get());
	}

	if (!bSnap || !CurveOwner)
	{
		return Result;
	}

	// Increment snapping, when on, replaces snapping to the ends and to other stops: stops land on multiples of the increment
	if (bIncrementSnapEnabled && IncrementSnapValue > 0.0f)
	{
		Result = FMath::RoundToFloat(Result / IncrementSnapValue) * IncrementSnapValue;
		if (bClampStopsToViewRange)
		{
			Result = FMath::Clamp(Result, ViewMinInput.Get(), ViewMaxInput.Get());
		}
		return Result;
	}

	const float SnapDistance = FColorGradientEditorGeometrySolver::SnapFraction * FMath::Abs(ViewMaxInput.Get() - ViewMinInput.Get());

	// Snap to the ends of the ramp and to the other stops in the same row
	TArray<float, TInlineAllocator<32>> Candidates = { 0.0f, 1.0f };

	TArray<FGradientStopMark> ColorMarks;
	TArray<FGradientStopMark> AlphaMarks;
	GetGradientStopMarks(ColorMarks, AlphaMarks);

	const TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();
	const bool bSelectedIsAlpha = SelectedStop.IsValidAlphaMark(Curves);
	for (const FGradientStopMark& Mark : bSelectedIsAlpha ? AlphaMarks : ColorMarks)
	{
		if (!UE::ColorGradientEditor::Private::IsSameStop(Mark, SelectedStop, bSelectedIsAlpha))
		{
			Candidates.Add(Mark.Time);
		}
	}

	TOptional<float> Best;
	for (float Candidate : Candidates)
	{
		const float Distance = FMath::Abs(Result - Candidate);
		if (Distance < SnapDistance && (!Best.IsSet() || Distance < FMath::Abs(Result - Best.GetValue())))
		{
			Best = Candidate;
		}
	}

	if (Best.IsSet())
	{
		Result = Best.GetValue();
		if (bClampStopsToViewRange)
		{
			Result = FMath::Clamp(Result, ViewMinInput.Get(), ViewMaxInput.Get());
		}
	}

	return Result;
}

FReply SColorGradientEditor::OnStopBarMouseButtonUp( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	if( IsEditingEnabled.Get() == true && CurveOwner )
	{
		if( MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton )
		{
			const bool bWasDragging = bDraggingStop;
			if( bWasDragging )
			{
				// We stopped dragging
				GEditor->EndTransaction();
			}
			else if( DistanceDragged < FColorGradientEditorGeometrySolver::DragThreshold )
			{
				// A single click on an empty row does nothing: adding a stop takes a double-click
				if( bMouseDownOnSelectedStop )
				{
					// Clicking the selected stop again selects the next stop at the same time, to reach stops in a stack
					CycleSelectionAtSameTime();
				}
			}

			DistanceDragged = 0;
			bDraggingStop = false;
			bMouseDownOnEmptyRow = false;
			bMouseDownOnSelectedStop = false;

			if( bWasDragging )
			{
				// during interactive drag we called OnCurveChanged with EPropertyChangeType::Interactive
				//	now the drag is over, do OnCurveChanged with EPropertyChangeType::ValueSet
				CurveOwner->OnCurveChanged(CurveOwner->GetCurves());
			}
			return FReply::Handled().ReleaseMouseCapture();
		}
		else if( MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && !bDraggingStop)
		{
			// Didnt move the mouse too far, open a context menu
			if( DistanceDragged < FColorGradientEditorGeometrySolver::RightClickThreshold )
			{
				if (bRightMouseDownOnStop && HasValidSelection())
				{
					// Right-clicking a stop edits it: the color picker for a color stop, the opacity slider for an opacity stop
					ContextMenuPosition = MouseEvent.GetScreenSpacePosition();
					OpenGradientStopColorPicker();
				}
				else
				{
					const FVector2f AreaSize = FVector2f(MyGeometry.GetLocalSize());
					const FVector2f Local = FVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
					const FSlateRect BarRect = GeometrySolver->GetBarRect(AreaSize, ShouldHideStops());
					const TOptional<FSlateRect> StripRect = GeometrySolver->GetStripRect(AreaSize, ShouldHideStops());
					if (BarRect.ContainsPoint(Local) || (StripRect.IsSet() && StripRect->ContainsPoint(Local)))
					{
						OpenGradientOptionsMenu(MouseEvent);
					}
				}
			}

			bRightMouseDownOnStop = false;
			DistanceDragged = 0;
			return FReply::Handled().ReleaseMouseCapture();
		}
	}

	return FReply::Unhandled();
}

void SColorGradientEditor::OnStopBarMouseCaptureLost()
{
	if (bDraggingStop == true)
	{
		GEditor->EndTransaction();
		DistanceDragged = 0;
		bDraggingStop = false;
		if (CurveOwner)
		{
			CurveOwner->OnCurveChanged(CurveOwner->GetCurves());
		}
	}

	bMouseDownOnEmptyRow = false;
	bMouseDownOnSelectedStop = false;
}

FReply SColorGradientEditor::OnStopBarKeyDown( const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent )
{
	if ( IsEditingEnabled.Get() == true && CurveOwner && HasValidSelection() )
	{
		const FKey Key = InKeyEvent.GetKey();
		if ( Key == EKeys::Platform_Delete || Key == EKeys::Delete || Key == EKeys::BackSpace )
		{
			DeleteStop( SelectedStop );
			return FReply::Handled();
		}

		if ( Key == EKeys::Left || Key == EKeys::Right )
		{
			const float Amount = InKeyEvent.IsShiftDown() ? FColorGradientEditorGeometrySolver::LargeNudgeAmount : FColorGradientEditorGeometrySolver::NudgeAmount;
			NudgeSelectedStop( Key == EKeys::Left ? -Amount : Amount );
			return FReply::Handled();
		}
	}

	return FReply::Unhandled();
}

void SColorGradientEditor::OnStopBarMouseLeave(const FPointerEvent& MouseEvent)
{
	bColorAreaHovered = false;
	bAlphaAreaHovered = false;
	HoveredStop = FGradientStopMark();
}

FVector2D SColorGradientEditor::ComputeStopBarDesiredSize() const
{
	const TOptional<FVector2D> CurrentSizeOverride = DesiredSizeOverride.Get(TOptional<FVector2D>());
	if (CurrentSizeOverride.IsSet())
	{
		return CurrentSizeOverride.GetValue();
	}

	if (ShouldHideStops())
	{
		return FVector2D(FColorGradientEditorGeometrySolver::DefaultDesiredWidth, FColorGradientEditorGeometrySolver::HiddenStopsDesiredHeight);
	}

	return FVector2D(FColorGradientEditorGeometrySolver::DefaultDesiredWidth, GeometrySolver->GetDesiredHeight());
}

void SColorGradientEditor::NudgeSelectedStop( float Delta )
{
	float NewTime = SelectedStop.Time + Delta;
	if (bClampStopsToViewRange)
	{
		NewTime = FMath::Clamp(NewTime, ViewMinInput.Get(), ViewMaxInput.Get());
	}

	if (NewTime == SelectedStop.Time)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("MoveGradientStop", "Move Gradient Stop"));
	CurveOwner->ModifyOwner();
	SelectedStop.SetTime(NewTime, *CurveOwner);
	CurveOwner->OnCurveChanged(CurveOwner->GetCurves());
}

void SColorGradientEditor::GetStopsInDisplayOrder( TArray<FGradientStopMark>& OutMarks ) const
{
	TArray<FGradientStopMark> ColorMarks;
	TArray<FGradientStopMark> AlphaMarks;
	GetGradientStopMarks(ColorMarks, AlphaMarks);

	OutMarks = MoveTemp(ColorMarks);
	if (bWithAlphaChannel)
	{
		OutMarks.Append(AlphaMarks);
	}
}

void SColorGradientEditor::StepSelection( int32 Offset )
{
	if (!CurveOwner)
	{
		return;
	}

	TArray<FGradientStopMark> Marks;
	GetStopsInDisplayOrder(Marks);
	if (Marks.Num() == 0)
	{
		return;
	}

	const int32 Current = Marks.IndexOfByKey(SelectedStop);
	if (Current == INDEX_NONE)
	{
		SelectedStop = Marks[0];
		return;
	}

	SelectedStop = Marks[((Current + Offset) % Marks.Num() + Marks.Num()) % Marks.Num()];
}

void SColorGradientEditor::CycleSelectionAtSameTime()
{
	if (!CurveOwner || !HasValidSelection())
	{
		return;
	}

	TArray<FGradientStopMark> ColorMarks;
	TArray<FGradientStopMark> AlphaMarks;
	GetGradientStopMarks(ColorMarks, AlphaMarks);

	const bool bIsAlpha = SelectedStop.IsValidAlphaMark(CurveOwner->GetCurves());
	const int64 Bucket = UE::ColorGradientEditor::Private::GetSameTimeBucket(SelectedStop.Time);

	TArray<FGradientStopMark> SameTime;
	for (const FGradientStopMark& Mark : bIsAlpha ? AlphaMarks : ColorMarks)
	{
		if (UE::ColorGradientEditor::Private::GetSameTimeBucket(Mark.Time) == Bucket)
		{
			SameTime.Add(Mark);
		}
	}

	if (SameTime.Num() > 1)
	{
		const int32 Current = SameTime.IndexOfByKey(SelectedStop);
		SelectedStop = SameTime[(Current + 1) % SameTime.Num()];
	}
}

SColorGradientEditor::FSelectedStopInfo SColorGradientEditor::GetSelectedStopInfo() const
{
	FSelectedStopInfo Info;
	if (!CurveOwner || !HasValidSelection())
	{
		return Info;
	}

	TArray<FGradientStopMark> ColorMarks;
	TArray<FGradientStopMark> AlphaMarks;
	GetGradientStopMarks(ColorMarks, AlphaMarks);

	const TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();
	Info.bIsAlpha = SelectedStop.IsValidAlphaMark(Curves);
	const TArray<FGradientStopMark>& Row = Info.bIsAlpha ? AlphaMarks : ColorMarks;

	const int32 IndexInRow = Row.IndexOfByKey(SelectedStop);
	if (IndexInRow == INDEX_NONE)
	{
		return Info;
	}

	Info.bValid = true;
	Info.PositionInRow = IndexInRow + 1;
	Info.RowCount = Row.Num();
	Info.Time = SelectedStop.Time;
	Info.Color = UE::ColorGradientEditor::Private::GetMarkKeyColor(SelectedStop, Curves);
	if (Info.bIsAlpha)
	{
		Info.Color.A = Curves[3].CurveToEdit->GetKeyValue(SelectedStop.AlphaKeyHandle);
	}
	return Info;
}

FText SColorGradientEditor::GetSelectedStopNameText() const
{
	const FSelectedStopInfo Info = GetSelectedStopInfo();
	if (!Info.bValid)
	{
		return LOCTEXT("NoStopSelected", "No stop selected");
	}

	return FText::Format(
		Info.bIsAlpha ? LOCTEXT("OpacityStopName", "Opacity {0}/{1}") : LOCTEXT("ColorStopName", "Color {0}/{1}"),
		FText::AsNumber(Info.PositionInRow),
		FText::AsNumber(Info.RowCount));
}

FText SColorGradientEditor::GetSelectedStopTimeText() const
{
	const FSelectedStopInfo Info = GetSelectedStopInfo();
	return Info.bValid ? FText::FromString(FString::Printf(TEXT("%.6f"), Info.Time)) : FText::GetEmpty();
}

FText SColorGradientEditor::GetSelectedStopOpacityText() const
{
	const FSelectedStopInfo Info = GetSelectedStopInfo();
	return Info.bValid && Info.bIsAlpha ? FText::FromString(FString::Printf(TEXT("%.6f"), Info.Color.A)) : FText::GetEmpty();
}

FLinearColor SColorGradientEditor::GetSelectedStopDisplayColor() const
{
	const FSelectedStopInfo Info = GetSelectedStopInfo();
	if (!Info.bValid)
	{
		return FLinearColor::Transparent;
	}
	return FLinearColor(Info.Color.R, Info.Color.G, Info.Color.B, 1.0f);
}

namespace UE::ColorGradientEditor::Private
{
	/** Reads a number typed into the inspector. Accepts a comma or a dot as the decimal separator. Text that isn't a number is ignored. */
	static TOptional<float> ParseInspectorNumber(const FText& Text)
	{
		FString String = Text.ToString().TrimStartAndEnd();
		int32 DotIndex = INDEX_NONE;
		if (!String.FindChar(TCHAR('.'), DotIndex))
		{
			// "0,5" means 0.5. With a dot as well, a comma is a thousands separator.
			String.ReplaceInline(TEXT(","), TEXT("."));
		}
		String.ReplaceInline(TEXT(","), TEXT(""));
		if (!FCString::IsNumeric(*String))
		{
			return TOptional<float>();
		}

		float Value = 0.0f;
		if (String.IsEmpty() || !LexTryParseString(Value, *String) || !FMath::IsFinite(Value))
		{
			return TOptional<float>();
		}
		return Value;
	}
}

void SColorGradientEditor::OnInspectorTimeCommitted( const FText& NewText, ETextCommit::Type CommitType )
{
	if (CommitType == ETextCommit::OnCleared || !CurveOwner || !HasValidSelection())
	{
		return;
	}

	const TOptional<float> Value = UE::ColorGradientEditor::Private::ParseInspectorNumber(NewText);
	if (Value.IsSet())
	{
		EditedStop = SelectedStop;
		OnTimeValueCommited(Value.GetValue(), CommitType);
	}
}

void SColorGradientEditor::OnInspectorOpacityCommitted( const FText& NewText, ETextCommit::Type CommitType )
{
	if (CommitType == ETextCommit::OnCleared || !CurveOwner || !HasValidSelection())
	{
		return;
	}

	const TOptional<float> Value = UE::ColorGradientEditor::Private::ParseInspectorNumber(NewText);
	if (Value.IsSet())
	{
		EditedStop = SelectedStop;
		OnAlphaValueCommitted(Value.GetValue(), CommitType);
	}
}

FReply SColorGradientEditor::OnInspectorColorSwatchClicked( const FGeometry& SwatchGeometry, const FPointerEvent& MouseEvent )
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !IsEditingEnabled.Get() || !HasValidSelection())
	{
		return FReply::Unhandled();
	}

	ContextMenuPosition = MouseEvent.GetScreenSpacePosition();
	OpenGradientStopColorPicker();
	return FReply::Handled();
}

TSharedRef<SWidget> SColorGradientEditor::MakeShortcutsGrid() const
{
	// Mouse and keyboard help, laid out like the curve editor's: keys in bold on the left, what they do on the right
	const bool bHasAlphaRow = GeometrySolver->HasAlphaRow();
	TSharedRef<SGridPanel> ShortcutsGrid = SNew(SGridPanel).FillColumn(1, 1.0f);
	{
		const FSlateFontInfo KeyFont = FAppStyle::GetFontStyle("NormalFontBold");
		int32 Row = 0;
		auto AddHeading = [&ShortcutsGrid, &Row, &KeyFont](const FText& InHeading)
		{
			// A gap above every heading but the first
			const float TopPadding = Row > 0 ? 8.0f : 0.0f;
			ShortcutsGrid->AddSlot(0, Row++).ColumnSpan(2).Padding(FMargin(0.0f, TopPadding, 0.0f, 2.0f))
			[
				SNew(STextBlock).Text(InHeading).Font(KeyFont)
			];
		};
		auto AddShortcut = [&ShortcutsGrid, &Row, &KeyFont](const FText& InKeys, const FText& InAction)
		{
			ShortcutsGrid->AddSlot(0, Row).Padding(FMargin(8.0f, 1.0f, 16.0f, 1.0f))
			[
				SNew(STextBlock).Text(InKeys).Font(KeyFont)
			];
			ShortcutsGrid->AddSlot(1, Row++).Padding(FMargin(0.0f, 1.0f))
			[
				SNew(STextBlock).Text(InAction)
			];
		};

		AddHeading(LOCTEXT("ShortcutsSelecting", "Selecting stops"));
		AddShortcut(LOCTEXT("ShortcutClickStop", "Click a stop"), LOCTEXT("ShortcutClickStopAction", "Select it"));
		AddShortcut(LOCTEXT("ShortcutClickSelected", "Click the selected stop"), LOCTEXT("ShortcutClickSelectedAction", "Select the next stop at the same time"));
		AddShortcut(LOCTEXT("ShortcutStepButtons", "Previous / Next buttons"), LOCTEXT("ShortcutStepButtonsAction", "Step through every stop"));

		AddHeading(LOCTEXT("ShortcutsAdding", "Adding and removing stops"));
		if (bHasAlphaRow)
		{
			AddShortcut(LOCTEXT("ShortcutDoubleClickAboveBelow", "Double-click above / below"), LOCTEXT("ShortcutDoubleClickAboveBelowAction", "Add a color stop above the ramp, or an opacity stop below it"));
			AddShortcut(LOCTEXT("ShortcutCtrlDoubleClickAlpha", "Ctrl+Double-click"), LOCTEXT("ShortcutCtrlDoubleClickAlphaAction", "Add a white color stop, or a fully opaque opacity stop"));
			AddShortcut(LOCTEXT("ShortcutAltDoubleClickAlpha", "Alt+Double-click"), LOCTEXT("ShortcutAltDoubleClickAlphaAction", "Add a black color stop, or a fully transparent opacity stop"));
		}
		else
		{
			AddShortcut(LOCTEXT("ShortcutDoubleClickAbove", "Double-click above the ramp"), LOCTEXT("ShortcutDoubleClickAboveAction", "Add a color stop"));
			AddShortcut(LOCTEXT("ShortcutCtrlDoubleClick", "Ctrl+Double-click"), LOCTEXT("ShortcutCtrlDoubleClickAction", "Add a white color stop"));
			AddShortcut(LOCTEXT("ShortcutAltDoubleClick", "Alt+Double-click"), LOCTEXT("ShortcutAltDoubleClickAction", "Add a black color stop"));
		}
		AddShortcut(LOCTEXT("ShortcutDelete", "Delete / Backspace"), LOCTEXT("ShortcutDeleteAction", "Remove the selected stop (each row keeps at least one)"));

		AddHeading(LOCTEXT("ShortcutsMoving", "Moving stops"));
		AddShortcut(LOCTEXT("ShortcutDrag", "Drag a stop"), LOCTEXT("ShortcutDragAction", "Move it (snaps to the ends and to other stops)"));
		AddShortcut(LOCTEXT("ShortcutSnapButton", "Snap button"), LOCTEXT("ShortcutSnapButtonAction", "Snap to the increment in the box next to it instead"));
		AddShortcut(LOCTEXT("ShortcutAltDrag", "Alt+Drag"), LOCTEXT("ShortcutAltDragAction", "Move without snapping"));
		AddShortcut(LOCTEXT("ShortcutArrows", "Left / Right"), LOCTEXT("ShortcutArrowsAction", "Nudge the selected stop by 0.01"));
		AddShortcut(LOCTEXT("ShortcutShiftArrows", "Shift+Left / Right"), LOCTEXT("ShortcutShiftArrowsAction", "Nudge the selected stop by 0.1"));

		AddHeading(LOCTEXT("ShortcutsEditing", "Editing stops"));
		AddShortcut(LOCTEXT("ShortcutRightClickStop", "Right-click a stop"), bHasAlphaRow
			? LOCTEXT("ShortcutEditStopAlphaAction", "Edit its color, or its opacity")
			: LOCTEXT("ShortcutEditStopAction", "Edit its color"));
		AddShortcut(LOCTEXT("ShortcutDoubleClickStop", "Double-click a stop"), LOCTEXT("ShortcutDoubleClickStopAction", "Same as right-click"));
		AddShortcut(LOCTEXT("ShortcutRightClickRamp", "Right-click the ramp"), LOCTEXT("ShortcutRightClickRampAction", "Display options"));

		AddHeading(LOCTEXT("ShortcutsPresets", "Presets"));
		AddShortcut(LOCTEXT("ShortcutPresetsButton", "Settings button"), LOCTEXT("ShortcutPresetsButtonAction", "Reset to the default ramp, apply a built-in or saved preset, or save this ramp"));
		AddShortcut(LOCTEXT("ShortcutOverflowButton", "More button"), LOCTEXT("ShortcutOverflowButtonAction", "When the ramp is narrow, holds the controls that don't fit"));
	}
	return ShortcutsGrid;
}

TSharedRef<SWidget> SColorGradientEditor::MakeInspectorRow()
{
	using FSolver = FColorGradientEditorGeometrySolver;

	const FMargin ItemPadding(0.0f, 0.0f, FSolver::InspectorItemSpacing, 0.0f);

	// A borderless icon button. The plain button style's padding would squeeze the icon out of a button this small.
	auto MakeIconButton = [](const FName& IconName, const FText& ToolTip, FOnClicked OnClicked) -> TSharedRef<SButton>
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(FMargin(3.0f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText(ToolTip)
			.OnClicked(OnClicked)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush(IconName))
				.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
	};

	auto ShownIf = [this](EInspectorItem Item)
	{
		return [this, Item]() { return IsInspectorItemShown(Item) ? EVisibility::Visible : EVisibility::Collapsed; };
	};
	auto HasSelection = [this]() { return HasValidSelection(); };

	// Always shown
	const TSharedRef<SWidget> PreviousButton = MakeIconButton("Icons.ArrowLeft", LOCTEXT("PreviousStop", "Previous stop"), FOnClicked::CreateLambda([this]() { StepSelection(-1); return FReply::Handled(); }));
	const TSharedRef<SWidget> NextButton = MakeIconButton("Icons.ArrowRight", LOCTEXT("NextStop", "Next stop"), FOnClicked::CreateLambda([this]() { StepSelection(1); return FReply::Handled(); }));

	const TSharedRef<SWidget> Glyph = SNew(SColorGradientStopGlyph)
		.Color(this, &SColorGradientEditor::GetSelectedStopDisplayColor)
		.PointsUp_Lambda([this]() { return GetSelectedStopInfo().bIsAlpha; });

	const TSharedRef<SWidget> TimeBox = SNew(SBox)
		.WidthOverride(78.0f)
		[
			SNew(SEditableTextBox)
			.Text(this, &SColorGradientEditor::GetSelectedStopTimeText)
			.OnTextCommitted(this, &SColorGradientEditor::OnInspectorTimeCommitted)
			.SelectAllTextWhenFocused(true)
			.RevertTextOnEscape(true)
			.ToolTipText(LOCTEXT("TimeToolTip", "Time of the selected stop"))
		];

	// Color swatch for color stops, opacity value for opacity stops
	const TSharedRef<SWidget> ValueControl = SNew(SWidgetSwitcher)
		.WidgetIndex_Lambda([this]() { return GetSelectedStopInfo().bIsAlpha ? 1 : 0; })
		+ SWidgetSwitcher::Slot()
		[
			SNew(SBox)
			.WidthOverride(30.0f)
			.HeightOverride(22.0f)
			.ToolTipText(LOCTEXT("ColorSwatchToolTip", "Choose Color..."))
			[
				SNew(SColorBlock)
				.Color(this, &SColorGradientEditor::GetSelectedStopDisplayColor)
				.ShowBackgroundForAlpha(false)
				.CornerRadius(FVector4(4.0f, 4.0f, 4.0f, 4.0f))
				.OnMouseButtonDown(this, &SColorGradientEditor::OnInspectorColorSwatchClicked)
			]
		]
		+ SWidgetSwitcher::Slot()
		[
			SNew(SBox)
			.WidthOverride(78.0f)
			[
				SNew(SEditableTextBox)
				.Text(this, &SColorGradientEditor::GetSelectedStopOpacityText)
				.OnTextCommitted(this, &SColorGradientEditor::OnInspectorOpacityCommitted)
				.SelectAllTextWhenFocused(true)
				.RevertTextOnEscape(true)
				.ToolTipText(LOCTEXT("OpacityToolTip", "Opacity of the selected stop"))
			]
		];

	// Shown while there's room, in reverse order of EInspectorItem
	const TSharedRef<SWidget> TimeLabel = SNew(STextBlock)
		.Text(LOCTEXT("TimeLabel", "Time"))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground());

	const TSharedRef<SWidget> ValueLabel = SNew(SWidgetSwitcher)
		.WidgetIndex_Lambda([this]() { return GetSelectedStopInfo().bIsAlpha ? 1 : 0; })
		+ SWidgetSwitcher::Slot()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ColorLabel", "Color"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
		+ SWidgetSwitcher::Slot()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("OpacityLabel", "Opacity"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];

	// For example "Color 3/5"
	const TSharedRef<SWidget> NameText = SNew(STextBlock)
		.Text(this, &SColorGradientEditor::GetSelectedStopNameText);

	const TSharedRef<SWidget> SnappingControls = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.0f, 0.0f, 2.0f, 0.0f))
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.Padding(FMargin(3.0f))
			.ToolTipText(LOCTEXT("IncrementSnapToolTip", "Snap dragged stops to the increment"))
			.IsChecked_Lambda([this]() { return bIncrementSnapEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState) { SetIncrementSnapEnabled(NewState == ECheckBoxState::Checked); })
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Snap"))
				.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			MakeIncrementSnapBox()
		];

	const TSharedRef<SWidget> PresetsButton = SNew(SComboButton)
		.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
		.HasDownArrow(false)
		.ContentPadding(FMargin(3.0f))
		.ToolTipText(LOCTEXT("PresetsToolTip", "Reset the ramp to its default, apply a built-in or saved preset, or save this ramp as a preset"))
		.OnGetMenuContent(this, &SColorGradientEditor::MakePresetsMenu)
		.ButtonContent()
		[
			SNew(SImage)
			.Image(FAppStyle::GetBrush("Icons.Settings"))
			.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
			.ColorAndOpacity(FSlateColor::UseForeground())
		];

	const TSharedRef<SWidget> RemoveButton = SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ContentPadding(FMargin(3.0f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.IsEnabled_Lambda([this]() { return HasValidSelection() && CanDeleteStop(SelectedStop); })
		.ToolTipText_Lambda([this]()
		{
			return HasValidSelection() && !CanDeleteStop(SelectedStop)
				? LOCTEXT("RemoveStopDisabledToolTip", "Each row keeps at least one stop")
				: LOCTEXT("RemoveStopToolTip", "Remove Stop");
		})
		.OnClicked_Lambda([this]() { OnRemoveSelectedGradientStop(); return FReply::Handled(); })
		[
			SNew(SImage)
			.Image(FAppStyle::GetBrush("Icons.Delete"))
			.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
			.ColorAndOpacity(FSlateColor::UseForeground())
		];

	const TSharedRef<SWidget> HelpIcon = SNew(SImage)
		.Image(FAppStyle::GetBrush("Icons.Help"))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.ToolTip(SNew(SToolTip)
			[
				SNew(SBox)
				.Padding(FMargin(4.0f))
				[
					MakeShortcutsGrid()
				]
			]);

	// Holds whatever doesn't fit, like toolbars do
	const TSharedRef<SWidget> OverflowButton = SNew(SComboButton)
		.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
		.HasDownArrow(false)
		.ContentPadding(FMargin(3.0f))
		.ToolTipText(LOCTEXT("InspectorOverflowToolTip", "More: the controls that don't fit while the ramp is this narrow"))
		.OnGetMenuContent(this, &SColorGradientEditor::MakeInspectorOverflowMenu)
		.ButtonContent()
		[
			SNew(SImage)
			.Image(FAppStyle::GetBrush("Icons.EllipsisVerticalNarrow"))
			.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
			.ColorAndOpacity(FSlateColor::UseForeground())
		];

	// Remembered so UpdateInspectorOverflow can measure them
	InspectorFixedWidgets = { PreviousButton, NextButton, Glyph, TimeBox, ValueControl };
	for (TArray<TSharedPtr<SWidget>>& Widgets : InspectorItemWidgets)
	{
		Widgets.Reset();
	}
	InspectorItemWidgets[(int32)EInspectorItem::Labels] = { TimeLabel, ValueLabel };
	InspectorItemWidgets[(int32)EInspectorItem::Name] = { NameText };
	InspectorItemWidgets[(int32)EInspectorItem::Help] = { HelpIcon };
	InspectorItemWidgets[(int32)EInspectorItem::Snapping] = { SnappingControls };
	InspectorItemWidgets[(int32)EInspectorItem::Presets] = { PresetsButton };
	InspectorItemWidgets[(int32)EInspectorItem::Remove] = { RemoveButton };
	InspectorOverflowButton = OverflowButton;

	TSharedRef<SWidget> Row = SNew(SBox)
		.HeightOverride(FSolver::InspectorHeight)
		.Visibility_Lambda([this]()
		{
			if (ShouldHideStops())
			{
				return EVisibility::Collapsed;
			}
			// Keep the row's space when editing is off so the widget's height doesn't change
			return IsEditingEnabled.Get() ? EVisibility::Visible : EVisibility::Hidden;
		})
		[
			SNew(SVerticalBox)
			// 1 unit border along the top
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(1.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Brushes.Recessed"))
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(InspectorContent, SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Header"))
				.Padding(FMargin(FSolver::InspectorSidePadding, 0.0f))
				// Nothing may draw past the row, even if it's narrower than its always-shown controls
				.Clipping(EWidgetClipping::ClipToBounds)
				.IsEnabled_Lambda([this]() { return IsEditingEnabled.Get(); })
				[
					SNew(SHorizontalBox)

					// Previous and next stop, the selected stop's marker and name
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).IsEnabled_Lambda(HasSelection)[PreviousButton]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).IsEnabled_Lambda(HasSelection)[NextButton]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						Glyph
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).Visibility_Lambda(ShownIf(EInspectorItem::Name)).IsEnabled_Lambda(HasSelection)[NameText]
					]

					// Free space on both sides of the snapping controls keeps them centered between the left and right groups
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNullWidget::NullWidget
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).Visibility_Lambda(ShownIf(EInspectorItem::Snapping))[SnappingControls]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNullWidget::NullWidget
					]

					// Everything from here on stays against the right edge
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).Visibility_Lambda(ShownIf(EInspectorItem::Labels))[TimeLabel]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).IsEnabled_Lambda(HasSelection)[TimeBox]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).Visibility_Lambda(ShownIf(EInspectorItem::Labels))[ValueLabel]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).IsEnabled_Lambda(HasSelection)[ValueControl]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).Visibility_Lambda(ShownIf(EInspectorItem::Remove))[RemoveButton]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).Visibility_Lambda(ShownIf(EInspectorItem::Presets))[PresetsButton]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ItemPadding)
					[
						SNew(SBox).Visibility_Lambda(ShownIf(EInspectorItem::Help))[HelpIcon]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox).Visibility_Lambda([this]() { return bInspectorOverflowShown ? EVisibility::Visible : EVisibility::Collapsed; })[OverflowButton]
					]
				]
			]
		];

	return Row;
}

TSharedRef<SWidget> SColorGradientEditor::MakeIncrementSnapBox()
{
	return SNew(SBox)
		.WidthOverride(52.0f)
		[
			SNew(SEditableTextBox)
			.IsEnabled_Lambda([this]() { return bIncrementSnapEnabled; })
			.Text_Lambda([this]()
			{
				FNumberFormattingOptions Options;
				Options.SetUseGrouping(false).SetMaximumFractionalDigits(6);
				return FText::AsNumber(IncrementSnapValue, &Options);
			})
			.OnTextCommitted_Lambda([this](const FText& NewText, ETextCommit::Type)
			{
				const TOptional<float> Value = UE::ColorGradientEditor::Private::ParseInspectorNumber(NewText);
				if (Value.IsSet() && Value.GetValue() >= UE::ColorGradientEditor::Private::MinIncrementSnapValue)
				{
					IncrementSnapValue = Value.GetValue();
					UE::ColorGradientEditor::Private::SaveIncrementSnapSettings(bIncrementSnapEnabled, IncrementSnapValue);
				}
			})
			.SelectAllTextWhenFocused(true)
			.RevertTextOnEscape(true)
			.ToolTipText(LOCTEXT("IncrementSnapValueToolTip", "The increment dragged stops snap to, for example 0.1"))
		];
}

void SColorGradientEditor::SetIncrementSnapEnabled( bool bEnabled )
{
	bIncrementSnapEnabled = bEnabled;
	UE::ColorGradientEditor::Private::SaveIncrementSnapSettings(bIncrementSnapEnabled, IncrementSnapValue);
}

void SColorGradientEditor::UpdateInspectorOverflow()
{
	using FSolver = FColorGradientEditorGeometrySolver;

	if (!InspectorContent.IsValid())
	{
		return;
	}

	const FGeometry& ContentGeometry = InspectorContent->GetTickSpaceGeometry();
	const float Available = ContentGeometry.GetLocalSize().X - 2.0f * FSolver::InspectorSidePadding;
	if (ContentGeometry.GetLocalSize().X <= 0.0f)
	{
		// Not laid out yet
		return;
	}

	// Items that are hidden aren't measured by Slate, so measure them here. Each slot adds the spacing after it.
	const float LayoutScale = ContentGeometry.Scale;
	auto MeasureWidth = [LayoutScale](const TSharedPtr<SWidget>& Widget) -> float
	{
		if (!Widget.IsValid())
		{
			return 0.0f;
		}
		Widget->SlatePrepass(LayoutScale);
		return (float)Widget->GetDesiredSize().X + FSolver::InspectorItemSpacing;
	};

	float FixedWidth = 0.0f;
	for (const TSharedPtr<SWidget>& Widget : InspectorFixedWidgets)
	{
		FixedWidth += MeasureWidth(Widget);
	}

	constexpr int32 NumItems = (int32)EInspectorItem::Num;
	float ItemWidths[NumItems];
	for (int32 ItemIndex = 0; ItemIndex < NumItems; ++ItemIndex)
	{
		ItemWidths[ItemIndex] = 0.0f;
		for (const TSharedPtr<SWidget>& Widget : InspectorItemWidgets[ItemIndex])
		{
			ItemWidths[ItemIndex] += MeasureWidth(Widget);
		}
	}

	// Keeps items from the last to drop down to the first, and stops at the first one that doesn't fit so they always drop in order
	auto Solve = [&](float Budget, bool OutShown[NumItems])
	{
		bool bFits = true;
		for (int32 ItemIndex = NumItems - 1; ItemIndex >= 0; --ItemIndex)
		{
			bFits = bFits && ItemWidths[ItemIndex] <= Budget;
			OutShown[ItemIndex] = bFits;
			if (bFits)
			{
				Budget -= ItemWidths[ItemIndex];
			}
		}
	};

	bool bShown[NumItems];
	Solve(Available - FixedWidth, bShown);

	// The captions and the stop name are only hidden, not moved to the overflow menu, so dropping only them doesn't need the overflow button.
	// Anything else does, and the button takes room too.
	bool bNeedsOverflow = false;
	for (int32 ItemIndex = 0; ItemIndex < NumItems; ++ItemIndex)
	{
		const bool bHiddenOnly = ItemIndex == (int32)EInspectorItem::Labels || ItemIndex == (int32)EInspectorItem::Name;
		bNeedsOverflow |= !bShown[ItemIndex] && !bHiddenOnly;
	}
	if (bNeedsOverflow)
	{
		Solve(Available - FixedWidth - MeasureWidth(InspectorOverflowButton), bShown);
	}

	for (int32 ItemIndex = 0; ItemIndex < NumItems; ++ItemIndex)
	{
		bInspectorItemShown[ItemIndex] = bShown[ItemIndex];
	}
	bInspectorOverflowShown = bNeedsOverflow;
}

TSharedRef<SWidget> SColorGradientEditor::MakeInspectorOverflowMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	// Same order as the row, left to right. The captions and the stop name are just hidden, so they aren't here.
	if (!IsInspectorItemShown(EInspectorItem::Snapping))
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("OverflowSnappingSection", "Snapping"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("OverflowSnapToIncrement", "Snap to Increment"),
			LOCTEXT("IncrementSnapToolTip", "Snap dragged stops to the increment"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Snap"),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this]() { SetIncrementSnapEnabled(!bIncrementSnapEnabled); }),
				FCanExecuteAction(),
				FIsActionChecked::CreateSPLambda(this, [this]() { return bIncrementSnapEnabled; })),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);
		MenuBuilder.AddWidget(MakeIncrementSnapBox(), LOCTEXT("OverflowIncrement", "Increment"));
		MenuBuilder.EndSection();
	}

	MenuBuilder.BeginSection(NAME_None, FText::GetEmpty());
	if (!IsInspectorItemShown(EInspectorItem::Remove))
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("RemoveStopToolTip", "Remove Stop"),
			LOCTEXT("OverflowRemoveStopToolTip", "Remove the selected stop. Each row keeps at least one stop."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this]() { OnRemoveSelectedGradientStop(); }),
				FCanExecuteAction::CreateSPLambda(this, [this]() { return HasValidSelection() && CanDeleteStop(SelectedStop); })));
	}
	if (!IsInspectorItemShown(EInspectorItem::Presets))
	{
		MenuBuilder.AddWrapperSubMenu(
			LOCTEXT("OverflowPresets", "Presets"),
			LOCTEXT("PresetsToolTip", "Reset the ramp to its default, apply a built-in or saved preset, or save this ramp as a preset"),
			FOnGetContent::CreateSP(this, &SColorGradientEditor::MakePresetsMenu),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Settings"));
	}
	if (!IsInspectorItemShown(EInspectorItem::Help))
	{
		MenuBuilder.AddWrapperSubMenu(
			LOCTEXT("OverflowShortcuts", "Mouse and Keyboard Shortcuts"),
			FText::GetEmpty(),
			FOnGetContent::CreateSPLambda(this, [this]()
			{
				return SNew(SBox)
					.Padding(FMargin(8.0f))
					[
						MakeShortcutsGrid()
					];
			}),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Help"));
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

namespace UE::ColorGradientEditor::Private
{
	static TArray<FColorGradientUserPreset> LoadUserPresets()
	{
		return GetDefault<UColorGradientEditorSettings>()->UserPresets;
	}

	static void SaveUserPresets(const TArray<FColorGradientUserPreset>& Presets)
	{
		UColorGradientEditorSettings* Settings = GetMutableDefault<UColorGradientEditorSettings>();
		Settings->UserPresets = Presets;
		Settings->SaveConfig();
	}

	/** Replaces Dest's keys with copies of Source's, keeping each key's interpolation */
	static void CopyCurveKeys(const FRealCurve& Source, FRealCurve& Dest)
	{
		Dest.Reset();
		for (auto It = Source.GetKeyHandleIterator(); It; ++It)
		{
			const FKeyHandle SourceHandle = *It;
			const TPair<float, float> TimeAndValue = Source.GetKeyTimeValuePair(SourceHandle);
			const FKeyHandle DestHandle = Dest.AddKey(TimeAndValue.Key, TimeAndValue.Value);
			Dest.SetKeyInterpMode(DestHandle, Source.GetKeyInterpMode(SourceHandle));
		}
	}

	/** A built-in preset as a ramp, fully opaque */
	static FLinearColorRamp MakeBuiltInPresetRamp(FName PresetId)
	{
		FLinearColorRamp Ramp;
		UE::ColorRampPresets::ApplyBuiltInPreset(PresetId, Ramp);
		Ramp.GetCurves()[3].CurveToEdit->AddKey(0.0f, 1.0f);
		return Ramp;
	}

	/** A read-only strip showing a ramp's colors, for the presets menu */
	class SColorRampPresetSwatch : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SColorRampPresetSwatch) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const FLinearColorRamp& Ramp)
		{
			// Sampled rather than drawn stop to stop, so curved interpolation shows correctly
			Colors.Reserve(NumSamples);
			for (int32 Index = 0; Index < NumSamples; ++Index)
			{
				const FLinearColor Color = Ramp.GetLinearColorValue((float)Index / (float)(NumSamples - 1));
				Colors.Add(FLinearColor(Color.R, Color.G, Color.B, 1.0f));
			}
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const float Width = AllottedGeometry.GetLocalSize().X;
			TArray<FSlateGradientStop> Stops;
			Stops.Reserve(Colors.Num());
			for (int32 Index = 0; Index < Colors.Num(); ++Index)
			{
				Stops.Emplace(FVector2D(Width * (float)Index / (float)(Colors.Num() - 1), 0.0f), Colors[Index]);
			}

			const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
			FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), Stops, Orient_Vertical, DrawEffects);
			return LayerId;
		}

	protected:
		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(96.0f, 14.0f);
		}

	private:
		static constexpr int32 NumSamples = 48;
		TArray<FLinearColor> Colors;
	};

	/** A preset's swatch followed by its name */
	static TSharedRef<SWidget> MakePresetLabel(const FLinearColorRamp& Ramp, const FText& Name)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.0f, 0.0f, 8.0f, 0.0f))
			[
				SNew(SColorRampPresetSwatch, Ramp)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Name)
			];
	}
}

void SColorGradientEditor::CopyCurrentRamp( FLinearColorRamp& OutRamp ) const
{
	if (!CurveOwner)
	{
		return;
	}

	TArray<FRichCurveEditInfoConst> SourceCurves;
	static_cast<const FCurveOwnerInterface*>(CurveOwner)->GetCurves(SourceCurves);
	TArray<FRichCurveEditInfo> DestCurves = OutRamp.GetCurves();
	const int32 NumCurves = FMath::Min(SourceCurves.Num(), DestCurves.Num());
	for (int32 Index = 0; Index < NumCurves; ++Index)
	{
		if (SourceCurves[Index].CurveToEdit && DestCurves[Index].CurveToEdit)
		{
			UE::ColorGradientEditor::Private::CopyCurveKeys(*SourceCurves[Index].CurveToEdit, *DestCurves[Index].CurveToEdit);
		}
	}
}

void SColorGradientEditor::ApplyRamp( const FLinearColorRamp& Source, const FText& TransactionText )
{
	if (!CurveOwner)
	{
		return;
	}

	FScopedTransaction Transaction(TransactionText);
	CurveOwner->ModifyOwner();

	// Without an opacity row the ramp's opacity isn't ours to change
	TArray<FRichCurveEditInfo> DestCurves = CurveOwner->GetCurves();
	const TArray<FRichCurveEditInfoConst> SourceCurves = Source.GetCurves();
	const int32 NumCurves = FMath::Min3(GeometrySolver->HasAlphaRow() ? 4 : 3, DestCurves.Num(), SourceCurves.Num());
	for (int32 Index = 0; Index < NumCurves; ++Index)
	{
		if (SourceCurves[Index].CurveToEdit && DestCurves[Index].CurveToEdit)
		{
			UE::ColorGradientEditor::Private::CopyCurveKeys(*SourceCurves[Index].CurveToEdit, *DestCurves[Index].CurveToEdit);
		}
	}

	CurveOwner->OnCurveChanged(CurveOwner->GetCurves());

	// The old stops are gone
	SelectedStop = FGradientStopMark();
	HoveredStop = FGradientStopMark();
	EditedStop = FGradientStopMark();
	ValidateSelection();
}

TSharedRef<SWidget> SColorGradientEditor::MakePresetsMenu()
{
	using namespace UE::ColorGradientEditor::Private;

	FMenuBuilder MenuBuilder(true, nullptr);

	// The menu can outlive this widget, for example if the details panel rebuilds while it's open
	const TWeakPtr<SColorGradientEditor> WeakThis = SharedThis(this);
	auto MakeApplyAction = [WeakThis](const FLinearColorRamp& Ramp, const FText& TransactionText)
	{
		return FExecuteAction::CreateLambda([WeakThis, Ramp, TransactionText]()
		{
			if (const TSharedPtr<SColorGradientEditor> This = WeakThis.Pin())
			{
				This->ApplyRamp(Ramp, TransactionText);
			}
		});
	};

	// Reset to default
	if (const UE::ColorRampPresets::FColorRampPreset* DefaultPreset = UE::ColorRampPresets::FindBuiltInPreset(DefaultPresetId))
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("PresetsDefaultSection", "Default"));
		const FLinearColorRamp DefaultRamp = MakeBuiltInPresetRamp(DefaultPresetId);
		MenuBuilder.AddMenuEntry(
			FUIAction(MakeApplyAction(DefaultRamp, LOCTEXT("ResetGradientToDefault", "Reset Gradient to Default"))),
			MakePresetLabel(DefaultRamp, FText::Format(LOCTEXT("ResetToDefaultLabel", "Reset to Default ({0})"), DefaultPreset->DisplayName)),
			NAME_None,
			LOCTEXT("ResetToDefaultToolTip", "Set the ramp back to the default this editor starts with"));
		MenuBuilder.EndSection();
	}

	// Save the current ramp
	MenuBuilder.BeginSection(NAME_None, LOCTEXT("PresetsSaveSection", "Save"));
	{
		// The name box is made after the save function it calls, so the function finds it through this
		const TSharedRef<TWeakPtr<SEditableTextBox>> NameBoxHolder = MakeShared<TWeakPtr<SEditableTextBox>>();

		auto SaveCurrent = [WeakThis, NameBoxHolder]()
		{
			const TSharedPtr<SColorGradientEditor> This = WeakThis.Pin();
			if (!This.IsValid())
			{
				return;
			}

			TArray<FColorGradientUserPreset> Presets = LoadUserPresets();

			const TSharedPtr<SEditableTextBox> NameBox = NameBoxHolder->Pin();
			FString Name = NameBox.IsValid() ? NameBox->GetText().ToString().TrimStartAndEnd() : FString();
			Name.ReplaceCharInline(TEXT('\n'), TEXT(' '));
			Name.ReplaceCharInline(TEXT('\r'), TEXT(' '));
			if (Name.IsEmpty())
			{
				Name = FText::Format(LOCTEXT("DefaultUserPresetName", "Preset {0}"), FText::AsNumber(Presets.Num() + 1)).ToString();
			}

			FColorGradientUserPreset& Preset = Presets.AddDefaulted_GetRef();
			Preset.Name = Name;
			This->CopyCurrentRamp(Preset.Ramp);
			SaveUserPresets(Presets);

			FSlateApplication::Get().DismissAllMenus();
		};

		const TSharedRef<SEditableTextBox> NameBox = SNew(SEditableTextBox)
			.HintText(LOCTEXT("NewPresetNameHint", "New preset name"))
			.OnTextCommitted_Lambda([SaveCurrent](const FText&, ETextCommit::Type CommitType)
			{
				if (CommitType == ETextCommit::OnEnter)
				{
					SaveCurrent();
				}
			});
		*NameBoxHolder = NameBox;

		MenuBuilder.AddWidget(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
			[
				SNew(SBox)
				.MinDesiredWidth(160.0f)
				[
					NameBox
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.Text(LOCTEXT("SaveAsPreset", "Save as Preset"))
				.ToolTipText(LOCTEXT("SaveAsPresetToolTip", "Save this ramp to your presets. Your presets show in every color ramp, in every project."))
				.OnClicked_Lambda([SaveCurrent]() { SaveCurrent(); return FReply::Handled(); })
			],
			FText::GetEmpty(),
			true);
	}
	MenuBuilder.EndSection();

	// The user's saved presets
	const TArray<FColorGradientUserPreset> UserPresets = LoadUserPresets();
	if (UserPresets.Num() > 0)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("PresetsUserSection", "My Presets"));
		for (int32 PresetIndex = 0; PresetIndex < UserPresets.Num(); ++PresetIndex)
		{
			const FColorGradientUserPreset& Preset = UserPresets[PresetIndex];
			const TSharedRef<bool> bDeleted = MakeShared<bool>(false);

			MenuBuilder.AddWidget(
				SNew(SHorizontalBox)
				.Visibility_Lambda([bDeleted]() { return *bDeleted ? EVisibility::Collapsed : EVisibility::Visible; })
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(4.0f, 2.0f))
					.ToolTipText(LOCTEXT("ApplyUserPresetToolTip", "Apply this preset"))
					.OnClicked_Lambda([Apply = MakeApplyAction(Preset.Ramp, LOCTEXT("ApplyGradientPreset", "Apply Gradient Preset"))]()
					{
						Apply.ExecuteIfBound();
						FSlateApplication::Get().DismissAllMenus();
						return FReply::Handled();
					})
					[
						MakePresetLabel(Preset.Ramp, FText::FromString(Preset.Name))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(FMargin(3.0f))
					.ToolTipText(LOCTEXT("DeleteUserPresetToolTip", "Delete this preset"))
					.OnClicked_Lambda([bDeleted, PresetIndex, Name = Preset.Name]()
					{
						// Match by name too, in case another editor changed the list since the menu opened
						TArray<FColorGradientUserPreset> Presets = LoadUserPresets();
						if (Presets.IsValidIndex(PresetIndex) && Presets[PresetIndex].Name == Name)
						{
							Presets.RemoveAt(PresetIndex);
							SaveUserPresets(Presets);
							*bDeleted = true;
						}
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Delete"))
						.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				],
				FText::GetEmpty(),
				true);
		}
		MenuBuilder.EndSection();
	}

	// Built-in presets, the same in every ramp editor
	MenuBuilder.BeginSection(NAME_None, LOCTEXT("PresetsBuiltInSection", "Built-in Presets"));
	for (const UE::ColorRampPresets::FColorRampPreset& BuiltInPreset : UE::ColorRampPresets::GetBuiltInPresets())
	{
		const FLinearColorRamp Ramp = MakeBuiltInPresetRamp(BuiltInPreset.Id);
		MenuBuilder.AddMenuEntry(
			FUIAction(MakeApplyAction(Ramp, LOCTEXT("ApplyGradientPreset", "Apply Gradient Preset"))),
			MakePresetLabel(Ramp, BuiltInPreset.DisplayName));
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void SColorGradientEditor::OpenGradientOptionsMenu(const FPointerEvent& MouseEvent)
{
	FMenuBuilder MenuBuilder(true, NULL);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("DrawColorAndAlphaSeparate", "Draw Color And Alpha Separate"),
		FText(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]() { bDrawColorAndAlphaSeparate = !bDrawColorAndAlphaSeparate; }),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this]() { return bDrawColorAndAlphaSeparate; })
		),
		NAME_None,
		EUserInterfaceActionType::ToggleButton
	);

	ContextMenuPosition = MouseEvent.GetScreenSpacePosition();

	FWidgetPath WidgetPath = MouseEvent.GetEventPath() != nullptr ? *MouseEvent.GetEventPath() : FWidgetPath();
	FSlateApplication::Get().PushMenu(AsShared(), WidgetPath, MenuBuilder.MakeWidget(), ContextMenuPosition, FPopupTransitionEffect::ContextMenu);
}

void SColorGradientEditor::OpenGradientStopColorPicker()
{
	// The picker is not modal: remember which stop it edits, since the selection can change while it is open
	EditedStop = SelectedStop;

	TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();

	if( EditedStop.IsValidAlphaMark( Curves ) )
	{
		// Show a slider to change the alpha value
		TSharedRef<SWidget> AlphaSlider =
		SNew( SBorder )
		.BorderImage( FAppStyle::GetBrush("Menu.Background") )
		[
			SNew( SVerticalBox )
			+ SVerticalBox::Slot()
			[
				SNew( STextBlock )
				.Text( LOCTEXT("AlphaLabel","Opacity") )
				.TextStyle( FAppStyle::Get(), "Menu.Heading" )
			]
			+ SVerticalBox::Slot()
			.Padding( 3.0f, 2.0f, 3.0f, 5.0f )
			.AutoHeight()
			[
				SNew( SBox )
				.WidthOverride( 100.0f )
				[
					SNew( SSpinBox<float> )
					.MinSliderValue(0.0f)
					.MaxSliderValue(1.0f)
					.MinValue(-FLT_MAX)
					.MaxValue(FLT_MAX)
					.Value( EditedStop.GetColor( *CurveOwner ).A )
					.OnBeginSliderMovement( this, &SColorGradientEditor::OnBeginChangeAlphaValue )
					.OnEndSliderMovement( this, &SColorGradientEditor::OnEndChangeAlphaValue )
					.OnValueChanged( this, &SColorGradientEditor::OnAlphaValueChanged )
					.OnValueCommitted( this, &SColorGradientEditor::OnAlphaValueCommitted )
				]
			]
		];

		FSlateApplication::Get().PushMenu( SharedThis( this ), FWidgetPath(), AlphaSlider, ContextMenuPosition, FPopupTransitionEffect::TypeInPopup );
	}
	else
	{
		// Open a color picker
		FColorPickerArgs ColorPickerArgs;

		ColorPickerArgs.bOnlyRefreshOnMouseUp = true;
		ColorPickerArgs.bIsModal = false;
		ColorPickerArgs.ParentWidget = SharedThis( this );
		ColorPickerArgs.bUseAlpha = false;
		// The stop's own color, not the curve at its time (they differ when another stop shares the time)
		ColorPickerArgs.InitialColor = UE::ColorGradientEditor::Private::GetMarkKeyColor( EditedStop, Curves );
		ColorPickerArgs.OnColorCommitted = FOnLinearColorValueChanged::CreateSP( this, &SColorGradientEditor::OnSelectedStopColorChanged );
		ColorPickerArgs.OnColorPickerCancelled  = FOnColorPickerCancelled::CreateSP( this, &SColorGradientEditor::OnCancelSelectedStopColorChange );
		OpenColorPicker( ColorPickerArgs );
	}
}

void SColorGradientEditor::OnSelectedStopColorChanged( FLinearColor InNewColor )
{
	// Don't add a transaction if nothing has changed
	if (UE::ColorGradientEditor::Private::GetMarkKeyColor(EditedStop, CurveOwner->GetCurves()).Equals(FLinearColor(InNewColor.R, InNewColor.G, InNewColor.B, 1.0f)))
	{
		return;
	}

	FScopedTransaction ColorChange( LOCTEXT("ChangeGradientStopColor", "Change Gradient Stop Color") );
	CurveOwner->ModifyOwner();
	EditedStop.SetColor( InNewColor, *CurveOwner );
	TArray<FRichCurveEditInfo> ChangedCurves{ CurveOwner->GetCurves()[0], CurveOwner->GetCurves()[1], CurveOwner->GetCurves()[2] };
	CurveOwner->OnCurveChanged(ChangedCurves);
}

void SColorGradientEditor::OnCancelSelectedStopColorChange( FLinearColor PreviousColor )
{
	CurveOwner->ModifyOwner();
	EditedStop.SetColor( PreviousColor, *CurveOwner );
	TArray<FRichCurveEditInfo> ChangedCurves{ CurveOwner->GetCurves()[0], CurveOwner->GetCurves()[1], CurveOwner->GetCurves()[2] };
	CurveOwner->OnCurveChanged(ChangedCurves);
}

void SColorGradientEditor::OnBeginChangeAlphaValue()
{
	GEditor->BeginTransaction( LOCTEXT("ChangeGradientStopAlpha", "Change Gradient Stop Alpha") );
	CurveOwner->ModifyOwner();

	bDraggingAlphaValue = true;
}

void SColorGradientEditor::OnEndChangeAlphaValue( float NewValue )
{
	if( bDraggingAlphaValue )
	{
		GEditor->EndTransaction();
	}

	bDraggingAlphaValue = false;
}


void SColorGradientEditor::OnAlphaValueChanged( float NewValue )
{
	if( bDraggingAlphaValue )
	{
		// RGB is ignored in this case
		EditedStop.SetColor( FLinearColor( 0,0,0, NewValue ), *CurveOwner );
		TArray<FRichCurveEditInfo> ChangedCurves{ CurveOwner->GetCurves()[3] };
		CurveOwner->OnCurveChanged(ChangedCurves);
	}
}

void SColorGradientEditor::OnAlphaValueCommitted( float NewValue, ETextCommit::Type )
{
	if( !GEditor->IsTransactionActive() )
	{
		// Don't add a transaction if nothing has changed. Compare with the stop's own key, not the curve at its time.
		const TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();
		if (EditedStop.IsValidAlphaMark(Curves) && FMath::IsNearlyEqual(Curves[3].CurveToEdit->GetKeyValue(EditedStop.AlphaKeyHandle), NewValue))
		{
			return;
		}

		// Value was typed in, no transaction is active
		FScopedTransaction ChangeAlphaTransaction( LOCTEXT("ChangeGradientStopAlpha", "Change Gradient Stop Alpha") );
		CurveOwner->ModifyOwner();
		EditedStop.SetColor( FLinearColor( 0,0,0, NewValue ), *CurveOwner );
		TArray<FRichCurveEditInfo> ChangedCurves{ CurveOwner->GetCurves()[3] };
		CurveOwner->OnCurveChanged(ChangedCurves);
	}
	else
	{
		EditedStop.SetColor( FLinearColor( 0,0,0, NewValue ), *CurveOwner );
		TArray<FRichCurveEditInfo> ChangedCurves{ CurveOwner->GetCurves()[3] };
		CurveOwner->OnCurveChanged(ChangedCurves);
	}
}

void SColorGradientEditor::OnRemoveSelectedGradientStop()
{
	DeleteStop( SelectedStop );
}

void SColorGradientEditor::OnTimeValueCommited(float NewValue, ETextCommit::Type Type)
{
	if (bClampStopsToViewRange)
	{
		NewValue = FMath::Clamp(NewValue, ViewMinInput.Get(), ViewMaxInput.Get());
	}

	if (NewValue != EditedStop.GetTime(*CurveOwner) )
	{
		const bool bIsSelected = EditedStop == SelectedStop;

		FScopedTransaction Transaction(LOCTEXT("ChangeGradientStopTime", "Change Gradient Stop Time"));
		CurveOwner->ModifyOwner();
		EditedStop.SetTime(NewValue, *CurveOwner);
		CurveOwner->OnCurveChanged(CurveOwner->GetCurves());

		// Keep the selection on the stop that moved
		if (bIsSelected)
		{
			SelectedStop = EditedStop;
		}
	}
}

void SColorGradientEditor::GetGradientStopMarks( TArray<FGradientStopMark>& OutColorMarks, TArray<FGradientStopMark>& OutAlphaMarks ) const
{
	TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();

	check( Curves.Num() == 4 );

	// Find Gradient stops

	// Assume indices 0,1,2 hold R,G,B;
	const FRealCurve* RedCurve = Curves[0].CurveToEdit;
	const FRealCurve* GreenCurve = Curves[1].CurveToEdit;
	const FRealCurve* BlueCurve = Curves[2].CurveToEdit;
	const FRealCurve* AlphaCurve = Curves[3].CurveToEdit;

	// Pair each red key with a green and a blue key at exactly the same time that no other stop uses yet.
	// Two color stops can share a time (for a hard edge), so the first key at that time is not always the right one.
	struct FChannelKeys
	{
		TArray<FKeyHandle> Handles;
		TArray<float> Times;
		TBitArray<> Used;

		explicit FChannelKeys(const FRealCurve* Curve)
		{
			for (auto It = Curve->GetKeyHandleIterator(); It; ++It)
			{
				Handles.Add(*It);
				Times.Add(Curve->GetKeyTime(*It));
			}
			Used.Init(false, Handles.Num());
		}

		/** Takes the first unused key at exactly Time, or failing that the first unused key within a small tolerance */
		TOptional<FKeyHandle> Take(float Time)
		{
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				for (int32 Index = 0; Index < Handles.Num(); ++Index)
				{
					const bool bMatches = Pass == 0 ? Times[Index] == Time : FMath::IsNearlyEqual(Times[Index], Time, UE_KINDA_SMALL_NUMBER);
					if (!Used[Index] && bMatches)
					{
						Used[Index] = true;
						return Handles[Index];
					}
				}
			}
			return TOptional<FKeyHandle>();
		}
	};

	FChannelKeys GreenKeys(GreenCurve);
	FChannelKeys BlueKeys(BlueCurve);

	// Use the red curve to check the other color channels for keys at the same time
	for( auto It = RedCurve->GetKeyHandleIterator(); It; ++It )
	{
		FKeyHandle RedKeyHandle = *It;
		float Time = RedCurve->GetKeyTime( RedKeyHandle );

		const TOptional<FKeyHandle> GreenKeyHandle = GreenKeys.Take( Time );
		const TOptional<FKeyHandle> BlueKeyHandle = BlueKeys.Take( Time );

		if( GreenKeyHandle.IsSet() && BlueKeyHandle.IsSet() )
		{
			// each curve has a handle at the current time.  It can be a gradient stop
			OutColorMarks.Add( FGradientStopMark( Time, RedKeyHandle, GreenKeyHandle.GetValue(), BlueKeyHandle.GetValue() ) );
		}

	}

	// Add an alpha gradient stop mark for each alpha key
	for( auto It = AlphaCurve->GetKeyHandleIterator(); It; ++It )
	{
		FKeyHandle KeyHandle = *It;
		float Time = AlphaCurve->GetKeyTime( KeyHandle );
		OutAlphaMarks.Add( FGradientStopMark( Time, FKeyHandle(), FKeyHandle(), FKeyHandle(), KeyHandle ) );

	}
}

bool SColorGradientEditor::CanDeleteStop( const FGradientStopMark& InMark ) const
{
	if (!CurveOwner)
	{
		return false;
	}

	TArray<FGradientStopMark> ColorMarks;
	TArray<FGradientStopMark> AlphaMarks;
	GetGradientStopMarks(ColorMarks, AlphaMarks);

	const TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();
	if (InMark.IsValidAlphaMark(Curves))
	{
		return AlphaMarks.Num() > 1;
	}
	if (InMark.IsValidColorMark(Curves))
	{
		return ColorMarks.Num() > 1;
	}
	return false;
}

void SColorGradientEditor::DeleteStop( const FGradientStopMark& InMark )
{
	// Each row keeps at least one stop
	if (!CanDeleteStop(InMark))
	{
		return;
	}

	FScopedTransaction DeleteStopTrans( LOCTEXT("DeleteGradientStop", "Delete Gradient Stop") );
	CurveOwner->ModifyOwner();

	TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();

	FRealCurve* RedCurve = Curves[0].CurveToEdit;
	FRealCurve* GreenCurve = Curves[1].CurveToEdit;
	FRealCurve* BlueCurve = Curves[2].CurveToEdit;
	FRealCurve* AlphaCurve = Curves[3].CurveToEdit;

	const bool bWasSelected = InMark == SelectedStop;
	const bool bWasAlpha = InMark.IsValidAlphaMark( Curves );

	if( bWasAlpha )
	{
		AlphaCurve->DeleteKey( InMark.AlphaKeyHandle );
	}
	else if( InMark.IsValidColorMark( Curves ) )
	{
		RedCurve->DeleteKey( InMark.RedKeyHandle );
		GreenCurve->DeleteKey( InMark.GreenKeyHandle );
		BlueCurve->DeleteKey( InMark.BlueKeyHandle );
	}

	CurveOwner->OnCurveChanged(CurveOwner->GetCurves());

	// After removing the selected stop, select the first stop in its row
	if (bWasSelected)
	{
		SelectFirstStopInRow(bWasAlpha);
	}
}

FGradientStopMark SColorGradientEditor::AddStop( const FVector2f& Position, const FGeometry& MyGeometry, bool bColorStop, TOptional<FLinearColor> OptionalColor)
{
	FScopedTransaction AddStopTrans( LOCTEXT("AddGradientStop", "Add Gradient Stop") );

	CurveOwner->ModifyOwner();

	const bool bHideStops = ShouldHideStops();
	float NewStopTime = GeometrySolver->GetTimeForAbsolutePosition(MyGeometry, ViewMinInput.Get(), ViewMaxInput.Get(), bHideStops, Position);
	if (bClampStopsToViewRange)
	{
		NewStopTime = FMath::Clamp(NewStopTime, ViewMinInput.Get(), ViewMaxInput.Get());
	}

	TArray<FRichCurveEditInfo> Curves = CurveOwner->GetCurves();

	FGradientStopMark NewStop;
	NewStop.Time = NewStopTime;

	if( bColorStop )
	{
		FRealCurve* RedCurve = Curves[0].CurveToEdit;
		FRealCurve* GreenCurve = Curves[1].CurveToEdit;
		FRealCurve* BlueCurve = Curves[2].CurveToEdit;

		const float RValue = OptionalColor.IsSet() ? OptionalColor.GetValue().R : RedCurve->Eval(NewStopTime, 1.0f);
		const float GValue = OptionalColor.IsSet() ? OptionalColor.GetValue().G : GreenCurve->Eval(NewStopTime, 1.0f);
		const float BValue = OptionalColor.IsSet() ? OptionalColor.GetValue().B : BlueCurve->Eval(NewStopTime, 1.0f);

		NewStop.RedKeyHandle = RedCurve->AddKey( NewStopTime, RValue );
		NewStop.GreenKeyHandle = GreenCurve->AddKey( NewStopTime, GValue );
		NewStop.BlueKeyHandle = BlueCurve->AddKey( NewStopTime, BValue );
	}
	else
	{
		FRealCurve* AlphaCurve = Curves[3].CurveToEdit;
		const float AlphaValue = OptionalColor.IsSet() ? OptionalColor.GetValue().A : AlphaCurve->Eval(NewStopTime, 1.0f);
		NewStop.AlphaKeyHandle = AlphaCurve->AddKey( NewStopTime, AlphaValue );
	}

	CurveOwner->OnCurveChanged(CurveOwner->GetCurves());

	return NewStop;
}

void SColorGradientEditor::MoveStop( FGradientStopMark& Mark, float NewTime )
{
	CurveOwner->ModifyOwner();
	Mark.SetTime( NewTime, *CurveOwner );
	// we want to be able to pass ChangeType as an arg to OnCurveChanged for interactive drags, but OnCurveChanged doesn't take that
	// there are lots of implementations of OnCurveChanged so changing the function now is not great
	//	instead set a bool on the curve to indicate the next OnCurveChanged type
	CurveOwner->SetOnCurveChangedIsInteractive(bDraggingStop);
	CurveOwner->OnCurveChanged(CurveOwner->GetCurves());
	CurveOwner->SetOnCurveChangedIsInteractive(false);
}


#undef LOCTEXT_NAMESPACE
