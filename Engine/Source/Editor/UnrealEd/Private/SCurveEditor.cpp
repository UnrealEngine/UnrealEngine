// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "SCurveEditor.h"
#include "Fonts/SlateFontInfo.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SBoxPanel.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "Layout/WidgetPath.h"
#include "Framework/Application/MenuStack.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Textures/SlateIcon.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Notifications/SErrorText.h"
#include "Widgets/Input/SCheckBox.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Factories/Factory.h"
#include "Factories/CurveFactory.h"
#include "Editor.h"
#include "Curves/SimpleCurve.h"
#include "CurveEditorCommands.h"
#include "CurveEditorSettings.h"
#include "ScopedTransaction.h"
#include "Framework/Commands/GenericCommands.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Framework/Application/IInputProcessor.h"
#include "Widgets/Layout/SGridPanel.h"
#include "SGridLineSpacingList.h"
#include "Widgets/SFrameRatePicker.h"
#include "CommonFrameRates.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "MiniCurveEditor.h"
#include "Widgets/Input/STextEntryPopup.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "SCurveEditor"
 
DEFINE_LOG_CATEGORY(LogSCurveEditor);

const static FVector2f	CONST_KeySize		= FVector2f(11,11);
const static FVector2f	CONST_TangentSize	= FVector2f(7,7);
// Tangent handle size in the full editor style, as in the newer curve editor
const static FVector2f	CONST_FullTangentSize	= FVector2f(9,9);
const static FVector2f	CONST_CurveSize		= FVector2f(12,12);

// Framing margin as a fraction of the framed range. Keys are kept off the edges by CONST_CurveInset instead.
const static float		CONST_FitMargin		= 0.0f;
const static float		CONST_MinViewRange	= 0.01f;
const static float		CONST_DefaultZoomRange	= 1.0f;
const static float      CONST_KeyTangentOffset = 60.0f;

// Pixel inset between the edges of the view range and the edges of the curve area
const static float		CONST_CurveInset		= 12.0f;
// Gutters outside the curve area for the grid numbers
const static float		CONST_ValueGutterWidth	= 40.0f;
const static float		CONST_InputGutterHeight	= 16.0f;
// Height of the collapsed preview, and the width of its expand arrow. The preview is inset vertically so that collapsed curves
// stacked in a list (e.g. an array, or a struct of curves) have a visible gap between them.
const static float		CONST_CollapsedHeight		= 30.0f;
const static float		CONST_CollapsedVerticalPadding = 3.0f;
const static float		CONST_CollapsedArrowWidth	= 20.0f;
// Space between the shrinkable part of the header and the help icon
const static float		CONST_HeaderHelpPadding		= 4.0f;
// Border around the gradient editor (for color curves), laid over the bottom of the curve area
const static float		CONST_GradientBorderPadding	= 1.0f;
// The curve area is opaque so it looks the same in every host, whatever is behind it (the full editor style uses
// FStyleColors::Panel, as in the newer curve editor). The valid timeline range (0 to TimelineLength) is drawn slightly lighter.
const static FLinearColor	CONST_CurveAreaColor	= FLinearColor(0.012f, 0.012f, 0.012f, 1.0f);
const static FLinearColor	CONST_TimelineAreaTint	= FLinearColor(1.0f, 1.0f, 1.0f, 0.03f);

namespace UE::CurveEditor::Private
{
	struct FCollapsedState
	{
		bool bCollapsed = true;
	};

	/** Collapsed state by CollapsedStateKey, so it survives the host UI being rebuilt (e.g. on compile) for the rest of the session */
	static TMap<FString, FCollapsedState>& GetCollapsedStates()
	{
		static TMap<FString, FCollapsedState> CollapsedStates;
		return CollapsedStates;
	}

	/**
	 * Scroll latching for the mouse wheel. Curve editors usually sit inside something that scrolls (details panels, graphs,
	 * timelines), and without this, a scroll that moves a curve editor under the mouse turns into zooming it. A wheel gesture
	 * stays with whatever it started on: a curve editor only zooms if the previous wheel event zoomed it too, or if the wheel
	 * has been idle for a moment (so moving onto a curve and scrolling zooms straight away).
	 */
	class FWheelScrollLatch : public IInputProcessor
	{
	public:
		static FWheelScrollLatch& Get()
		{
			static TSharedPtr<FWheelScrollLatch> Instance;
			if (!Instance.IsValid())
			{
				Instance = MakeShared<FWheelScrollLatch>();
				if (FSlateApplication::IsInitialized())
				{
					FSlateApplication::Get().RegisterInputPreProcessor(Instance);
				}
			}
			return *Instance;
		}

		/** Whether this wheel event should zoom the editor, rather than continue the gesture for something else */
		bool ShouldZoom(const SCurveEditor* InEditor) const
		{
			return PreviousOwner == InEditor || CurrentTime - PreviousTime > LatchSeconds;
		}

		/** The editor zoomed for the current wheel event, so the rest of the gesture is its */
		void Claim(const SCurveEditor* InEditor)
		{
			CurrentOwner = InEditor;
		}

		//~ IInputProcessor
		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

		virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& InWheelEvent, const FPointerEvent* InGestureEvent) override
		{
			// Called before the event is routed to widgets
			PreviousTime = CurrentTime;
			PreviousOwner = CurrentOwner;
			CurrentTime = FPlatformTime::Seconds();
			CurrentOwner = nullptr;
			return false;
		}

		virtual const TCHAR* GetDebugName() const override { return TEXT("CurveEditorWheelScrollLatch"); }

	private:
		/** How long the wheel must be idle before a new gesture can start on a different widget */
		static constexpr double LatchSeconds = 0.3;

		double PreviousTime = -1.0e9;
		double CurrentTime = -1.0e9;
		/** Only compared, never dereferenced */
		const SCurveEditor* PreviousOwner = nullptr;
		const SCurveEditor* CurrentOwner = nullptr;
	};

	/** Live curve editors by CollapseGroupId, for collapsing or expanding a group together */
	static TMap<FString, TArray<TWeakPtr<SCurveEditor>>>& GetCollapseGroups()
	{
		static TMap<FString, TArray<TWeakPtr<SCurveEditor>>> CollapseGroups;
		return CollapseGroups;
	}
}


//////////////////////////////////////////////////////////////////////////
// SCurveEditor

void SCurveEditor::Construct(const FArguments& InArgs)
{
	CurveFactory = NULL;
	Commands = TSharedPtr< FUICommandList >(new FUICommandList);
	CurveOwner = NULL;
	
	// view input
	ViewMinInput = InArgs._ViewMinInput;
	ViewMaxInput = InArgs._ViewMaxInput;
	// data input - only used when it's set
	DataMinInput = InArgs._DataMinInput;
	DataMaxInput = InArgs._DataMaxInput;

	ViewMinOutput = InArgs._ViewMinOutput;
	ViewMaxOutput = InArgs._ViewMaxOutput;

	InputSnap = InArgs._InputSnap;
	OutputSnap = InArgs._OutputSnap;
	bInputSnappingEnabled = InArgs._InputSnappingEnabled;
	bOutputSnappingEnabled = InArgs._OutputSnappingEnabled;
	bShowTimeInFrames = InArgs._ShowTimeInFrames;

	bZoomToFitVertical = InArgs._ZoomToFitVertical;
	bZoomToFitHorizontal = InArgs._ZoomToFitHorizontal;
	DesiredSize = InArgs._DesiredSize;

	GridColor = InArgs._GridColor;

	bIsUsingSlider = false;
	bAllowAutoFrame = true;
	bRequireFocusToZoom = false;

	bIsPendingRebuilt = false;

	// if editor size is set, use it, otherwise, use default value
	if (DesiredSize.Get().IsZero())
	{
		DesiredSize.Set(FVector2D(128, 64));
	}

	TimelineLength = InArgs._TimelineLength;
	SetInputViewRangeHandler = InArgs._OnSetInputViewRange;
	SetOutputViewRangeHandler = InArgs._OnSetOutputViewRange;
	bDrawCurve = InArgs._DrawCurve;
	bHideUI = InArgs._HideUI;
	bAllowZoomOutput = InArgs._AllowZoomOutput;
	bAlwaysDisplayColorCurves = InArgs._AlwaysDisplayColorCurves;
	bAlwaysHideGradientEditor = InArgs._AlwaysHideGradientEditor;
	bShowZoomButtons = InArgs._ShowZoomButtons;
	bShowCurveSelector = InArgs._ShowCurveSelector;
	bShowExpandButton = InArgs._ShowExpandButton;
	OnExpand = InArgs._OnExpand;
	PopOutId = InArgs._PopOutId;
	bAllowCollapse = InArgs._AllowCollapse;
	OnCollapsedChanged = InArgs._OnCollapsedChanged;
	bStartCollapsed = InArgs._StartCollapsed;
	bFullEditorStyle = InArgs._FullEditorStyle;
	DefaultOutputSnap = OutputSnap.Get();
	// Make sure the wheel latch sees wheel events before any reach us
	UE::CurveEditor::Private::FWheelScrollLatch::Get();
	CollapseGroupId = InArgs._CollapseGroupId;
	OnSetGroupRowsExpanded = InArgs._OnSetGroupRowsExpanded;
	if (!CollapseGroupId.IsEmpty())
	{
		UE::CurveEditor::Private::GetCollapseGroups().FindOrAdd(CollapseGroupId).Add(SharedThis(this));
	}
	CollapsedStateKey = InArgs._CollapsedStateId.IsEmpty() ? PopOutId : InArgs._CollapsedStateId;
	bCollapsed = bAllowCollapse && bStartCollapsed;
	RestoreCollapsedState();
	bDrawInputGridNumbers = InArgs._ShowInputGridNumbers;
	bDrawOutputGridNumbers = InArgs._ShowOutputGridNumbers;
	bAreCurvesVisible = InArgs._AreCurvesVisible;
	SetAreCurvesVisibleHandler = InArgs._OnSetAreCurvesVisible;

	OnCreateAsset = InArgs._OnCreateAsset;

	DragState = EDragState::None;
	DragThreshold = 4;

	MovementAxisLock = EMovementAxisLock::None;

	TransactionIndex = -1;

	ReduceTolerance = 0.001f;

	Settings = GetMutableDefault<UCurveEditorSettings>();

	Commands->MapAction(FGenericCommands::Get().Undo,
		FExecuteAction::CreateSP(this, &SCurveEditor::UndoAction));

	Commands->MapAction(FGenericCommands::Get().Redo,
		FExecuteAction::CreateSP(this, &SCurveEditor::RedoAction));

	Commands->MapAction(FCurveEditorCommands::Get().ZoomToFitHorizontal,
		FExecuteAction::CreateSP(this, &SCurveEditor::ZoomToFitHorizontal, false));

	Commands->MapAction(FCurveEditorCommands::Get().ZoomToFitVertical,
		FExecuteAction::CreateSP(this, &SCurveEditor::ZoomToFitVertical, false));

	Commands->MapAction(FCurveEditorCommands::Get().ZoomToFit,
		FExecuteAction::CreateSP(this, &SCurveEditor::ZoomToFit, false));

	Commands->MapAction(FCurveEditorCommands::Get().ZoomToFitAll,
		FExecuteAction::CreateSP(this, &SCurveEditor::ZoomToFit, true));

	Commands->MapAction(FCurveEditorCommands::Get().ToggleInputSnapping,
		FExecuteAction::CreateSP(this, &SCurveEditor::ToggleInputSnapping),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsInputSnappingEnabled));

	Commands->MapAction(FCurveEditorCommands::Get().ToggleOutputSnapping,
		FExecuteAction::CreateSP(this, &SCurveEditor::ToggleOutputSnapping),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsOutputSnappingEnabled));

	// Interpolation
	Commands->MapAction(FCurveEditorCommands::Get().InterpolationConstant,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectInterpolationMode, RCIM_Constant, RCTM_Auto),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsInterpolationModeSelected, RCIM_Constant, RCTM_Auto));

	Commands->MapAction(FCurveEditorCommands::Get().InterpolationLinear,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectInterpolationMode, RCIM_Linear, RCTM_Auto),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsInterpolationModeSelected, RCIM_Linear, RCTM_Auto));

	Commands->MapAction(FCurveEditorCommands::Get().InterpolationCubicAuto,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectInterpolationMode, RCIM_Cubic, RCTM_Auto),
		FCanExecuteAction::CreateSP(this, &SCurveEditor::HasRichCurves),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsInterpolationModeSelected, RCIM_Cubic, RCTM_Auto));

	Commands->MapAction(FCurveEditorCommands::Get().InterpolationCubicSmartAuto,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectInterpolationMode, RCIM_Cubic, RCTM_SmartAuto),
		FCanExecuteAction::CreateSP(this, &SCurveEditor::HasRichCurves),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsInterpolationModeSelected, RCIM_Cubic, RCTM_SmartAuto));

	Commands->MapAction(FCurveEditorCommands::Get().InterpolationCubicUser,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectInterpolationMode, RCIM_Cubic, RCTM_User),
		FCanExecuteAction::CreateSP(this, &SCurveEditor::HasRichCurves),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsInterpolationModeSelected, RCIM_Cubic, RCTM_User));

	Commands->MapAction(FCurveEditorCommands::Get().InterpolationCubicBreak,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectInterpolationMode, RCIM_Cubic, RCTM_Break),
		FCanExecuteAction::CreateSP(this, &SCurveEditor::HasRichCurves),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsInterpolationModeSelected, RCIM_Cubic, RCTM_Break));

	// Tangents
	Commands->MapAction(FCurveEditorCommands::Get().FlattenTangents,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnFlattenOrStraightenTangents, true),
		FCanExecuteAction::CreateSP(this, &SCurveEditor::HasRichCurves));

	Commands->MapAction(FCurveEditorCommands::Get().StraightenTangents,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnFlattenOrStraightenTangents, false),
		FCanExecuteAction::CreateSP(this, &SCurveEditor::HasRichCurves));

	// Bake and reduce
	Commands->MapAction(FCurveEditorCommands::Get().BakeCurve,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnBakeCurve));

	Commands->MapAction(FCurveEditorCommands::Get().ReduceCurve,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnReduceCurve));

	// Pre infinity extrapolation
	Commands->MapAction(FCurveEditorCommands::Get().SetPreInfinityExtrapCycle,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPreInfinityExtrap, RCCE_Cycle),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPreInfinityExtrapSelected, RCCE_Cycle));

	Commands->MapAction(FCurveEditorCommands::Get().SetPreInfinityExtrapCycleWithOffset,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPreInfinityExtrap, RCCE_CycleWithOffset),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPreInfinityExtrapSelected, RCCE_CycleWithOffset));

	Commands->MapAction(FCurveEditorCommands::Get().SetPreInfinityExtrapOscillate,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPreInfinityExtrap, RCCE_Oscillate),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPreInfinityExtrapSelected, RCCE_Oscillate));

	Commands->MapAction(FCurveEditorCommands::Get().SetPreInfinityExtrapLinear,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPreInfinityExtrap, RCCE_Linear),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPreInfinityExtrapSelected, RCCE_Linear));

	Commands->MapAction(FCurveEditorCommands::Get().SetPreInfinityExtrapConstant,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPreInfinityExtrap, RCCE_Constant),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPreInfinityExtrapSelected, RCCE_Constant));

	// Post infinity extrapolation
	Commands->MapAction(FCurveEditorCommands::Get().SetPostInfinityExtrapCycle,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPostInfinityExtrap, RCCE_Cycle),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPostInfinityExtrapSelected, RCCE_Cycle));

	Commands->MapAction(FCurveEditorCommands::Get().SetPostInfinityExtrapCycleWithOffset,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPostInfinityExtrap, RCCE_CycleWithOffset),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPostInfinityExtrapSelected, RCCE_CycleWithOffset));

	Commands->MapAction(FCurveEditorCommands::Get().SetPostInfinityExtrapOscillate,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPostInfinityExtrap, RCCE_Oscillate),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPostInfinityExtrapSelected, RCCE_Oscillate));

	Commands->MapAction(FCurveEditorCommands::Get().SetPostInfinityExtrapLinear,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPostInfinityExtrap, RCCE_Linear),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPostInfinityExtrapSelected, RCCE_Linear));

	Commands->MapAction(FCurveEditorCommands::Get().SetPostInfinityExtrapConstant,
		FExecuteAction::CreateSP(this, &SCurveEditor::OnSelectPostInfinityExtrap, RCCE_Constant),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SCurveEditor::IsPostInfinityExtrapSelected, RCCE_Constant));

	// Tangent Visibility
	Commands->MapAction(FCurveEditorCommands::Get().SetAllTangentsVisibility,
		FExecuteAction::CreateLambda( [this]{ Settings->SetTangentVisibility( ECurveEditorTangentVisibility::AllTangents ); } ),
		FCanExecuteAction::CreateLambda( []{ return true; } ),
		FIsActionChecked::CreateLambda( [this]{ return Settings->GetTangentVisibility() == ECurveEditorTangentVisibility::AllTangents; } ) );

	Commands->MapAction(FCurveEditorCommands::Get().SetUserTangentsVisibility,
		FExecuteAction::CreateLambda( [this]{ Settings->SetTangentVisibility( ECurveEditorTangentVisibility::UserTangents ); } ),
		FCanExecuteAction::CreateLambda( []{ return true; } ),
		FIsActionChecked::CreateLambda( [this]{ return Settings->GetTangentVisibility() == ECurveEditorTangentVisibility::UserTangents; } ) );
	
	Commands->MapAction(FCurveEditorCommands::Get().SetSelectedKeysTangentVisibility,
		FExecuteAction::CreateLambda( [this]{ Settings->SetTangentVisibility( ECurveEditorTangentVisibility::SelectedKeys ); } ),
		FCanExecuteAction::CreateLambda( []{ return true; } ),
		FIsActionChecked::CreateLambda( [this]{ return Settings->GetTangentVisibility() == ECurveEditorTangentVisibility::SelectedKeys; } ) );

	Commands->MapAction(FCurveEditorCommands::Get().SetNoTangentsVisibility,
		FExecuteAction::CreateLambda( [this]{ Settings->SetTangentVisibility( ECurveEditorTangentVisibility::NoTangents ); } ),
		FCanExecuteAction::CreateLambda( []{ return true; } ),
		FIsActionChecked::CreateLambda( [this]{ return Settings->GetTangentVisibility() == ECurveEditorTangentVisibility::NoTangents; } ) );

	Commands->MapAction(FCurveEditorCommands::Get().ToggleAutoFrameCurveEditor,
		FExecuteAction::CreateLambda( [this]{ Settings->SetAutoFrameCurveEditor( !Settings->GetAutoFrameCurveEditor() ); } ),
		FCanExecuteAction::CreateLambda( []{ return true; } ),
		FIsActionChecked::CreateLambda( [this]{ return Settings->GetAutoFrameCurveEditor(); } ) );

	Commands->MapAction(FCurveEditorCommands::Get().ToggleShowCurveEditorCurveToolTips,
		FExecuteAction::CreateLambda( [this]{ 
		Settings->SetShowCurveEditorCurveToolTips( !Settings->GetShowCurveEditorCurveToolTips() ); 
		if (!Settings->GetShowCurveEditorCurveToolTips())
		{
			CurveToolTip.Reset();
			SetToolTip(CurveToolTip);
		} } ),
		FCanExecuteAction::CreateLambda( []{ return true; } ),
		FIsActionChecked::CreateLambda( [this]{ return Settings->GetShowCurveEditorCurveToolTips(); } ) );

	FCoreUObjectDelegates::OnPackageReloaded.AddSP(this, &SCurveEditor::HandlePackageReloaded);

	SAssignNew(WarningMessageText, SErrorText);

	TSharedRef<SBox> CurveSelector = SNew(SBox)
		.VAlign(VAlign_Top)
		.Visibility(this, &SCurveEditor::GetCurveSelectorVisibility)
		[
			CreateCurveSelectionWidget()
		];

	CurveSelectionWidget = CurveSelector;

	InputAxisName = InArgs._XAxisName.IsSet() ? FText::FromString(InArgs._XAxisName.GetValue()) : LOCTEXT("Time", "Time");
	InputFrameAxisName = InArgs._XAxisName.IsSet() ? FText::FromString(InArgs._XAxisName.GetValue()) : LOCTEXT("Frame", "Frame");
	OutputAxisName = InArgs._YAxisName.IsSet() ? FText::FromString(InArgs._YAxisName.GetValue()) : LOCTEXT("Value", "Value");

	ChildSlot
	[
		SNew(SOverlay)

		// Collapsed: just an expand arrow; the curve preview is painted next to it in OnPaint
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(CONST_CollapsedArrowWidth)
			.Visibility_Lambda([this]() { return bCollapsed ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				MakeCollapseArrow("TreeArrow_Collapsed", LOCTEXT("ExpandCurveEditorTooltip", "Expand the curve editor\nShift+click: expand all the curves here\nRight-click: more options"))
			]
		]

		// Expanded: the full editor
		+ SOverlay::Slot()
		[
			SNew( SVerticalBox )
			.Visibility_Lambda([this]() { return bCollapsed ? EVisibility::Collapsed : EVisibility::Visible; })
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SAssignNew(HeaderWidget, SBox)
				[
					CreateHeader()
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SOverlay)
				// The curves themselves are painted in OnPaint into this area; the curve selector floats over its top left
				+ SOverlay::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Top)
				.Padding(FMargin(CONST_ValueGutterWidth + 6.0f, 6.0f, 0.0f, 0.0f))
				[
					SNew(SBox)
					.Visibility( this, &SCurveEditor::GetCurveAreaVisibility )
					[
						CurveSelector
					]
				]
				// Color curves: the gradient editor, over the bottom of the curve area and sharing its time axis
				+ SOverlay::Slot()
				.VAlign(VAlign_Bottom)
				.Padding(TAttribute<FMargin>::CreateSP(this, &SCurveEditor::GetGradientEditorPadding))
				[
					SNew( SBorder )
					.Visibility( this, &SCurveEditor::GetColorGradientVisibility )
					.BorderImage( FAppStyle::GetBrush("ToolPanel.GroupBorder") )
					.BorderBackgroundColor( FLinearColor( .8f, .8f, .8f, .60f ) )
					.Padding(CONST_GradientBorderPadding)
					[
						SAssignNew( GradientViewer, SColorGradientEditor )
						.ViewMinInput( this, &SCurveEditor::GetGradientViewMinInput )
						.ViewMaxInput( this, &SCurveEditor::GetGradientViewMaxInput )
						.IsEditingEnabled( this, &SCurveEditor::IsEditingEnabled )
					]
				]
			]
		]
	];

	if (GEditor != NULL)
	{
		GEditor->RegisterForUndo(this);
	}

	FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SCurveEditor::OnObjectPropertyChanged);
}

FText SCurveEditor::GetIsCurveVisibleToolTip(TSharedPtr<FCurveViewModel> CurveViewModel) const
{
	return CurveViewModel->bIsVisible ?
		FText::Format(LOCTEXT("HideFormat", "Hide {0} curve"), FText::FromName(CurveViewModel->CurveInfo.CurveName)) :
		FText::Format(LOCTEXT("ShowFormat", "Show {0} curve"), FText::FromName(CurveViewModel->CurveInfo.CurveName));
}

ECheckBoxState SCurveEditor::IsCurveVisible(TSharedPtr<FCurveViewModel> CurveViewModel) const
{
	return CurveViewModel->bIsVisible ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCurveEditor::OnCurveIsVisibleChanged(ECheckBoxState NewCheckboxState, TSharedPtr<FCurveViewModel> CurveViewModel)
{
	if (NewCheckboxState == ECheckBoxState::Checked)
	{
		CurveViewModel->bIsVisible = true;
	}
	else
	{
		CurveViewModel->bIsVisible = false;
		RemoveCurveKeysFromSelection(CurveViewModel);
	}
}

FText SCurveEditor::GetIsCurveLockedToolTip(TSharedPtr<FCurveViewModel> CurveViewModel) const
{
	return CurveViewModel->bIsLocked ?
		FText::Format(LOCTEXT("UnlockFormat", "Unlock {0} curve for editing"), FText::FromName(CurveViewModel->CurveInfo.CurveName)) :
		FText::Format(LOCTEXT("LockFormat", "Lock {0} curve for editing"), FText::FromName(CurveViewModel->CurveInfo.CurveName));
}

ECheckBoxState SCurveEditor::IsCurveLocked(TSharedPtr<FCurveViewModel> CurveViewModel) const
{
	return CurveViewModel->bIsLocked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCurveEditor::OnCurveIsLockedChanged(ECheckBoxState NewCheckboxState, TSharedPtr<FCurveViewModel> CurveViewModel)
{
	if (NewCheckboxState == ECheckBoxState::Checked)
	{
		CurveViewModel->bIsLocked = true;
		RemoveCurveKeysFromSelection(CurveViewModel);
	}
	else
	{
		CurveViewModel->bIsLocked = false;
	}
}

void SCurveEditor::RemoveCurveKeysFromSelection(TSharedPtr<FCurveViewModel> CurveViewModel)
{
	TArray<FSelectedCurveKey> SelectedKeysForLockedCurve;
	for (auto SelectedKey : SelectedKeys)
	{
		if (SelectedKey.Curve == CurveViewModel->CurveInfo.CurveToEdit)
		{
			SelectedKeysForLockedCurve.Add(SelectedKey);
		}
	}
	for (auto KeyToDeselect : SelectedKeysForLockedCurve)
	{
		RemoveFromKeySelection(KeyToDeselect);
	}
}

FText SCurveEditor::GetCurveToolTipNameText() const
{
	return CurveToolTipNameText;
}

FText SCurveEditor::GetCurveToolTipInputText() const
{
	return CurveToolTipInputText;
}

FText SCurveEditor::GetCurveToolTipOutputText() const
{
	return CurveToolTipOutputText;
}

FText SCurveEditor::GetInputAxisName() const
{
	return ShowTimeInFrames() ? InputFrameAxisName : InputAxisName;
}

//////////////////////////////////////////////////////////////////////////
// Pop-out editor

/**
 * Curve owner used by the pop-out editor window. It owns copies of the curves so the window can outlive the widget
 * (and curve owner) that opened it - e.g. a graph pin or details row that gets rebuilt when an asset recompiles.
 * Edits are forwarded to the currently attached source owner. Hosts that pass the same PopOutId re-attach when they
 * are recreated; while no source is attached the pop-out is read only.
 */
class FCurveEditorPopOutProxy : public FCurveOwnerInterface, public TSharedFromThis<FCurveEditorPopOutProxy>
{
public:
	explicit FCurveEditorPopOutProxy(FCurveOwnerInterface* InSource, bool bInSourceCanEdit)
	{
		for (const FRichCurveEditInfo& Info : InSource->GetCurves())
		{
			FRichCurve& Curve = Curves.AddDefaulted_GetRef();
			Curve = *static_cast<const FRichCurve*>(Info.CurveToEdit);
			CurveNames.Add(Info.CurveName);
			CurveColors.Add(InSource->GetCurveColor(Info));
		}
		bIsLinearColorCurve = InSource->IsLinearColorCurve();
		Attach(InSource, bInSourceCanEdit);
	}

	void Attach(FCurveOwnerInterface* InSource, bool bInSourceCanEdit)
	{
		Source = InSource;
		bSourceCanEdit = bInSourceCanEdit;
		SyncFromSource();
	}

	void Detach(FCurveOwnerInterface* InSource)
	{
		if (Source == InSource)
		{
			Source = nullptr;
		}
	}

	/** The pop-out window showing this proxy */
	TWeakPtr<SWindow> Window;

	/** Called when a sync replaced a curve's keys rather than updating them in place, so key handles held for it (e.g. a selection) are stale */
	FSimpleDelegate OnKeysReplaced;

	bool IsAttached() const { return Source != nullptr; }
	bool CanEdit() const { return Source != nullptr && bSourceCanEdit; }

	/** Pulls changes made through the source (inline edits, undo, recompiles) into our copies */
	void SyncFromSource()
	{
		if (!Source)
		{
			return;
		}

		TArray<FRichCurveEditInfo> SourceCurves = Source->GetCurves();
		if (SourceCurves.Num() != Curves.Num())
		{
			// A different shape of owner - can't map curves, so stop editing it
			Source = nullptr;
			return;
		}

		bool bReplacedKeys = false;
		for (int32 Index = 0; Index < Curves.Num(); ++Index)
		{
			const FRichCurve& SourceCurve = *static_cast<const FRichCurve*>(SourceCurves[Index].CurveToEdit);
			bReplacedKeys |= CopyCurvePreservingHandles(SourceCurve, Curves[Index]);
		}

		if (bReplacedKeys)
		{
			OnKeysReplaced.ExecuteIfBound();
		}
	}

	//~ FCurveOwnerInterface
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual TArray<FRichCurveEditInfoConst> GetCurves() const override
	{
		TArray<FRichCurveEditInfoConst> Infos;
		for (int32 Index = 0; Index < Curves.Num(); ++Index)
		{
			Infos.Add(FRichCurveEditInfoConst(&Curves[Index], CurveNames[Index]));
		}
		return Infos;
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	virtual void GetCurves(TAdderReserverRef<FRichCurveEditInfoConst> OutCurves) const override
	{
		for (int32 Index = 0; Index < Curves.Num(); ++Index)
		{
			OutCurves.Add(FRichCurveEditInfoConst(&Curves[Index], CurveNames[Index]));
		}
	}

	virtual TArray<FRichCurveEditInfo> GetCurves() override
	{
		TArray<FRichCurveEditInfo> Infos;
		for (int32 Index = 0; Index < Curves.Num(); ++Index)
		{
			Infos.Add(FRichCurveEditInfo(&Curves[Index], CurveNames[Index]));
		}
		return Infos;
	}

	// Edits only reach the source while it is editable. The editor's commands (e.g. the Curve menu's extrapolation entries)
	// don't all check whether editing is enabled, so a read-only pop-out can still change our copies; the next sync reverts them.
	virtual void ModifyOwner() override
	{
		if (Source && bSourceCanEdit)
		{
			Source->ModifyOwner();
		}
	}

	virtual TArray<const UObject*> GetOwners() const override
	{
		return Source ? Source->GetOwners() : TArray<const UObject*>();
	}

	virtual void MakeTransactional() override
	{
		if (Source)
		{
			Source->MakeTransactional();
		}
	}

	virtual void OnCurveChanged(const TArray<FRichCurveEditInfo>& ChangedCurveEditInfos) override
	{
		if (!Source || !bSourceCanEdit)
		{
			return;
		}

		TArray<FRichCurveEditInfo> SourceCurves = Source->GetCurves();
		if (SourceCurves.Num() != Curves.Num())
		{
			return;
		}

		// Some edits (e.g. setting interpolation) report an empty list, meaning "something changed": push every curve
		TArray<FRichCurveEditInfo> ChangedSourceCurves;
		for (int32 Index = 0; Index < Curves.Num(); ++Index)
		{
			const bool bChanged = ChangedCurveEditInfos.IsEmpty()
				|| ChangedCurveEditInfos.ContainsByPredicate([this, Index](const FRichCurveEditInfo& Info) { return Info.CurveToEdit == &Curves[Index]; });
			if (bChanged)
			{
				*static_cast<FRichCurve*>(SourceCurves[Index].CurveToEdit) = Curves[Index];
				ChangedSourceCurves.Add(SourceCurves[Index]);
			}
		}

		// Pass on an empty list as-is, since owners may treat it differently from a full list
		Source->OnCurveChanged(ChangedCurveEditInfos.IsEmpty() ? TArray<FRichCurveEditInfo>() : ChangedSourceCurves);
	}

	virtual void SetOnCurveChangedIsInteractive(bool bInteractive) override
	{
		if (Source)
		{
			Source->SetOnCurveChangedIsInteractive(bInteractive);
		}
	}

	virtual bool IsValidCurve(FRichCurveEditInfo CurveInfo) override
	{
		return IndexOfCurve(CurveInfo.CurveToEdit) != INDEX_NONE;
	}

	virtual FLinearColor GetCurveColor(FRichCurveEditInfo CurveInfo) const override
	{
		const int32 Index = IndexOfCurve(CurveInfo.CurveToEdit);
		return CurveColors.IsValidIndex(Index) ? CurveColors[Index] : FCurveOwnerInterface::GetCurveColor(CurveInfo);
	}

	// Color curves: the gradient editor and its color keys go through these. Forward to the source while attached (a curve
	// asset applies its hue/saturation adjustments, which we can't reproduce); while detached, evaluate our own copies.
	virtual bool IsLinearColorCurve() const override
	{
		return bIsLinearColorCurve;
	}

	virtual FLinearColor GetLinearColorValue(float InTime) const override
	{
		return Source ? Source->GetLinearColorValue(InTime) : EvalLocalColor(InTime);
	}

	virtual FLinearColor GetClampedLinearColorValue(float InTime) const override
	{
		return Source ? Source->GetClampedLinearColorValue(InTime) : EvalLocalColor(InTime).GetClamped();
	}

	virtual bool HasAnyAlphaKeys() const override
	{
		return Source ? Source->HasAnyAlphaKeys() : (Curves.IsValidIndex(3) && Curves[3].GetNumKeys() > 0);
	}

private:
	int32 IndexOfCurve(const FRealCurve* InCurve) const
	{
		for (int32 Index = 0; Index < Curves.Num(); ++Index)
		{
			if (&Curves[Index] == InCurve)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	/** RGBA from our copies, as FRuntimeCurveLinearColor evaluates them: alpha is 1 when the alpha curve has no keys */
	FLinearColor EvalLocalColor(float InTime) const
	{
		if (!bIsLinearColorCurve || Curves.Num() < 4)
		{
			return FLinearColor::Black;
		}
		return FLinearColor(Curves[0].Eval(InTime), Curves[1].Eval(InTime), Curves[2].Eval(InTime), Curves[3].GetNumKeys() > 0 ? Curves[3].Eval(InTime) : 1.0f);
	}

	/**
	 * Copies InSource into InOutDest. Sources such as graph pins re-create their curve (and its key handles) whenever
	 * they re-read their value, so when the key count matches the keys are copied in place to keep the pop-out's
	 * key selection valid. Returns true if the key count differed and the keys (and their handles) were replaced instead.
	 */
	static bool CopyCurvePreservingHandles(const FRichCurve& InSource, FRichCurve& InOutDest)
	{
		const TArray<FRichCurveKey>& SourceKeys = InSource.GetConstRefOfKeys();
		if (SourceKeys.Num() != InOutDest.GetNumKeys())
		{
			InOutDest = InSource;
			return true;
		}

		int32 KeyIndex = 0;
		for (auto It = InOutDest.GetKeyHandleIterator(); It; ++It, ++KeyIndex)
		{
			FRichCurveKey& DestKey = InOutDest.GetKey(*It);
			if (!(DestKey == SourceKeys[KeyIndex]))
			{
				DestKey = SourceKeys[KeyIndex];
			}
		}
		InOutDest.PreInfinityExtrap = InSource.PreInfinityExtrap;
		InOutDest.PostInfinityExtrap = InSource.PostInfinityExtrap;
		InOutDest.SetDefaultValue(InSource.GetDefaultValue());
		return false;
	}

	TArray<FRichCurve> Curves;
	TArray<FName> CurveNames;
	TArray<FLinearColor> CurveColors;
	FCurveOwnerInterface* Source = nullptr;
	bool bSourceCanEdit = true;
	bool bIsLinearColorCurve = false;
};

namespace UE::CurveEditor::Private
{
	/** Open pop-outs by host-provided id, so recreated hosts can re-attach to them */
	static TMap<FString, TWeakPtr<FCurveEditorPopOutProxy>>& GetPopOutRegistry()
	{
		static TMap<FString, TWeakPtr<FCurveEditorPopOutProxy>> Registry;
		return Registry;
	}
}

/** Content of the pop-out window: an SCurveEditor on the proxy, kept in sync with the proxy's source */
class SCurveEditorPopOut : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCurveEditorPopOut) {}
		SLATE_ARGUMENT(TOptional<FString>, XAxisName)
		SLATE_ARGUMENT(TOptional<FString>, YAxisName)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FCurveEditorPopOutProxy>& InProxy)
	{
		Proxy = InProxy;

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(0.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SAssignNew(Editor, SCurveEditor)
					.ViewMinInput(0.0f)
					.ViewMaxInput(1.0f)
					.TimelineLength(0.0f)
					.XAxisName(InArgs._XAxisName)
					.YAxisName(InArgs._YAxisName)
					.HideUI(false)
					.AlwaysDisplayColorCurves(true)
					.ShowExpandButton(false)
					.AllowCollapse(false)
					.FullEditorStyle(true)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(6.0f, 4.0f)
				[
					SNew(STextBlock)
					.Visibility_Lambda([this]() { return Proxy->IsAttached() ? EVisibility::Collapsed : EVisibility::Visible; })
					.Text(LOCTEXT("PopOutDetached", "The curve's source is not currently available, so this window is read only. It will become editable again if the source is reopened."))
					.AutoWrapText(true)
				]
			]
		];

		bCanEdit = Proxy->CanEdit();
		Editor->SetCurveOwner(Proxy.Get(), bCanEdit);

		// A sync that replaces keys (the host added or removed one) invalidates the handles in the editor's selection
		Proxy->OnKeysReplaced.BindSP(Editor.ToSharedRef(), &SCurveEditor::ValidateSelection);
	}

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
	{
		Proxy->SyncFromSource();

		if (bCanEdit != Proxy->CanEdit())
		{
			bCanEdit = Proxy->CanEdit();
			Editor->SetCurveOwner(Proxy.Get(), bCanEdit);
		}
	}

private:
	TSharedPtr<FCurveEditorPopOutProxy> Proxy;
	TSharedPtr<SCurveEditor> Editor;
	bool bCanEdit = false;
};

SCurveEditor::~SCurveEditor()
{
	if (GEditor != NULL)
	{
		GEditor->UnregisterForUndo(this);
	}

	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);

	// The pop-out stays open, but our curve owner may not outlive us
	DetachPopOut();

	// Our entry in the group has already expired, as have those of any other destroyed members
	if (!CollapseGroupId.IsEmpty())
	{
		TMap<FString, TArray<TWeakPtr<SCurveEditor>>>& Groups = UE::CurveEditor::Private::GetCollapseGroups();
		if (TArray<TWeakPtr<SCurveEditor>>* Group = Groups.Find(CollapseGroupId))
		{
			Group->RemoveAll([](const TWeakPtr<SCurveEditor>& Member) { return !Member.IsValid(); });
			if (Group->IsEmpty())
			{
				Groups.Remove(CollapseGroupId);
			}
		}
	}
}

void SCurveEditor::DetachPopOut()
{
	if (TSharedPtr<FCurveEditorPopOutProxy> Proxy = AttachedPopOut.Pin())
	{
		Proxy->Detach(CurveOwner);
	}
	AttachedPopOut.Reset();
}

void SCurveEditor::AttachToExistingPopOut()
{
	if (!PopOutId.IsEmpty() && CurveOwner)
	{
		if (TSharedPtr<FCurveEditorPopOutProxy> Proxy = UE::CurveEditor::Private::GetPopOutRegistry().FindRef(PopOutId).Pin())
		{
			Proxy->Attach(CurveOwner, bCanEditTrack);
			AttachedPopOut = Proxy;
		}
	}
}

//////////////////////////////////////////////////////////////////////////
// Header

TSharedRef<SWidget> SCurveEditor::MakeHeaderButton(TSharedRef<SWidget> InContent, const FText& InToolTip, FOnClicked InOnClicked)
{
	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ToolTipText(InToolTip)
		.OnClicked(InOnClicked)
		.ContentPadding(FMargin(3.0f, 2.0f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			InContent
		];
}

TSharedRef<SWidget> SCurveEditor::MakeHeaderIcon(const FName& InIconName)
{
	// 16px tall, keeping the icon's aspect ratio (e.g. the narrow vertical ellipsis)
	const FSlateBrush* Brush = FAppStyle::GetBrush(InIconName);
	const FVector2f ImageSize = Brush ? FVector2f(Brush->GetImageSize()) : FVector2f(16.0f, 16.0f);
	const float Width = ImageSize.Y > 0.0f ? 16.0f * ImageSize.X / ImageSize.Y : 16.0f;

	return SNew(SImage)
		.Image(Brush)
		.DesiredSizeOverride(FVector2D(Width, 16.0f))
		.ColorAndOpacity(FSlateColor::UseForeground());
}

TSharedRef<SWidget> SCurveEditor::AddHeaderItem(TSharedRef<SWidget> InContent, EHeaderShrinkStage InStage, float InMinWidth, const FMargin& InPadding,
	int32 InHideOrder, const FText& InMenuLabel, FName InMenuIcon, FSimpleDelegate InMenuAction)
{
	const int32 Index = HeaderItems.Num();
	FHeaderItem& Item = HeaderItems.AddDefaulted_GetRef();
	Item.Stage = InStage;
	Item.MinWidth = InMinWidth;
	Item.Padding = InPadding.GetTotalSpaceAlong<Orient_Horizontal>();
	Item.Content = InContent;
	Item.HideOrder = InHideOrder;
	Item.MenuLabel = InMenuLabel;
	Item.MenuIcon = InMenuIcon;
	Item.MenuAction = InMenuAction;

	return SNew(SBox)
		.WidthOverride(TAttribute<FOptionalSize>::CreateSP(this, &SCurveEditor::GetHeaderItemWidth, Index))
		.Visibility(TAttribute<EVisibility>::CreateSP(this, &SCurveEditor::GetHeaderItemVisibility, Index))
		.Padding(InPadding)
		.VAlign(VAlign_Center)
		.Clipping(EWidgetClipping::ClipToBounds)
		[
			InContent
		];
}

void SCurveEditor::EnsureHeaderLayout() const
{
	if (HeaderLayoutFrame != GFrameCounter)
	{
		HeaderLayoutFrame = GFrameCounter;
		ComputeHeaderLayout();
	}
}

FOptionalSize SCurveEditor::GetHeaderItemWidth(int32 InIndex) const
{
	EnsureHeaderLayout();
	return HeaderItemWidths.IsValidIndex(InIndex) ? FOptionalSize(HeaderItemWidths[InIndex]) : FOptionalSize();
}

EVisibility SCurveEditor::GetHeaderItemVisibility(int32 InIndex) const
{
	EnsureHeaderLayout();
	return HeaderItemHidden.IsValidIndex(InIndex) && HeaderItemHidden[InIndex] ? EVisibility::Collapsed : EVisibility::Visible;
}

void SCurveEditor::ComputeHeaderLayout() const
{
	HeaderItemWidths.SetNum(HeaderItems.Num());
	HeaderItemHidden.Init(false, HeaderItems.Num());

	float TotalDesired = 0.0f;
	TArray<float, TInlineAllocator<16>> Desired;
	for (const FHeaderItem& Item : HeaderItems)
	{
		const bool bVisible = Item.Content.IsValid() && Item.Content->GetVisibility() != EVisibility::Collapsed;
		const float Width = bVisible ? Item.Content->GetDesiredSize().X + Item.Padding : 0.0f;
		Desired.Add(Width);
		TotalDesired += Width;
	}

	for (int32 Index = 0; Index < HeaderItems.Num(); ++Index)
	{
		HeaderItemWidths[Index] = Desired[Index];
	}

	// Space available for the shrinkable items, from last frame's layout. Before the first layout, use desired sizes.
	const float ShrinkAreaWidth = HeaderShrinkArea.IsValid() ? HeaderShrinkArea->GetTickSpaceGeometry().GetLocalSize().X : 0.0f;
	if (ShrinkAreaWidth <= 0.0f || !HeaderHelpIcon.IsValid() || !HeaderOverflowButton.IsValid())
	{
		bHeaderHelpVisible = true;
		bHeaderOverflowVisible = false;
		return;
	}

	// Last frame's shrink area width didn't include whatever the help icon and overflow button took, so add that back
	// A collapsed widget keeps its last desired size, but may not have one yet; only then assume an icon's width. This must be the
	// real width when there is one: over-estimating it makes the layout alternate between showing and hiding each frame.
	const float HelpDesired = HeaderHelpIcon->GetDesiredSize().X;
	const float OverflowDesired = HeaderOverflowButton->GetDesiredSize().X;
	const float HelpSpace = (HelpDesired > 0.0f ? HelpDesired : 16.0f) + CONST_HeaderHelpPadding;
	const float OverflowSpace = (OverflowDesired > 0.0f ? OverflowDesired : 8.0f) + CONST_HeaderHelpPadding;
	const float FlexibleSpace = ShrinkAreaWidth + (bHeaderHelpVisible ? HelpSpace : 0.0f) + (bHeaderOverflowVisible ? OverflowSpace : 0.0f);

	// Everything fits at full size, including the help icon
	if (TotalDesired + HelpSpace <= FlexibleSpace)
	{
		bHeaderHelpVisible = true;
		bHeaderOverflowVisible = false;
		return;
	}

	// Otherwise the help icon is the first thing to go, into the overflow menu (whose button then takes its place)
	bHeaderHelpVisible = false;
	bHeaderOverflowVisible = true;
	float Deficit = TotalDesired - (FlexibleSpace - OverflowSpace);

	// Then the fields shrink, down to their minimum width
	if (Deficit > 0.0f)
	{
		float Shrinkable = 0.0f;
		for (int32 Index = 0; Index < HeaderItems.Num(); ++Index)
		{
			if (HeaderItems[Index].Stage == EHeaderShrinkStage::Field)
			{
				Shrinkable += FMath::Max(Desired[Index] - HeaderItems[Index].MinWidth, 0.0f);
			}
		}

		if (Shrinkable > 0.0f)
		{
			const float Fraction = FMath::Min(Deficit / Shrinkable, 1.0f);
			for (int32 Index = 0; Index < HeaderItems.Num(); ++Index)
			{
				if (HeaderItems[Index].Stage == EHeaderShrinkStage::Field)
				{
					HeaderItemWidths[Index] = Desired[Index] - Fraction * FMath::Max(Desired[Index] - HeaderItems[Index].MinWidth, 0.0f);
				}
			}
			Deficit -= Fraction * Shrinkable;
		}
	}

	// Then the buttons hide into the overflow menu, in their hide order, until everything fits
	if (Deficit > 0.0f)
	{
		TArray<int32, TInlineAllocator<16>> HideableItems;
		for (int32 Index = 0; Index < HeaderItems.Num(); ++Index)
		{
			if (HeaderItems[Index].HideOrder != INDEX_NONE && Desired[Index] > 0.0f)
			{
				HideableItems.Add(Index);
			}
		}
		HideableItems.Sort([this](int32 A, int32 B) { return HeaderItems[A].HideOrder < HeaderItems[B].HideOrder; });

		for (int32 Index : HideableItems)
		{
			if (Deficit <= 0.0f)
			{
				break;
			}
			HeaderItemHidden[Index] = true;
			Deficit -= HeaderItemWidths[Index];
			HeaderItemWidths[Index] = 0.0f;
		}
	}
}

TSharedRef<SWidget> SCurveEditor::MakeHeaderOverflowMenu()
{
	EnsureHeaderLayout();

	FMenuBuilder MenuBuilder(true, Commands);
	for (int32 Index = 0; Index < HeaderItems.Num(); ++Index)
	{
		const FHeaderItem& Item = HeaderItems[Index];
		if (!HeaderItemHidden.IsValidIndex(Index) || !HeaderItemHidden[Index])
		{
			continue;
		}

		if (Item.MenuCommand.IsValid())
		{
			MenuBuilder.AddMenuEntry(Item.MenuCommand);
		}
		else if (Item.MenuSubMenu.IsBound())
		{
			MenuBuilder.AddSubMenu(Item.MenuLabel, FText::GetEmpty(), Item.MenuSubMenu, false,
				Item.MenuIcon.IsNone() ? FSlateIcon() : FSlateIcon(FAppStyle::GetAppStyleSetName(), Item.MenuIcon));
		}
		else if (Item.MenuAction.IsBound())
		{
			MenuBuilder.AddMenuEntry(Item.MenuLabel, FText::GetEmpty(),
				Item.MenuIcon.IsNone() ? FSlateIcon() : FSlateIcon(FAppStyle::GetAppStyleSetName(), Item.MenuIcon),
				FUIAction(FExecuteAction::CreateLambda([Action = Item.MenuAction]() { Action.ExecuteIfBound(); })));
		}
	}

	if (!bHeaderHelpVisible)
	{
		MenuBuilder.AddSubMenu(LOCTEXT("KeyboardShortcutsMenu", "Keyboard Shortcuts"), LOCTEXT("KeyboardShortcutsMenuTooltip", "Keyboard and mouse shortcuts for the curve editor"),
			FNewMenuDelegate::CreateLambda([WeakThis = TWeakPtr<SCurveEditor>(SharedThis(this))](FMenuBuilder& SubMenuBuilder)
			{
				if (const TSharedPtr<SCurveEditor> This = WeakThis.Pin())
				{
					SubMenuBuilder.AddWidget(This->MakeShortcutsContent(), FText::GetEmpty(), true);
				}
			}),
			false, FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Help"));
	}

	return MenuBuilder.MakeWidget();
}

FText SCurveEditor::GetCommandToolTip(const TSharedPtr<FUICommandInfo>& InCommand) const
{
	const TSharedRef<const FInputChord> ActiveChord = InCommand->GetFirstValidChord();
	return ActiveChord->IsValidChord()
		? FText::Format(LOCTEXT("CommandToolTipWithChord", "{0} ({1})"), InCommand->GetDescription(), ActiveChord->GetInputText())
		: InCommand->GetDescription();
}

TSharedRef<SWidget> SCurveEditor::MakeCommandButton(const TSharedPtr<FUICommandInfo>& InCommand, bool bInToggle)
{
	const TSharedRef<const FUICommandInfo> Command = InCommand.ToSharedRef();
	TSharedRef<SWidget> Icon = SNew(SImage)
		.Image(InCommand->GetIcon().GetIcon())
		.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
		.ColorAndOpacity(FSlateColor::UseForeground());

	if (bInToggle)
	{
		return SNew(SCheckBox)
			.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.Padding(FMargin(3.0f, 2.0f))
			.ToolTipText(GetCommandToolTip(InCommand))
			.IsChecked_Lambda([this, Command]() { return Commands->GetCheckState(Command); })
			.OnCheckStateChanged_Lambda([this, Command](ECheckBoxState) { Commands->ExecuteAction(Command); })
			[
				Icon
			];
	}

	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ToolTipText(GetCommandToolTip(InCommand))
		.ContentPadding(FMargin(3.0f, 2.0f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.IsEnabled_Lambda([this, Command]() { return Commands->CanExecuteAction(Command); })
		.OnClicked_Lambda([this, Command]() { Commands->ExecuteAction(Command); return FReply::Handled(); })
		[
			Icon
		];
}

TSharedRef<SWidget> SCurveEditor::MakeHeaderCombo(TAttribute<const FSlateBrush*> InIcon, TAttribute<FText> InLabel, const FText& InToolTip, FNewMenuDelegate InMenuContent)
{
	const bool bHasLabel = InLabel.IsSet() || InLabel.IsBound();
	return SNew(SComboButton)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ContentPadding(FMargin(3.0f, 2.0f))
		.ToolTipText(InToolTip)
		.OnGetMenuContent_Lambda([this, InMenuContent]()
		{
			FMenuBuilder MenuBuilder(true, Commands);
			InMenuContent.ExecuteIfBound(MenuBuilder);
			return MenuBuilder.MakeWidget();
		})
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(InIcon)
				.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(STextBlock)
				.Visibility(bHasLabel ? EVisibility::Visible : EVisibility::Collapsed)
				.Text(InLabel)
			]
		];
}

void SCurveEditor::FillViewMenu(FMenuBuilder& MenuBuilder)
{
	const FCurveEditorCommands& CurveCommands = FCurveEditorCommands::Get();

	MenuBuilder.BeginSection("TangentVisibility", LOCTEXT("ViewMenuTangentVisibility", "Tangent Visibility"));
	MenuBuilder.AddMenuEntry(CurveCommands.SetAllTangentsVisibility);
	MenuBuilder.AddMenuEntry(CurveCommands.SetSelectedKeysTangentVisibility);
	MenuBuilder.AddMenuEntry(CurveCommands.SetUserTangentsVisibility);
	MenuBuilder.AddMenuEntry(CurveCommands.SetNoTangentsVisibility);
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("ViewOptions", LOCTEXT("ViewMenuOptions", "Options"));
	MenuBuilder.AddMenuEntry(CurveCommands.ToggleAutoFrameCurveEditor);
	MenuBuilder.AddMenuEntry(CurveCommands.ToggleShowCurveEditorCurveToolTips);
	MenuBuilder.EndSection();
}

void SCurveEditor::FillTangentMenu(FMenuBuilder& MenuBuilder)
{
	const FCurveEditorCommands& CurveCommands = FCurveEditorCommands::Get();
	MenuBuilder.AddMenuEntry(CurveCommands.InterpolationCubicAuto);
	MenuBuilder.AddMenuEntry(CurveCommands.InterpolationCubicSmartAuto);
	MenuBuilder.AddMenuEntry(CurveCommands.InterpolationCubicUser);
	MenuBuilder.AddMenuEntry(CurveCommands.InterpolationCubicBreak);
	MenuBuilder.AddMenuEntry(CurveCommands.InterpolationLinear);
	MenuBuilder.AddMenuEntry(CurveCommands.InterpolationConstant);
}

void SCurveEditor::FillCurveMenu(FMenuBuilder& MenuBuilder)
{
	// Laid out like the newer curve editor's Curves menu
	const FCurveEditorCommands& CurveCommands = FCurveEditorCommands::Get();

	MenuBuilder.BeginSection("PreInfinity", LOCTEXT("CurveMenuPreInfinityHeader", "Pre-Infinity"));
	MenuBuilder.AddMenuEntry(CurveCommands.SetPreInfinityExtrapConstant);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPreInfinityExtrapCycle);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPreInfinityExtrapCycleWithOffset);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPreInfinityExtrapLinear);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPreInfinityExtrapOscillate);
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("PostInfinity", LOCTEXT("CurveMenuPostInfinityHeader", "Post-Infinity"));
	MenuBuilder.AddMenuEntry(CurveCommands.SetPostInfinityExtrapConstant);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPostInfinityExtrapCycle);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPostInfinityExtrapCycleWithOffset);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPostInfinityExtrapLinear);
	MenuBuilder.AddMenuEntry(CurveCommands.SetPostInfinityExtrapOscillate);
	MenuBuilder.EndSection();

	// This editor also supports baking and reducing (the newer curve editor has these as filters instead)
	MenuBuilder.BeginSection("BakeReduce", LOCTEXT("CurveMenuBakeReduceHeader", "Bake and Reduce"));
	MenuBuilder.AddMenuEntry(CurveCommands.BakeCurve);
	MenuBuilder.AddMenuEntry(CurveCommands.ReduceCurve);
	MenuBuilder.EndSection();
}

TSharedRef<SWidget> SCurveEditor::MakeTimeSnapMenu()
{
	// The same time snapping choices as the newer curve editor, as intervals of common frame rates
	return SNew(SFrameRatePicker)
		.Value_Lambda([this]()
		{
			const float Snap = InputSnap.Get();
			return Snap > 0.0f ? FFrameRate(FMath::Max(FMath::RoundToInt(1.0f / Snap), 1), 1) : FFrameRate(10, 1);
		})
		.OnValueChanged_Lambda([this](FFrameRate InFrameRate)
		{
			// Hosts that bind the snap step control it themselves
			if (!InputSnap.IsBound())
			{
				InputSnap = float(InFrameRate.AsInterval());
			}
		})
		.PresetValues({
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_12(),  LOCTEXT("Snap_Input_Twelve", "82ms (1/12s)"), LOCTEXT("Snap_Input_Description_Twelve", "Snap time values to one twelfth of a second (ie: 12fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_15(),  LOCTEXT("Snap_Input_Fifteen", "66ms (1/15s)"), LOCTEXT("Snap_Input_Description_Fifteen", "Snap time values to one fifteenth of a second (ie: 15fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_24(),  LOCTEXT("Snap_Input_TwentyFour", "42ms (1/24s)"), LOCTEXT("Snap_Input_Description_TwentyFour", "Snap time values to one twenty-fourth of a second (ie: 24fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_25(),  LOCTEXT("Snap_Input_TwentyFive", "40ms (1/25s)"), LOCTEXT("Snap_Input_Description_TwentyFive", "Snap time values to one twenty-fifth of a second (ie: 25fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_30(),  LOCTEXT("Snap_Input_Thirty", "33ms (1/30s)"), LOCTEXT("Snap_Input_Description_Thirty", "Snap time values to one thirtieth of a second (ie: 30fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_48(),  LOCTEXT("Snap_Input_FourtyEight", "21ms (1/48s)"), LOCTEXT("Snap_Input_Description_FourtyEight", "Snap time values to one fourth-eight of a second (ie: 48fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_50(),  LOCTEXT("Snap_Input_Fifty", "20ms (1/50s)"), LOCTEXT("Snap_Input_Description_Fifty", "Snap time values to one fiftieth of a second (ie: 50fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_60(),  LOCTEXT("Snap_Input_Sixty", "16ms (1/60s)"), LOCTEXT("Snap_Input_Description_Sixty", "Snap time values to one sixtieth of a second (ie: 60fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_100(), LOCTEXT("Snap_Input_OneHundred", "10ms (1/100s)"), LOCTEXT("Snap_Input_Description_OneHundred", "Snap time values to one one-hundredth of a second (ie: 100fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_120(), LOCTEXT("Snap_Input_OneHundredTwenty", "8ms (1/120s)"), LOCTEXT("Snap_Input_Description_OneHundredTwenty", "Snap time values to one one-hundred-twentieth of a second (ie: 120fps)") },
			FCommonFrameRateInfo{ FCommonFrameRates::FPS_240(), LOCTEXT("Snap_Input_TwoHundredFourty", "4ms (1/240s)"), LOCTEXT("Snap_Input_Description_TwoHundredFourty", "Snap time values to one two-hundred-fourtieth of a second (ie: 240fps)") }
		});
}

TSharedRef<SWidget> SCurveEditor::MakeValueSnapMenu()
{
	// The same choices as the newer curve editor's grid snapping menu, applied to the value snapping step
	TArray<SGridLineSpacingList::FNamedValue> SnapAmounts;
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(0.1f, LOCTEXT("ValueSnap_OneTenth", "0.1"), LOCTEXT("ValueSnapDescription_OneTenth", "Snap values to 1/10th")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(0.5f, LOCTEXT("ValueSnap_OneHalf", "0.5"), LOCTEXT("ValueSnapDescription_OneHalf", "Snap values to 1/2")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(1.0f, LOCTEXT("ValueSnap_One", "1"), LOCTEXT("ValueSnapDescription_One", "Snap values to 1")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(2.0f, LOCTEXT("ValueSnap_Two", "2"), LOCTEXT("ValueSnapDescription_Two", "Snap values to 2")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(5.0f, LOCTEXT("ValueSnap_Five", "5"), LOCTEXT("ValueSnapDescription_Five", "Snap values to 5")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(10.0f, LOCTEXT("ValueSnap_Ten", "10"), LOCTEXT("ValueSnapDescription_Ten", "Snap values to 10")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(50.0f, LOCTEXT("ValueSnap_Fifty", "50"), LOCTEXT("ValueSnapDescription_Fifty", "Snap values to 50")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(100.0f, LOCTEXT("ValueSnap_OneHundred", "100"), LOCTEXT("ValueSnapDescription_OneHundred", "Snap values to 100")));
	SnapAmounts.Add(SGridLineSpacingList::FNamedValue(TOptional<float>(), LOCTEXT("ValueSnap_Automatic", "Automatic"), LOCTEXT("ValueSnapDescription_Automatic", "Use the default value snapping step")));

	return SNew(SGridLineSpacingList)
		.DropDownValues(SnapAmounts)
		.MinDesiredValueWidth(60)
		.Value_Lambda([this]() -> TOptional<float>
		{
			const float Snap = OutputSnap.Get();
			return FMath::IsNearlyEqual(Snap, DefaultOutputSnap) ? TOptional<float>() : TOptional<float>(Snap);
		})
		.OnValueChanged_Lambda([this](TOptional<float> InNewSnap)
		{
			// Hosts that bind the snap step control it themselves
			if (!OutputSnap.IsBound())
			{
				OutputSnap = InNewSnap.IsSet() ? InNewSnap.GetValue() : DefaultOutputSnap;
			}
		})
		.HeaderText(LOCTEXT("ValueSnapMenuHeader", "Value Snapping"));
}

TSharedPtr<FUICommandInfo> SCurveEditor::GetSelectedKeysInterpolationCommand(bool& bOutMixed) const
{
	const FCurveEditorCommands& CurveCommands = FCurveEditorCommands::Get();
	const bool bHasRichCurves = HasRichCurves();

	auto CommandForKey = [&](const FSelectedCurveKey& InKey) -> TSharedPtr<FUICommandInfo>
	{
		switch (InKey.Curve->GetKeyInterpMode(InKey.KeyHandle))
		{
		case RCIM_Constant:
			return CurveCommands.InterpolationConstant;
		case RCIM_Linear:
			return CurveCommands.InterpolationLinear;
		case RCIM_Cubic:
			if (bHasRichCurves)
			{
				switch (static_cast<FRichCurve*>(InKey.Curve)->GetKeyTangentMode(InKey.KeyHandle))
				{
				case RCTM_SmartAuto:
					return CurveCommands.InterpolationCubicSmartAuto;
				case RCTM_User:
					return CurveCommands.InterpolationCubicUser;
				case RCTM_Break:
					return CurveCommands.InterpolationCubicBreak;
				default:
					break;
				}
			}
			return CurveCommands.InterpolationCubicAuto;
		default:
			return nullptr;
		}
	};

	bOutMixed = false;
	TSharedPtr<FUICommandInfo> Result;
	for (const FSelectedCurveKey& Key : SelectedKeys)
	{
		if (!Key.IsValid())
		{
			continue;
		}

		const TSharedPtr<FUICommandInfo> KeyCommand = CommandForKey(Key);
		if (Result.IsValid() && KeyCommand != Result)
		{
			bOutMixed = true;
			return nullptr;
		}
		Result = KeyCommand;
	}
	return Result;
}

TSharedRef<SWidget> SCurveEditor::CreateHeader()
{
	const FText MultipleValuesText = LOCTEXT("MultipleValues", "Multiple Values");
	const FMargin ButtonPadding(0.0f);
	const float ButtonMinWidth = 8.0f;

	// Fields never shrink below what's needed to show a short value such as "1.5" (using the numeric entry box's font and padding)
	float FieldMinWidth = 36.0f;
	{
		const FSlateFontInfo FieldFont = FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox").TextStyle.Font;
		const FSpinBoxStyle& FieldStyle = FAppStyle::Get().GetWidgetStyle<FSpinBoxStyle>("NumericEntrySpinBox");
		if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
		{
			const float TextWidth = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(TEXT("-1.5"), FieldFont).X;
			FieldMinWidth = TextWidth + FieldStyle.TextPadding.GetTotalSpaceAlong<Orient_Horizontal>() + 4.0f;
		}
	}

	HeaderItems.Reset();

	auto HasSelection = [this]() { return SelectedKeys.Num() > 0; };

	// With spinning enabled, SNumericEntryBox's box is drawn by its spin box, which it hides while the value is undetermined
	// (leaving bare "Multiple Values" text). Draw the box ourselves in that case, and for the empty field with no selection.
	auto MakeFieldBox = [HasSelection](TAttribute<FText> InToolTip, TFunction<bool()> InIsValueUnset, TSharedRef<SWidget> InField)
	{
		const FEditableTextBoxStyle* BoxStyle = &FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
		return SNew(SBorder)
			.Padding(0.0f)
			.ToolTipText(InToolTip)
			.BorderImage_Lambda([HasSelection, InIsValueUnset, BoxStyle]() -> const FSlateBrush*
			{
				if (!HasSelection())
				{
					return &BoxStyle->BackgroundImageReadOnly;
				}
				return InIsValueUnset() ? &BoxStyle->BackgroundImageNormal : FAppStyle::GetNoBrush();
			})
			[
				InField
			];
	};

	// SNumericEntryBox puts a tooltip with the current value on its inner spin box and text, which wins over any tooltip set
	// on the box itself. Format that tooltip as just the axis name (with no {0}), so the fields only ever show their name.
	auto MakeNameToolTipFormat = [](TAttribute<FText> InName)
	{
		return TAttribute<TOptional<FTextFormat>>::CreateLambda([InName]()
		{
			return TOptional<FTextFormat>(FTextFormat::FromString(InName.Get().ToString().Replace(TEXT("`"), TEXT("``")).Replace(TEXT("{"), TEXT("`{"))));
		});
	};

	// Shown in place of a field when no keys are selected: an empty, disabled box
	auto MakeEmptyField = [HasSelection, MakeNameToolTipFormat](TAttribute<FText> InToolTip)
	{
		return SNew(SNumericEntryBox<float>)
			.ToolTipText(InToolTip)
			.ToolTipTextFormat(MakeNameToolTipFormat(InToolTip))
			.IsEnabled(false)
			.Value(TOptional<float>())
			.UndeterminedString(FText::GetEmpty())
			.MinDesiredValueWidth(50.0f)
			.Visibility_Lambda([HasSelection]() { return HasSelection() ? EVisibility::Collapsed : EVisibility::Visible; });
	};

	TSharedRef<SHorizontalBox> ShrinkArea = SNew(SHorizontalBox)
		.Clipping(EWidgetClipping::ClipToBounds);
	HeaderShrinkArea = ShrinkArea;

	auto AddItem = [&ShrinkArea](TSharedRef<SWidget> InItem)
	{
		ShrinkArea->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				InItem
			];
	};

	// When there isn't room (after the help icon has gone and the fields have shrunk), buttons hide into the overflow menu, lowest
	// hide order first: separators, Straighten, Flatten, the snapping toggles, the curve, tangent and view menus, then framing.
	// The tool buttons and menus match the newer curve editor's toolbar, using this editor's existing commands.
	const FCurveEditorCommands& CurveCommands = FCurveEditorCommands::Get();
	// The extra tool controls are only in the full editor (the pop-out window); the compact inline editors keep their simpler header
	const bool bShowToolbar = bShowZoomButtons && bFullEditorStyle;
	auto AddSeparator = [&AddItem, this]()
	{
		AddItem(AddHeaderItem(SNew(SSeparator).Orientation(Orient_Vertical).Thickness(1.0f), EHeaderShrinkStage::Button, 0.0f, FMargin(4.0f, 2.0f), 0));
	};

	if (bShowToolbar)
	{
		AddItem(AddHeaderItem(MakeHeaderCombo(FAppStyle::GetBrush("Icons.Visibility"), TAttribute<FText>(), LOCTEXT("ViewMenuTooltip", "View options"),
			FNewMenuDelegate::CreateSP(this, &SCurveEditor::FillViewMenu)), EHeaderShrinkStage::Button, 0.0f, ButtonPadding, 7));
		HeaderItems.Last().MenuLabel = LOCTEXT("ViewMenu", "View");
		HeaderItems.Last().MenuIcon = "Icons.Visibility";
		HeaderItems.Last().MenuSubMenu = FNewMenuDelegate::CreateSP(this, &SCurveEditor::FillViewMenu);
	}

	if (bShowZoomButtons)
	{
		AddItem(AddHeaderItem(MakeHeaderButton(MakeHeaderIcon("Curve.ZoomToFitHorizontal"),
			LOCTEXT("ZoomToFitHorizontal", "Frame Horizontal\nFrames the selected keys horizontally. With one key selected, centers it between its neighbors. With nothing selected, frames all keys."),
			FOnClicked::CreateSP(this, &SCurveEditor::ZoomToFitHorizontalClicked)), EHeaderShrinkStage::Button, ButtonMinWidth, ButtonPadding,
			10, LOCTEXT("ZoomToFitHorizontalMenu", "Frame Horizontal"), "Curve.ZoomToFitHorizontal",
			FSimpleDelegate::CreateSP(this, &SCurveEditor::ZoomToFitHorizontal, false)));

		AddItem(AddHeaderItem(MakeHeaderButton(MakeHeaderIcon("Curve.ZoomToFitVertical"),
			LOCTEXT("ZoomToFitVertical", "Frame Vertical\nFrames the selected keys vertically. With one key selected, centers it between its neighbors. With nothing selected, frames all keys."),
			FOnClicked::CreateSP(this, &SCurveEditor::ZoomToFitVerticalClicked)), EHeaderShrinkStage::Button, ButtonMinWidth, ButtonPadding,
			9, LOCTEXT("ZoomToFitVerticalMenu", "Frame Vertical"), "Curve.ZoomToFitVertical",
			FSimpleDelegate::CreateSP(this, &SCurveEditor::ZoomToFitVertical, false)));

		AddItem(AddHeaderItem(MakeHeaderButton(MakeHeaderIcon("Curve.ZoomToFitBothAxes"),
			LOCTEXT("ZoomToFitAll", "Frame All\nFrames all keys on both axes."),
			FOnClicked::CreateSP(this, &SCurveEditor::ZoomToFitAllClicked)), EHeaderShrinkStage::Button, ButtonMinWidth, ButtonPadding,
			8, LOCTEXT("ZoomToFitAllMenu", "Frame All"), "Curve.ZoomToFitBothAxes",
			FSimpleDelegate::CreateSP(this, &SCurveEditor::ZoomToFit, true)));

		AddItem(AddHeaderItem(SNew(SSeparator).Orientation(Orient_Vertical).Thickness(1.0f),
			EHeaderShrinkStage::Button, 0.0f, FMargin(4.0f, 2.0f), 0));
	}

	// Time (unlabeled, as in the newer curve editor; the host's axis name is in the tooltip)
	AddItem(AddHeaderItem(
		MakeFieldBox(TAttribute<FText>::CreateSP(this, &SCurveEditor::GetInputAxisName),
		[this]() { return ShowTimeInFrames() ? !OnGetTimeInFrames().IsSet() : !OnGetTime().IsSet(); },
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SNumericEntryBox<float>)
			.IsEnabled(this, &SCurveEditor::GetInputEditEnabled)
			.Value(this, &SCurveEditor::OnGetTime)
			.UndeterminedString(MultipleValuesText)
			.ToolTipText(TAttribute<FText>::CreateSP(this, &SCurveEditor::GetInputAxisName))
			.ToolTipTextFormat(MakeNameToolTipFormat(TAttribute<FText>::CreateSP(this, &SCurveEditor::GetInputAxisName)))
			.OnValueCommitted(this, &SCurveEditor::OnTimeComitted)
			.OnValueChanged(this, &SCurveEditor::OnTimeChanged)
			.OnBeginSliderMovement(this, &SCurveEditor::OnBeginSliderMovement, LOCTEXT("SetTime", "Set New Time"))
			.OnEndSliderMovement(this, &SCurveEditor::OnEndSliderMovement)
			.AllowSpin(true)
			.MinValue(TOptional<float>())
			.MaxValue(TOptional<float>())
			.MaxSliderValue(TOptional<float>())
			.MinSliderValue(TOptional<float>())
			.Delta(this, &SCurveEditor::GetInputNumericEntryBoxDelta)
			.MinDesiredValueWidth(50.0f)
			.Visibility_Lambda([this, HasSelection]() { return HasSelection() && !ShowTimeInFrames() ? EVisibility::Visible : EVisibility::Collapsed; })
		]
		+ SOverlay::Slot()
		[
			SNew(SNumericEntryBox<int32>)
			.IsEnabled(this, &SCurveEditor::GetInputEditEnabled)
			.Value(this, &SCurveEditor::OnGetTimeInFrames)
			.UndeterminedString(MultipleValuesText)
			.ToolTipText(TAttribute<FText>::CreateSP(this, &SCurveEditor::GetInputAxisName))
			.ToolTipTextFormat(MakeNameToolTipFormat(TAttribute<FText>::CreateSP(this, &SCurveEditor::GetInputAxisName)))
			.OnValueCommitted(this, &SCurveEditor::OnTimeInFramesComitted)
			.OnValueChanged(this, &SCurveEditor::OnTimeInFramesChanged)
			.OnBeginSliderMovement(this, &SCurveEditor::OnBeginSliderMovement, LOCTEXT("SetFrame", "Set New Frame"))
			.OnEndSliderMovement(this, &SCurveEditor::OnEndSliderMovement)
			.AllowSpin(true)
			.MinValue(TOptional<int32>())
			.MaxValue(TOptional<int32>())
			.MaxSliderValue(TOptional<int32>())
			.MinSliderValue(TOptional<int32>())
			.Delta(1)
			.MinDesiredValueWidth(50.0f)
			.Visibility_Lambda([this, HasSelection]() { return HasSelection() && ShowTimeInFrames() ? EVisibility::Visible : EVisibility::Collapsed; })
		]
		+ SOverlay::Slot()
		[
			MakeEmptyField(TAttribute<FText>::CreateSP(this, &SCurveEditor::GetInputAxisName))
		]
		),
		EHeaderShrinkStage::Field, FieldMinWidth, FMargin(4.0f, 0.0f, 0.0f, 0.0f)));

	// Value

	AddItem(AddHeaderItem(
		MakeFieldBox(OutputAxisName,
		[this]() { return !OnGetValue().IsSet(); },
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SNumericEntryBox<float>)
			.Value(this, &SCurveEditor::OnGetValue)
			.UndeterminedString(MultipleValuesText)
			.ToolTipText(OutputAxisName)
			.ToolTipTextFormat(MakeNameToolTipFormat(OutputAxisName))
			.OnValueCommitted(this, &SCurveEditor::OnValueComitted)
			.OnValueChanged(this, &SCurveEditor::OnValueChanged)
			.OnBeginSliderMovement(this, &SCurveEditor::OnBeginSliderMovement, LOCTEXT("SetValue", "Set New Value"))
			.OnEndSliderMovement(this, &SCurveEditor::OnEndSliderMovement)
			.AllowSpin(true)
			.MinValue(TOptional<float>())
			.MaxValue(TOptional<float>())
			.MaxSliderValue(TOptional<float>())
			.MinSliderValue(TOptional<float>())
			.Delta(this, &SCurveEditor::GetOutputNumericEntryBoxDelta)
			.MinDesiredValueWidth(50.0f)
			.Visibility_Lambda([HasSelection]() { return HasSelection() ? EVisibility::Visible : EVisibility::Collapsed; })
		]
		+ SOverlay::Slot()
		[
			MakeEmptyField(OutputAxisName)
		]
		),
		EHeaderShrinkStage::Field, FieldMinWidth, FMargin(4.0f, 0.0f, 0.0f, 0.0f)));

	if (bShowToolbar)
	{
		// Snapping toggles, each with a three dot dropdown for its step, as in the newer curve editor
		AddSeparator();
		auto MakeSnapItem = [this](const TSharedPtr<FUICommandInfo>& InToggleCommand, const FText& InMenuToolTip, TSharedRef<SWidget> (SCurveEditor::*InMakeMenu)())
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeCommandButton(InToggleCommand, true)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SComboButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.HasDownArrow(false)
					.ContentPadding(FMargin(0.0f, 2.0f))
					.ToolTipText(InMenuToolTip)
					.OnGetMenuContent(this, InMakeMenu)
					.ButtonContent()
					[
						MakeHeaderIcon("Icons.EllipsisVerticalNarrow")
					]
				];
		};
		auto MakeSnapSubMenu = [this](TSharedPtr<FUICommandInfo> InToggleCommand, TSharedRef<SWidget> (SCurveEditor::*InMakeMenu)())
		{
			return FNewMenuDelegate::CreateLambda([this, InToggleCommand, InMakeMenu](FMenuBuilder& MenuBuilder)
			{
				MenuBuilder.AddMenuEntry(InToggleCommand);
				MenuBuilder.AddWidget((this->*InMakeMenu)(), FText::GetEmpty(), true);
			});
		};

		AddItem(AddHeaderItem(MakeSnapItem(CurveCommands.ToggleInputSnapping, LOCTEXT("TimeSnapMenuTooltip", "Time snapping step"), &SCurveEditor::MakeTimeSnapMenu),
			EHeaderShrinkStage::Button, 0.0f, ButtonPadding, 4));
		HeaderItems.Last().MenuLabel = LOCTEXT("TimeSnapMenu", "Time Snapping");
		HeaderItems.Last().MenuIcon = "GenericCurveEditor.ToggleInputSnapping";
		HeaderItems.Last().MenuSubMenu = MakeSnapSubMenu(CurveCommands.ToggleInputSnapping, &SCurveEditor::MakeTimeSnapMenu);

		AddItem(AddHeaderItem(MakeSnapItem(CurveCommands.ToggleOutputSnapping, LOCTEXT("ValueSnapMenuTooltip", "Value snapping step"), &SCurveEditor::MakeValueSnapMenu),
			EHeaderShrinkStage::Button, 0.0f, ButtonPadding, 3));
		HeaderItems.Last().MenuLabel = LOCTEXT("ValueSnapMenu", "Value Snapping");
		HeaderItems.Last().MenuIcon = "GenericCurveEditor.ToggleOutputSnapping";
		HeaderItems.Last().MenuSubMenu = MakeSnapSubMenu(CurveCommands.ToggleOutputSnapping, &SCurveEditor::MakeValueSnapMenu);

		// Tangents: the selected keys' interpolation (with its label, as in the newer curve editor), flatten and straighten
		AddSeparator();
		AddItem(AddHeaderItem(MakeHeaderCombo(
			TAttribute<const FSlateBrush*>::CreateLambda([this]() -> const FSlateBrush*
			{
				bool bMixed = false;
				const TSharedPtr<FUICommandInfo> Command = GetSelectedKeysInterpolationCommand(bMixed);
				return Command.IsValid() ? Command->GetIcon().GetIcon()
					: FAppStyle::GetBrush(bMixed ? "GenericCurveEditor.InterpolationMixed" : "GenericCurveEditor.InterpolationNoSelection");
			}),
			TAttribute<FText>::CreateLambda([this]()
			{
				bool bMixed = false;
				const TSharedPtr<FUICommandInfo> Command = GetSelectedKeysInterpolationCommand(bMixed);
				return Command.IsValid() ? Command->GetLabel()
					: (bMixed ? LOCTEXT("InterpolationMixed", "Mixed") : LOCTEXT("InterpolationNoKeys", "No Keys"));
			}),
			LOCTEXT("TangentMenuTooltip", "Interpolation and tangent mode of the selected keys"),
			FNewMenuDelegate::CreateSP(this, &SCurveEditor::FillTangentMenu)), EHeaderShrinkStage::Button, 0.0f, ButtonPadding, 6));
		HeaderItems.Last().MenuLabel = LOCTEXT("TangentMenu", "Interpolation");
		HeaderItems.Last().MenuIcon = "GenericCurveEditor.InterpolationCubicAuto";
		HeaderItems.Last().MenuSubMenu = FNewMenuDelegate::CreateSP(this, &SCurveEditor::FillTangentMenu);

		AddItem(AddHeaderItem(MakeCommandButton(CurveCommands.FlattenTangents, false), EHeaderShrinkStage::Button, 0.0f, ButtonPadding, 2));
		HeaderItems.Last().MenuCommand = CurveCommands.FlattenTangents;
		AddItem(AddHeaderItem(MakeCommandButton(CurveCommands.StraightenTangents, false), EHeaderShrinkStage::Button, 0.0f, ButtonPadding, 1));
		HeaderItems.Last().MenuCommand = CurveCommands.StraightenTangents;

		// Curve: extrapolation, bake and reduce
		AddSeparator();
		AddItem(AddHeaderItem(MakeHeaderCombo(FAppStyle::GetBrush("GenericCurveEditor.Curves"), TAttribute<FText>(), LOCTEXT("CurveMenuTooltip", "Curve options: extrapolation, bake and reduce"),
			FNewMenuDelegate::CreateSP(this, &SCurveEditor::FillCurveMenu)), EHeaderShrinkStage::Button, 0.0f, ButtonPadding, 5));
		HeaderItems.Last().MenuLabel = LOCTEXT("CurveMenu", "Curve");
		HeaderItems.Last().MenuIcon = "GenericCurveEditor.Curves";
		HeaderItems.Last().MenuSubMenu = FNewMenuDelegate::CreateSP(this, &SCurveEditor::FillCurveMenu);
	}

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(2.0f))
		[
			SNew(SHorizontalBox)

			// Collapse to the read-only preview; pinned to the left edge at full size
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility(this, &SCurveEditor::GetCollapseButtonVisibility)
				[
					MakeCollapseArrow("TreeArrow_Expanded", LOCTEXT("CollapseCurveEditorTooltip", "Collapse to a preview of the curve\nShift+click: collapse all the curves here\nRight-click: more options"))
				]
			]

			// Everything that shrinks when the editor is narrow
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				ShrinkArea
			]

			// Overflow menu (three dots) for whatever has been hidden for lack of room
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Padding(FMargin(CONST_HeaderHelpPadding, 0.0f, 0.0f, 0.0f))
				.Visibility_Lambda([this]()
				{
					EnsureHeaderLayout();
					return bHeaderOverflowVisible ? EVisibility::Visible : EVisibility::Collapsed;
				})
				[
					SAssignNew(HeaderOverflowButton, SComboButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.HasDownArrow(false)
					.ContentPadding(FMargin(1.0f, 2.0f))
					.ToolTipText(LOCTEXT("HeaderOverflowTooltip", "More options that don't fit at this size"))
					.OnGetMenuContent(this, &SCurveEditor::MakeHeaderOverflowMenu)
					.ButtonContent()
					[
						MakeHeaderIcon("Icons.EllipsisVerticalNarrow")
					]
				]
			]

			// Keyboard and mouse shortcuts, on hover; next to the expand button, and hidden first when the editor is narrow
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Padding(FMargin(CONST_HeaderHelpPadding, 0.0f, 0.0f, 0.0f))
				.Visibility_Lambda([this]()
				{
					EnsureHeaderLayout();
					return bHeaderHelpVisible ? EVisibility::Visible : EVisibility::Collapsed;
				})
				[
					SAssignNew(HeaderHelpIcon, SImage)
					.Image(FAppStyle::GetBrush("Icons.Help"))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.ToolTip(MakeShortcutsToolTip())
				]
			]

			// The expand button stays pinned to the right edge at full size
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SBox)
				.Visibility(this, &SCurveEditor::GetExpandButtonVisibility)
				[
					MakeHeaderButton(MakeHeaderIcon("Icons.Fullscreen"),
						LOCTEXT("ExpandCurveEditor", "Open in a larger curve editor window"),
						FOnClicked::CreateSP(this, &SCurveEditor::OnExpandClicked))
				]
			]
		];
}

TSharedRef<SToolTip> SCurveEditor::MakeShortcutsToolTip() const
{
	return SNew(SToolTip)
		[
			MakeShortcutsContent()
		];
}

TSharedRef<SWidget> SCurveEditor::MakeShortcutsContent() const
{
	const FCurveEditorCommands& CurveCommands = FCurveEditorCommands::Get();
	const FSlateFontInfo KeyFont = FAppStyle::GetFontStyle("NormalFontBold");
	const FSlateFontInfo HeadingFont = FAppStyle::GetFontStyle("NormalFontBold");

	// Show the current binding, so the list stays right if the user rebinds a command
	auto Chord = [](const TSharedPtr<FUICommandInfo>& InCommand)
	{
		const TSharedRef<const FInputChord> ActiveChord = InCommand->GetFirstValidChord();
		return ActiveChord->IsValidChord() ? ActiveChord->GetInputText() : LOCTEXT("ShortcutUnbound", "(unbound)");
	};

	TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.0f);
	int32 Row = 0;
	auto AddHeading = [&Grid, &Row, &HeadingFont](const FText& InHeading)
	{
		// A gap above every heading but the first
		const float TopPadding = Row > 0 ? 8.0f : 0.0f;
		Grid->AddSlot(0, Row++).ColumnSpan(2).Padding(FMargin(0.0f, TopPadding, 0.0f, 2.0f))
		[
			SNew(STextBlock).Text(InHeading).Font(HeadingFont)
		];
	};
	auto AddShortcut = [&Grid, &Row, &KeyFont](const FText& InKeys, const FText& InAction)
	{
		Grid->AddSlot(0, Row).Padding(FMargin(0.0f, 1.0f, 16.0f, 1.0f))
		[
			SNew(STextBlock).Text(InKeys).Font(KeyFont)
		];
		Grid->AddSlot(1, Row++).Padding(FMargin(0.0f, 1.0f))
		[
			SNew(STextBlock).Text(InAction)
		];
	};
	auto AddCommand = [&AddShortcut, &Chord](const TSharedPtr<FUICommandInfo>& InCommand)
	{
		AddShortcut(Chord(InCommand), InCommand->GetDescription());
	};

	AddHeading(LOCTEXT("ShortcutsSelecting", "Selecting and adding keys"));
	AddShortcut(LOCTEXT("ShortcutClick", "Click"), LOCTEXT("ShortcutClickAction", "Select a key or tangent (click empty space to deselect)"));
	AddShortcut(LOCTEXT("ShortcutCtrlClick", "Ctrl+Click"), LOCTEXT("ShortcutCtrlClickAction", "Add a key to, or remove it from, the selection"));
	AddShortcut(LOCTEXT("ShortcutShiftClickKey", "Shift+Click a key"), LOCTEXT("ShortcutShiftClickKeyAction", "Add a key to the selection"));
	AddShortcut(LOCTEXT("ShortcutDragEmpty", "Drag empty space"), LOCTEXT("ShortcutDragEmptyAction", "Box select (Shift or Ctrl to toggle keys in the box)"));
	AddShortcut(LOCTEXT("ShortcutDoubleClick", "Double-click"), LOCTEXT("ShortcutDoubleClickAction", "Add a key (Shift+Click empty space does the same)"));
	AddShortcut(LOCTEXT("ShortcutDelete", "Delete"), LOCTEXT("ShortcutDeleteAction", "Delete the selected keys"));

	AddHeading(LOCTEXT("ShortcutsMoving", "Moving keys"));
	AddShortcut(LOCTEXT("ShortcutDragKey", "Drag a key"), LOCTEXT("ShortcutDragKeyAction", "Move the selected keys"));
	AddShortcut(LOCTEXT("ShortcutShiftDragKey", "Shift+Drag a key"), LOCTEXT("ShortcutShiftDragKeyAction", "Move only horizontally or only vertically (whichever way you drag first)"));
	AddShortcut(LOCTEXT("ShortcutDragTangent", "Drag a tangent handle"), LOCTEXT("ShortcutDragTangentAction", "Change the tangent"));

	AddHeading(LOCTEXT("ShortcutsTangents", "Interpolation and tangents (selected keys)"));
	AddCommand(CurveCommands.InterpolationCubicAuto);
	AddCommand(CurveCommands.InterpolationCubicUser);
	AddCommand(CurveCommands.InterpolationCubicBreak);
	AddCommand(CurveCommands.InterpolationLinear);
	AddCommand(CurveCommands.InterpolationConstant);
	AddCommand(CurveCommands.FlattenTangents);
	AddCommand(CurveCommands.InterpolationCubicSmartAuto);

	AddHeading(LOCTEXT("ShortcutsView", "View"));
	AddShortcut(LOCTEXT("ShortcutWheel", "Mouse wheel"), LOCTEXT("ShortcutWheelAction", "Zoom"));
	AddShortcut(LOCTEXT("ShortcutRightDrag", "Right-drag"), LOCTEXT("ShortcutRightDragAction", "Pan"));
	if (Settings && Settings->InlineMiddleMouseAction == EInlineCurveEditorMiddleMouseAction::Pan)
	{
		AddShortcut(LOCTEXT("ShortcutMiddleDrag", "Middle-drag"), LOCTEXT("ShortcutMiddleDragAction", "Pan (see Editor Preferences > Curve Editor)"));
	}
	AddShortcut(LOCTEXT("ShortcutAltRightDrag", "Alt+Right-drag"), LOCTEXT("ShortcutAltRightDragAction", "Zoom"));
	AddCommand(CurveCommands.ZoomToFit);
	AddShortcut(LOCTEXT("ShortcutRightClick", "Right-click"), LOCTEXT("ShortcutRightClickAction", "Key or curve options (interpolation, extrapolation, bake, reduce...)"));

	AddHeading(LOCTEXT("ShortcutsEditing", "Editing"));
	AddShortcut(Chord(FGenericCommands::Get().Undo), LOCTEXT("ShortcutUndoAction", "Undo"));
	AddShortcut(Chord(FGenericCommands::Get().Redo), LOCTEXT("ShortcutRedoAction", "Redo"));

	return SNew(SBox)
		.Padding(FMargin(4.0f))
		[
			Grid
		];
}

FReply SCurveEditor::ZoomToFitAllClicked()
{
	ZoomToFit(true);
	return FReply::Handled();
}

FReply SCurveEditor::OnExpandClicked()
{
	if (OnExpand.IsBound())
	{
		OnExpand.Execute();
	}
	else
	{
		OpenPopOutEditor();
	}
	return FReply::Handled();
}

void SCurveEditor::OpenPopOutEditor()
{
	using namespace UE::CurveEditor::Private;

	if (!CurveOwner)
	{
		return;
	}

	// Already open (possibly by a previous instance of our host): re-attach and bring it to the front
	TSharedPtr<FCurveEditorPopOutProxy> ExistingProxy = AttachedPopOut.Pin();
	if (!ExistingProxy.IsValid() && !PopOutId.IsEmpty())
	{
		ExistingProxy = GetPopOutRegistry().FindRef(PopOutId).Pin();
	}
	if (ExistingProxy.IsValid())
	{
		if (TSharedPtr<SWindow> Window = ExistingProxy->Window.Pin())
		{
			ExistingProxy->Attach(CurveOwner, bCanEditTrack);
			AttachedPopOut = ExistingProxy;
			Window->BringToFront();
			return;
		}
	}

	TSharedRef<FCurveEditorPopOutProxy> Proxy = MakeShared<FCurveEditorPopOutProxy>(CurveOwner, bCanEditTrack);
	AttachedPopOut = Proxy;
	if (!PopOutId.IsEmpty())
	{
		GetPopOutRegistry().Add(PopOutId, Proxy);
	}

	const FVector2f WindowSize(800.0f, 500.0f);
	const FVector2f CursorPos = FSlateApplication::Get().GetCursorPos();
	const FSlateRect Anchor(CursorPos.X, CursorPos.Y, CursorPos.X, CursorPos.Y);
	const FVector2f SummonLocation = FSlateApplication::Get().CalculatePopupWindowPosition(Anchor, WindowSize, true, FVector2f::ZeroVector, Orient_Horizontal);

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(FText::Format(LOCTEXT("PopOutWindowTitle", "{0} - Curve Editor"), OutputAxisName))
		.ClientSize(WindowSize)
		.ScreenPosition(SummonLocation)
		.AutoCenter(EAutoCenter::None)
		.SupportsMaximize(true)
		.SupportsMinimize(false)
		.SizingRule(ESizingRule::UserSized);

	TOptional<FString> XAxis, YAxis;
	XAxis = InputAxisName.ToString();
	YAxis = OutputAxisName.ToString();

	Window->SetContent(
		SNew(SCurveEditorPopOut, Proxy)
		.XAxisName(XAxis)
		.YAxisName(YAxis));

	const FString Id = PopOutId;
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([Id](const TSharedRef<SWindow>&)
	{
		if (!Id.IsEmpty())
		{
			GetPopOutRegistry().Remove(Id);
		}
	}));

	if (TSharedPtr<SWindow> ParentWindow = FSlateApplication::Get().FindWidgetWindow(AsShared()))
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, ParentWindow.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}

	Proxy->Window = Window;
}

EVisibility SCurveEditor::GetExpandButtonVisibility() const
{
	return bShowExpandButton && CurveOwner ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SCurveEditor::GetCollapseButtonVisibility() const
{
	return bAllowCollapse ? EVisibility::Visible : EVisibility::Collapsed;
}

FReply SCurveEditor::OnToggleCollapsedClicked()
{
	// Shift+click applies to every curve in the group, matching shift+click on details panel and tree view arrows
	if (FSlateApplication::Get().GetModifierKeys().IsShiftDown())
	{
		SetGroupCollapsed(!bCollapsed);
	}
	else
	{
		SetCollapsed(!bCollapsed);
	}
	return FReply::Handled();
}

void SCurveEditor::SetGroupCollapsed(bool bInCollapsed)
{
	const TArray<TWeakPtr<SCurveEditor>>* Group = CollapseGroupId.IsEmpty() ? nullptr : UE::CurveEditor::Private::GetCollapseGroups().Find(CollapseGroupId);
	if (!Group)
	{
		SetCollapsed(bInCollapsed);
		return;
	}

	// Copy, since collapsing can cause hosts to rebuild their UI (and so change the group)
	const TArray<TWeakPtr<SCurveEditor>> Members = *Group;
	for (const TWeakPtr<SCurveEditor>& Member : Members)
	{
		if (const TSharedPtr<SCurveEditor> Editor = Member.Pin())
		{
			Editor->SetCollapsed(bInCollapsed);
		}
	}
}

TSharedRef<SWidget> SCurveEditor::MakeCollapseArrow(const FName& InIconName, const FText& InToolTip)
{
	// The border receives the right-clicks the button doesn't handle
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetNoBrush())
		.Padding(0.0f)
		.OnMouseButtonUp(this, &SCurveEditor::OnCollapseArrowMouseButtonUp)
		[
			MakeHeaderButton(
				SNew(SImage).Image(FAppStyle::GetBrush(InIconName)).ColorAndOpacity(FSlateColor::UseForeground()),
				InToolTip,
				FOnClicked::CreateSP(this, &SCurveEditor::OnToggleCollapsedClicked))
		];
}

FReply SCurveEditor::OnCollapseArrowMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
	{
		return FReply::Unhandled();
	}

	TWeakPtr<SCurveEditor> WeakThis = SharedThis(this);
	auto SetCurves = [WeakThis](bool bInCollapsed)
	{
		if (const TSharedPtr<SCurveEditor> This = WeakThis.Pin())
		{
			This->SetGroupCollapsed(bInCollapsed);
		}
	};
	auto SetRows = [WeakThis](bool bInExpanded)
	{
		if (const TSharedPtr<SCurveEditor> This = WeakThis.Pin())
		{
			This->OnSetGroupRowsExpanded.ExecuteIfBound(bInExpanded);
		}
	};

	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.BeginSection("Curves", LOCTEXT("CollapseMenuCurves", "Curves"));
	MenuBuilder.AddMenuEntry(LOCTEXT("ExpandAllCurves", "Expand All Curves"), LOCTEXT("ExpandAllCurvesTooltip", "Expand all of the curve editors here (same as shift+click)"),
		FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetCurves]() { SetCurves(false); })));
	MenuBuilder.AddMenuEntry(LOCTEXT("CollapseAllCurves", "Collapse All Curves"), LOCTEXT("CollapseAllCurvesTooltip", "Collapse all of the curve editors here to previews"),
		FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetCurves]() { SetCurves(true); })));
	MenuBuilder.EndSection();

	if (OnSetGroupRowsExpanded.IsBound())
	{
		MenuBuilder.BeginSection("ExternalCurves", LOCTEXT("CollapseMenuExternalCurves", "External Curves"));
		MenuBuilder.AddMenuEntry(LOCTEXT("ShowAllExternalCurves", "Show All External Curves"), LOCTEXT("ShowAllExternalCurvesTooltip", "Expand the rows of all of the curves here, showing their External Curve settings"),
			FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetRows]() { SetRows(true); })));
		MenuBuilder.AddMenuEntry(LOCTEXT("HideAllExternalCurves", "Hide All External Curves"), LOCTEXT("HideAllExternalCurvesTooltip", "Collapse the rows of all of the curves here, hiding their External Curve settings"),
			FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetRows]() { SetRows(false); })));
		MenuBuilder.EndSection();

		MenuBuilder.BeginSection("Everything", LOCTEXT("CollapseMenuEverything", "Both"));
		MenuBuilder.AddMenuEntry(LOCTEXT("ExpandEverything", "Expand Everything"), LOCTEXT("ExpandEverythingTooltip", "Expand all of the curve editors here and show their External Curve settings"),
			FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetCurves, SetRows]() { SetCurves(false); SetRows(true); })));
		MenuBuilder.AddMenuEntry(LOCTEXT("CollapseEverything", "Collapse Everything"), LOCTEXT("CollapseEverythingTooltip", "Collapse all of the curve editors here and hide their External Curve settings"),
			FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetCurves, SetRows]() { SetCurves(true); SetRows(false); })));
		MenuBuilder.EndSection();
	}

	const FWidgetPath WidgetPath = InMouseEvent.GetEventPath() != nullptr ? *InMouseEvent.GetEventPath() : FWidgetPath();
	FSlateApplication::Get().PushMenu(AsShared(), WidgetPath, MenuBuilder.MakeWidget(), InMouseEvent.GetScreenSpacePosition(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
	return FReply::Handled();
}

void SCurveEditor::SetCollapsed(bool bInCollapsed)
{
	bInCollapsed = bInCollapsed && bAllowCollapse;
	if (bCollapsed == bInCollapsed)
	{
		return;
	}

	bCollapsed = bInCollapsed;
	if (!CollapsedStateKey.IsEmpty())
	{
		UE::CurveEditor::Private::GetCollapsedStates().FindOrAdd(CollapsedStateKey).bCollapsed = bCollapsed;
	}

	if (bCollapsed)
	{
		// Nothing is editable while collapsed
		DragState = EDragState::None;
		CurveToolTip.Reset();
		SetToolTip(CurveToolTip);
	}

	Invalidate(EInvalidateWidgetReason::Layout);
	OnCollapsedChanged.ExecuteIfBound(bCollapsed);
}

int32 SCurveEditor::PaintCollapsed(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	const FGeometry PreviewGeometry = GetCurveAreaGeometry(AllottedGeometry);
	const FVector2f PreviewSize = PreviewGeometry.GetLocalSize();

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, PreviewGeometry.ToPaintGeometry(), FAppStyle::GetBrush("WhiteTexture"), DrawEffects,
		FStyleColors::Panel.GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint());

	// Frame all keys, independent of the expanded editor's view, with a small inset so the line doesn't touch the edges
	float MinInput, MaxInput, MinOutput, MaxOutput;
	if (!GetFramingRange(true, true, MinInput, MaxInput))
	{
		MinInput = 0.0f;
		MaxInput = CONST_DefaultZoomRange;
	}
	if (!GetFramingRange(false, true, MinOutput, MaxOutput))
	{
		MinOutput = 0.0f;
		MaxOutput = CONST_DefaultZoomRange;
	}
	const float Inset = 3.0f;
	const float InputPad = (MaxInput - MinInput) * Inset / FMath::Max(PreviewSize.X - 2.0f * Inset, 1.0f);
	const float OutputPad = (MaxOutput - MinOutput) * Inset / FMath::Max(PreviewSize.Y - 2.0f * Inset, 1.0f);
	FTrackScaleInfo ScaleInfo(MinInput - InputPad, MaxInput + InputPad, MinOutput - OutputPad, MaxOutput + OutputPad, PreviewSize);

	// Always draw the lines, even for color curves normally shown as a gradient, so the preview is never empty
	const int32 CurveLayerId = LayerId + 1;
	OutDrawElements.PushClip(FSlateClippingZone(PreviewGeometry));
	for (const TSharedPtr<FCurveViewModel>& CurveViewModel : CurveViewModels)
	{
		if (CurveViewModel->bIsVisible)
		{
			PaintCurve(CurveViewModel, PreviewGeometry, ScaleInfo, OutDrawElements, CurveLayerId, MyCullingRect, DrawEffects, InWidgetStyle, false);
		}
	}

	// Small (non-interactive) markers where the keys are
	const FSlateBrush* KeyBrush = FAppStyle::GetBrush("CurveEd.CurveKey");
	const FVector2f KeyMarkerSize(5.0f, 5.0f);
	for (const TSharedPtr<FCurveViewModel>& CurveViewModel : CurveViewModels)
	{
		if (CurveViewModel->bIsVisible)
		{
			const FRealCurve* Curve = CurveViewModel->CurveInfo.CurveToEdit;
			const FLinearColor KeyColor = InWidgetStyle.GetColorAndOpacityTint() * CurveViewModel->Color;
			for (auto It = Curve->GetKeyHandleIterator(); It; ++It)
			{
				const FVector2f KeyLocation(ScaleInfo.InputToLocalX(Curve->GetKeyTime(*It)), ScaleInfo.OutputToLocalY(Curve->GetKeyValue(*It)));
				FSlateDrawElement::MakeBox(OutDrawElements, CurveLayerId + 1,
					PreviewGeometry.ToPaintGeometry(KeyMarkerSize, FSlateLayoutTransform(KeyLocation - 0.5f * KeyMarkerSize)),
					KeyBrush, DrawEffects, KeyBrush->GetTint(InWidgetStyle) * KeyColor);
			}
		}
	}
	OutDrawElements.PopClip();

	// The expand arrow
	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, CurveLayerId + 2, InWidgetStyle, bParentEnabled);
}

FVector2f SCurveEditor::GetCurveAreaOffset() const
{
	if (bCollapsed)
	{
		return FVector2f(CONST_CollapsedArrowWidth, CONST_CollapsedVerticalPadding);
	}

	const float HeaderHeight = HeaderWidget.IsValid() ? HeaderWidget->GetDesiredSize().Y : 0.0f;
	const float ValueGutter = bDrawOutputGridNumbers ? CONST_ValueGutterWidth : 0.0f;
	return FVector2f(ValueGutter, HeaderHeight);
}

FGeometry SCurveEditor::GetCurveAreaGeometry(const FGeometry& InWidgetGeometry) const
{
	const FVector2f Offset = GetCurveAreaOffset();
	const float InputGutter = bCollapsed ? CONST_CollapsedVerticalPadding : (bDrawInputGridNumbers ? CONST_InputGutterHeight : 0.0f);
	const FVector2f Size(
		FMath::Max(InWidgetGeometry.GetLocalSize().X - Offset.X, 1.0f),
		FMath::Max(InWidgetGeometry.GetLocalSize().Y - Offset.Y - InputGutter, 1.0f));
	return InWidgetGeometry.MakeChild(Size, FSlateLayoutTransform(Offset));
}

FTrackScaleInfo SCurveEditor::MakeScaleInfo(const FVector2f& InCurveAreaSize) const
{
	// The full editor style uses the same framing padding as the newer curve editor (Editor Preferences > Curve Editor > Frame
	// Input/Output Padding); the compact editors use a smaller fixed inset. Never more than a quarter of the area.
	const float PaddingX = bFullEditorStyle && Settings ? float(Settings->GetFrameInputPadding()) : CONST_CurveInset;
	const float PaddingY = bFullEditorStyle && Settings ? float(Settings->GetFrameOutputPadding()) : CONST_CurveInset;
	const float InsetX = FMath::Min(PaddingX, InCurveAreaSize.X * 0.25f);
	const float InsetY = FMath::Min(PaddingY, InCurveAreaSize.Y * 0.25f);

	const float MinInput = ViewMinInput.Get();
	const float MaxInput = ViewMaxInput.Get();
	const float MinOutput = ViewMinOutput.Get();
	const float MaxOutput = ViewMaxOutput.Get();

	// Convert the pixel inset to curve units so the view range maps to the inset rectangle
	const float InputPad = (MaxInput - MinInput) * InsetX / FMath::Max(InCurveAreaSize.X - 2.0f * InsetX, 1.0f);
	const float OutputPad = (MaxOutput - MinOutput) * InsetY / FMath::Max(InCurveAreaSize.Y - 2.0f * InsetY, 1.0f);

	return FTrackScaleInfo(MinInput - InputPad, MaxInput + InputPad, MinOutput - OutputPad, MaxOutput + OutputPad, InCurveAreaSize);
}

FMargin SCurveEditor::GetGradientEditorPadding() const
{
	// Right of the value gutter and above the time labels, so it spans exactly the curve area's width
	const float InputGutter = bDrawInputGridNumbers ? CONST_InputGutterHeight : 0.0f;
	return FMargin(GetCurveAreaOffset().X, 0.0f, 0.0f, InputGutter);
}

float SCurveEditor::GetGradientViewMinInput() const
{
	// The gradient is drawn inset from the curve area's edge by its border and half a stop handle. Give it the times the curve
	// area shows at those pixels, so a stop and a key at the same time line up (last tick's geometry, as for the header).
	const FVector2f AreaSize = GetCurveAreaGeometry(GetTickSpaceGeometry()).GetLocalSize();
	return MakeScaleInfo(AreaSize).LocalXToInput(CONST_GradientBorderPadding + 0.5f * SColorGradientEditor::GetStopHandleWidth());
}

float SCurveEditor::GetGradientViewMaxInput() const
{
	const FVector2f AreaSize = GetCurveAreaGeometry(GetTickSpaceGeometry()).GetLocalSize();
	return MakeScaleInfo(AreaSize).LocalXToInput(AreaSize.X - CONST_GradientBorderPadding - 0.5f * SColorGradientEditor::GetStopHandleWidth());
}

TSharedRef<SWidget> SCurveEditor::CreateCurveSelectionWidget() const
{
	TSharedRef<SVerticalBox> CurveBox = SNew(SVerticalBox);
	if (CurveViewModels.Num() > 1)
	{
		// Only create curve controls if there are more than one.
		for (auto CurveViewModel : CurveViewModels)
		{
			CurveBox->AddSlot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.Padding(0, 0, 5, 0)
				.FillWidth(1.0f)
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle("CurveEd.LabelFont"))
					.ColorAndOpacity(CurveViewModel->Color)
					.Text(FText::FromName(CurveViewModel->CurveInfo.CurveName))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Fill)
				[
					SNew(SCheckBox)
					.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked(this, &SCurveEditor::IsCurveVisible, CurveViewModel)
					.OnCheckStateChanged(const_cast<SCurveEditor*>(this), &SCurveEditor::OnCurveIsVisibleChanged, CurveViewModel)
					.ToolTipText(this, &SCurveEditor::GetIsCurveVisibleToolTip, CurveViewModel)
					.CheckedImage(FAppStyle::Get().GetBrush("Icons.Visible"))
					.CheckedHoveredImage(FAppStyle::Get().GetBrush("Icons.Visible"))
					.CheckedPressedImage(FAppStyle::Get().GetBrush("Icons.Visible"))
					.UncheckedImage(FAppStyle::Get().GetBrush("Icons.Hidden"))
					.UncheckedHoveredImage(FAppStyle::Get().GetBrush("Icons.Hidden"))
					.UncheckedPressedImage(FAppStyle::Get().GetBrush("Icons.Hidden"))
					.Padding(8.0f)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Fill)
				.Padding(2, 0, 0, 0)
				[
					SNew(SCheckBox)
					.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.IsChecked(this, &SCurveEditor::IsCurveLocked, CurveViewModel)
					.OnCheckStateChanged(const_cast<SCurveEditor*>(this), &SCurveEditor::OnCurveIsLockedChanged, CurveViewModel)
					.ToolTipText(this, &SCurveEditor::GetIsCurveLockedToolTip, CurveViewModel)
					.CheckedImage(FAppStyle::Get().GetBrush("Icons.Lock"))
					.CheckedHoveredImage(FAppStyle::Get().GetBrush("Icons.Lock"))
					.CheckedPressedImage(FAppStyle::Get().GetBrush("Icons.Lock"))
					.UncheckedImage(FAppStyle::Get().GetBrush("Icons.Unlock"))
					.UncheckedHoveredImage(FAppStyle::Get().GetBrush("Icons.Unlock"))
					.UncheckedPressedImage(FAppStyle::Get().GetBrush("Icons.Unlock"))
					.Padding(8.0f)
					.Visibility(bCanEditTrack ? EVisibility::Visible : EVisibility::Collapsed)
				]
			];
		}
	}

	TSharedRef<SBorder> Border = SNew(SBorder)
		.Padding(FMargin(3, 2, 2, 2))
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.3f))
		[
			CurveBox
		];

	return Border;
}

void SCurveEditor::PushWarningMenu( FVector2D Position, const FText& Message )
{
	WarningMessageText->SetError(Message);

	FSlateApplication::Get().PushMenu(
		SharedThis( this ),
		FWidgetPath(),
		WarningMessageText->AsWidget(),
		FVector2f(Position),
		FPopupTransitionEffect( FPopupTransitionEffect::ContextMenu));
}

void SCurveEditor::PushKeyMenu(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	FMenuBuilder MenuBuilder(true, Commands.ToSharedRef());
	MenuBuilder.BeginSection("CurveEditorInterpolation", LOCTEXT("KeyInterpolationMode", "Key Interpolation"));
	{
		MenuBuilder.AddMenuEntry(FCurveEditorCommands::Get().InterpolationCubicAuto);
		MenuBuilder.AddMenuEntry(FCurveEditorCommands::Get().InterpolationCubicUser);
		MenuBuilder.AddMenuEntry(FCurveEditorCommands::Get().InterpolationCubicBreak);
		MenuBuilder.AddMenuEntry(FCurveEditorCommands::Get().InterpolationLinear);
		MenuBuilder.AddMenuEntry(FCurveEditorCommands::Get().InterpolationConstant);
	}
	MenuBuilder.EndSection(); //CurveEditorInterpolation

	MenuBuilder.BeginSection("CurveEditorTangents", LOCTEXT("Tangents", "Tangents"));
	{
		MenuBuilder.AddMenuEntry(FCurveEditorCommands::Get().FlattenTangents);
		MenuBuilder.AddMenuEntry(FCurveEditorCommands::Get().StraightenTangents);
	}
	MenuBuilder.EndSection(); //CurveEditorTangents

	FWidgetPath WidgetPath = InMouseEvent.GetEventPath() != nullptr ? *InMouseEvent.GetEventPath() : FWidgetPath();
	FVector2f Position = InMouseEvent.GetScreenSpacePosition();
	FSlateApplication::Get().PushMenu(
		SharedThis( this ),
		WidgetPath,
		MenuBuilder.MakeWidget(),
		Position,
		FPopupTransitionEffect( FPopupTransitionEffect::ContextMenu));
}


FVector2D SCurveEditor::ComputeDesiredSize( float ) const
{
	if (bCollapsed)
	{
		return FVector2D(DesiredSize.Get().X, CONST_CollapsedHeight);
	}
	return DesiredSize.Get();
}

EVisibility SCurveEditor::GetCurveAreaVisibility() const
{
	return AreCurvesVisible() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SCurveEditor::GetCurveSelectorVisibility() const
{
	return  (IsHovered() || (false == bHideUI)) && bShowCurveSelector ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SCurveEditor::GetEditVisibility() const
{
	return (SelectedKeys.Num() > 0) && (IsHovered() || (false == bHideUI)) ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SCurveEditor::GetColorGradientVisibility() const
{
	return IsGradientEditorVisible() && IsLinearColorCurve() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SCurveEditor::GetZoomButtonVisibility() const
{
	return (IsHovered() || (false == bHideUI)) && bShowZoomButtons ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SCurveEditor::GetTimeEditVisibility() const
{
	if (GetEditVisibility().IsVisible())
	{
		return ShowTimeInFrames() ? EVisibility::Collapsed : EVisibility::Visible;
	}
	return EVisibility::Collapsed;
}

EVisibility SCurveEditor::GetFrameEditVisibility() const
{
	if (GetEditVisibility().IsVisible())
	{
		return ShowTimeInFrames() ? EVisibility::Visible : EVisibility::Collapsed;
	}
	return EVisibility::Collapsed;
}

bool SCurveEditor::GetInputEditEnabled() const
{
	bool bKeysOnSameCurves = false;
	for (int32 SelectedIndex = 0; SelectedIndex < SelectedKeys.Num() - 1; SelectedIndex++)
	{
		for (int32 CompareIndex = SelectedIndex + 1; CompareIndex < SelectedKeys.Num(); CompareIndex++)
		{
			if (SelectedKeys[SelectedIndex].Curve == SelectedKeys[CompareIndex].Curve)
			{
				bKeysOnSameCurves = true;
				break;
			}
		}
	}
	return (SelectedKeys.Num() == 1) || !bKeysOnSameCurves;
}

int32 SCurveEditor::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const
{
	if (bCollapsed)
	{
		return PaintCollapsed(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	}

	// Rendering info
	bool bEnabled = ShouldBeEnabled( bParentEnabled );
	ESlateDrawEffect DrawEffects = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	const FSlateBrush* WhiteBrush = FAppStyle::GetBrush("WhiteTexture");

	// Curves are drawn below the header and inside the axis label gutters
	const FGeometry CurveAreaGeometry = GetCurveAreaGeometry(AllottedGeometry);
	const FVector2f CurveAreaSize = CurveAreaGeometry.GetLocalSize();

	// Positioning info
	FTrackScaleInfo ScaleInfo = MakeScaleInfo(CurveAreaSize);

	int32 ChildrenLayerId = LayerId;
	if (!FMath::IsNearlyEqual(ViewMinInput.Get(), ViewMaxInput.Get()) && !FMath::IsNearlyEqual(ViewMinOutput.Get(), ViewMaxOutput.Get()))
	{
		// Curve area background
		int32 BackgroundLayerId = LayerId;
		FSlateDrawElement::MakeBox
			(
			OutDrawElements,
			BackgroundLayerId,
			CurveAreaGeometry.ToPaintGeometry(),
			WhiteBrush,
			DrawEffects,
			(bFullEditorStyle ? FStyleColors::Panel.GetColor(InWidgetStyle) : CONST_CurveAreaColor) * InWidgetStyle.GetColorAndOpacityTint()
			);

		OutDrawElements.PushClip(FSlateClippingZone(CurveAreaGeometry));

		// Draw background to indicate valid timeline area
		float ZeroInputX = ScaleInfo.InputToLocalX(0.f);

		// timeline background
		float TimelineMaxX = ScaleInfo.InputToLocalX(TimelineLength.Get());
		FSlateDrawElement::MakeBox
			(
			OutDrawElements,
			BackgroundLayerId,
			CurveAreaGeometry.ToPaintGeometry(FVector2f(TimelineMaxX - ZeroInputX, CurveAreaSize.Y), FSlateLayoutTransform(FVector2f(ZeroInputX, 0.f))),
			WhiteBrush,
			DrawEffects,
			CONST_TimelineAreaTint * InWidgetStyle.GetColorAndOpacityTint()
			);

		// grid lines.
		int32 GridLineLayerId = BackgroundLayerId + 1;
		PaintGridLines(CurveAreaGeometry, ScaleInfo, OutDrawElements, GridLineLayerId, MyCullingRect, DrawEffects);

		// Zero lines (the full editor has none: as in the newer curve editor, zero is just a grid line when it falls on the grid)
		int32 ZeroLineLayerId = GridLineLayerId + 1;
		if (!bFullEditorStyle)
		{
			// time=0 line
			TArray<FVector2f> ZeroLinePoints;
			ZeroLinePoints.Add(FVector2f(ZeroInputX, 0));
			ZeroLinePoints.Add(FVector2f(ZeroInputX, CurveAreaSize.Y));
			FSlateDrawElement::MakeLines(OutDrawElements, ZeroLineLayerId, CurveAreaGeometry.ToPaintGeometry(), ZeroLinePoints, DrawEffects, FLinearColor::White, false);

			// value=0 line
			if (AreCurvesVisible())
			{
				FSlateDrawElement::MakeBox(OutDrawElements, ZeroLineLayerId,
					CurveAreaGeometry.ToPaintGeometry(FVector2f(CurveAreaSize.X, 1), FSlateLayoutTransform(FVector2f(0.f, ScaleInfo.OutputToLocalY(0.f)))),
					WhiteBrush, DrawEffects, WhiteBrush->GetTint(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint());
			}
		}

		int32 LockedCurveLayerID = ZeroLineLayerId + 1;
		int32 CurveLayerId = LockedCurveLayerID + 1;

		int32 KeyLayerId = CurveLayerId + 1;
		int32 SelectedKeyLayerId = KeyLayerId + 1;

		bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

		if( AreCurvesVisible() )
		{
			//Paint the curves, unlocked curves will be on top
			for ( auto CurveViewModel : CurveViewModels )
			{
				if (CurveViewModel->bIsVisible)
				{
					PaintCurve(CurveViewModel, CurveAreaGeometry, ScaleInfo, OutDrawElements, CurveViewModel->bIsLocked ? LockedCurveLayerID : CurveLayerId, MyCullingRect, DrawEffects, InWidgetStyle, bAnyCurveViewModelsSelected);
				}
			}

			//Paint the keys on top of the curve
			for (auto CurveViewModel : CurveViewModels)
			{
				if (CurveViewModel->bIsVisible)
				{
					PaintKeys(CurveViewModel, ScaleInfo, OutDrawElements, KeyLayerId, SelectedKeyLayerId, CurveAreaGeometry, MyCullingRect, DrawEffects, InWidgetStyle, bAnyCurveViewModelsSelected);
				}
			}
		}

		OutDrawElements.PopClip();

		// Curve area border (the full editor has none, as in the newer curve editor)
		if (!bFullEditorStyle)
		{
			TArray<FVector2f> BorderPoints;
			BorderPoints.Add(FVector2f(0.f, 0.f));
			BorderPoints.Add(FVector2f(CurveAreaSize.X, 0.f));
			BorderPoints.Add(FVector2f(CurveAreaSize.X, CurveAreaSize.Y));
			BorderPoints.Add(FVector2f(0.f, CurveAreaSize.Y));
			BorderPoints.Add(FVector2f(0.f, 0.f));
			FSlateDrawElement::MakeLines(OutDrawElements, SelectedKeyLayerId, CurveAreaGeometry.ToPaintGeometry(), BorderPoints, DrawEffects, FLinearColor(1.0f, 1.0f, 1.0f, 0.1f), false);
		}

		PaintAxisLabels(AllottedGeometry, CurveAreaGeometry, ScaleInfo, OutDrawElements, SelectedKeyLayerId, DrawEffects);

		ChildrenLayerId = SelectedKeyLayerId + 1;
	}

	// Paint children (header, curve selector, gradient editor)
	int32 MarqueeLayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, ChildrenLayerId, InWidgetStyle, bParentEnabled);

	// Paint marquee
	if (DragState == EDragState::MarqueeSelect)
	{
		PaintMarquee(CurveAreaGeometry, MyCullingRect, OutDrawElements, MarqueeLayerId);
	}

	return MarqueeLayerId + 1;
}

void SCurveEditor::PaintCurve(TSharedPtr<FCurveViewModel> CurveViewModel, const FGeometry &AllottedGeometry, FTrackScaleInfo &ScaleInfo, FSlateWindowElementList &OutDrawElements,
	int32 LayerId, const FSlateRect& MyCullingRect, ESlateDrawEffect DrawEffects, const FWidgetStyle &InWidgetStyle, bool bAnyCurveViewModelsSelected )const
{
	if (CurveViewModel.IsValid())
	{
		if (bDrawCurve)
		{
			// Full editor style, as in the newer curve editor: 2px lines, thicker for the curve under the mouse. Compact editors: 1px.
			const float Thickness = !bFullEditorStyle ? 1.0f : (HoveredCurveViewModel.Pin() == CurveViewModel ? 3.5f : 2.0f);

			FLinearColor Color = InWidgetStyle.GetColorAndOpacityTint() * CurveViewModel->Color;

			// Fade out curves that are not selected.
			if (!CurveViewModel->bIsSelected && bAnyCurveViewModelsSelected)
			{
				Color *= FLinearColor(1.0f,1.0f,1.0f,0.2f); 
			}

			// Fade out curves which are locked.
			if(CurveViewModel->bIsLocked)
			{
				Color *= FLinearColor(1.0f,1.0f,1.0f,0.35f); 
			}

			TArray<FVector2f> LinePoints;
			int32 CurveDrawInterval = 1;

			FRealCurve* Curve = CurveViewModel->CurveInfo.CurveToEdit;
			const float NumKeys = Curve->GetNumKeys();

			if (NumKeys < 2) 
			{
				//Not enough point, just draw flat line
				float Value = Curve->Eval(0.0f);
				float Y = ScaleInfo.OutputToLocalY(Value);
				LinePoints.Add(FVector2f(0.0f, Y));
				LinePoints.Add(FVector2f(AllottedGeometry.GetLocalSize().X, Y));

				FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, Color, true, Thickness);
				LinePoints.Empty();
			}
			else
			{
				TArray<FKeyHandle> KeyHandles;
				TArray<TPair<float,float>> Key_TimeValuePairs;
				KeyHandles.Reserve(NumKeys);
				Key_TimeValuePairs.Reserve(NumKeys);
				for (auto It = Curve->GetKeyHandleIterator(); It; ++It)
				{
					const FKeyHandle& KeyHandle = *It;

					KeyHandles.Add(KeyHandle);
					Key_TimeValuePairs.Emplace(Curve->GetKeyTimeValuePair(KeyHandle));
				}

				//Add arrive and exit lines, following the curve's pre- and post-infinity extrapolation
				{
					float ArriveX = ScaleInfo.InputToLocalX(Key_TimeValuePairs[0].Key);
					float ArriveY = ScaleInfo.OutputToLocalY(Key_TimeValuePairs[0].Value);
					float LeaveY  = ScaleInfo.OutputToLocalY(Key_TimeValuePairs.Last().Value);
					float LeaveX  = ScaleInfo.InputToLocalX(Key_TimeValuePairs.Last().Key);
					const float WidgetWidth = AllottedGeometry.GetLocalSize().X;

					// Samples the curve a pixel apart between two on-screen X positions (clamped to the widget)
					auto AddExtrapolatedPoints = [Curve, &ScaleInfo, &LinePoints, WidgetWidth](float StartX, float EndX)
					{
						StartX = FMath::Max(StartX, 0.0f);
						EndX = FMath::Min(EndX, WidgetWidth);
						for (float X = StartX; X < EndX; X += 1.0f)
						{
							LinePoints.Add(FVector2f(X, ScaleInfo.OutputToLocalY(Curve->Eval(ScaleInfo.LocalXToInput(X)))));
						}
					};

					//Arrival line
					if (Curve->PreInfinityExtrap == RCCE_Constant || Curve->PreInfinityExtrap == RCCE_None)
					{
						LinePoints.Add(FVector2f(0.0f, ArriveY));
					}
					else
					{
						AddExtrapolatedPoints(0.0f, ArriveX);
					}
					LinePoints.Add(FVector2f(ArriveX, ArriveY));
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, Color, true, Thickness);
					LinePoints.Empty();

					//Leave line
					LinePoints.Add(FVector2f(LeaveX, LeaveY));
					if (Curve->PostInfinityExtrap == RCCE_Constant || Curve->PostInfinityExtrap == RCCE_None)
					{
						LinePoints.Add(FVector2f(WidgetWidth, LeaveY));
					}
					else
					{
						AddExtrapolatedPoints(LeaveX + 1.0f, WidgetWidth + 1.0f);
					}
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, Color, true, Thickness);
					LinePoints.Empty();
				}


				//Add enclosed segments
				for (int32 i = 0;i<NumKeys-1;++i)
				{
					TArray<FVector2D> SegmentPoints;
					CreateLinesForSegment(Curve, Curve->GetKeyInterpMode(KeyHandles[i]), Key_TimeValuePairs[i], Key_TimeValuePairs[i+1], SegmentPoints, ScaleInfo);
					for (const FVector2D& SegmentPoint : SegmentPoints)
					{
						LinePoints.Add(FVector2f(SegmentPoint));
					}
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, Color, true, Thickness);
					LinePoints.Empty();
				}
			}
		}
	}
}


void SCurveEditor::CreateLinesForSegment( FRealCurve* Curve, ERichCurveInterpMode InterpMode, const TPair<float,float>& Key1_TimeValue, const TPair<float,float>& Key2_TimeValue, TArray<FVector2D>& Points, FTrackScaleInfo &ScaleInfo ) const
{
	switch(InterpMode)
	{
	case RCIM_Constant:
		{
			//@todo: should really only need 3 points here but something about the line rendering isn't quite behaving as I'd expect, so need extras
			Points.Add(FVector2D(Key1_TimeValue.Key, Key1_TimeValue.Value));
			Points.Add(FVector2D(Key2_TimeValue.Key, Key1_TimeValue.Value));
			Points.Add(FVector2D(Key2_TimeValue.Key, Key1_TimeValue.Value));
			Points.Add(FVector2D(Key2_TimeValue.Key, Key2_TimeValue.Value));
			Points.Add(FVector2D(Key2_TimeValue.Key, Key1_TimeValue.Value));
		}break;
	case RCIM_Linear:
		{
			Points.Add(FVector2D(Key1_TimeValue.Key, Key1_TimeValue.Value));
			Points.Add(FVector2D(Key2_TimeValue.Key, Key2_TimeValue.Value));
		}break;
	case RCIM_Cubic:
		{
			const float StepSize = 1.0f;
			//clamp to screen to avoid massive slowdown when zoomed in
			float StartX	= FMath::Max(ScaleInfo.InputToLocalX(Key1_TimeValue.Key), 0.0f) ;
			float EndX		= FMath::Min(ScaleInfo.InputToLocalX(Key2_TimeValue.Key),ScaleInfo.WidgetSize.X);
			for(;StartX<EndX; StartX += StepSize)
			{
				float CurveIn = ScaleInfo.LocalXToInput(FMath::Min(StartX,EndX));
				float CurveOut = Curve->Eval(CurveIn);
				Points.Add(FVector2D(CurveIn,CurveOut));
			}
			Points.Add(FVector2D(Key2_TimeValue.Key,Key2_TimeValue.Value));

		}break;
	}

	//Transform to screen
	for(auto It = Points.CreateIterator();It;++It)
	{
		FVector2D Vec2D = *It;
		Vec2D.X = ScaleInfo.InputToLocalX(Vec2D.X);
		Vec2D.Y = ScaleInfo.OutputToLocalY(Vec2D.Y);
		*It = Vec2D;
	}
}

void SCurveEditor::PaintKeys(TSharedPtr<FCurveViewModel> CurveViewModel, FTrackScaleInfo &ScaleInfo, FSlateWindowElementList &OutDrawElements, int32 LayerId, int32 SelectedLayerId, const FGeometry &AllottedGeometry, const FSlateRect& MyCullingRect, ESlateDrawEffect DrawEffects, const FWidgetStyle &InWidgetStyle, bool bAnyCurveViewModelsSelected ) const
{
	// Full editor style, as in the newer curve editor: unselected keys use a brighter version of the curve's color (desaturated
	// if the curve is locked), selected keys use the curve editor's selection color. Compact editors: white keys (dark if locked),
	// with the selected key brush.
	const FLinearColor KeyColor = bFullEditorStyle ? GetKeyDrawColor(CurveViewModel)
		: (CurveViewModel->bIsLocked ? FLinearColor(0.1f,0.1f,0.1f,1.f) : InWidgetStyle.GetColorAndOpacityTint());
	const FLinearColor SelectedKeyColor = bFullEditorStyle ? (Settings ? Settings->GetSelectionColor() : FLinearColor::White) : KeyColor;

	const bool bHasRichCurves = HasRichCurves();

	// Iterate over each key
	ERichCurveInterpMode LastInterpMode = RCIM_Linear;
	FRealCurve* Curve = CurveViewModel->CurveInfo.CurveToEdit;
	for (auto It(Curve->GetKeyHandleIterator()); It; ++It)
	{
		FKeyHandle KeyHandle = *It;

		// Work out where it is
		FVector2D KeyLocation(
			ScaleInfo.InputToLocalX(Curve->GetKeyTime(KeyHandle)),
			ScaleInfo.OutputToLocalY(Curve->GetKeyValue(KeyHandle)));
		FVector2f KeyIconLocation = FVector2f(KeyLocation) - (CONST_KeySize / 2);

		// Get brush: in the full editor style the key's shape shows its interpolation, as in the newer curve editor
		bool IsSelected = IsKeySelected(FSelectedCurveKey(Curve,KeyHandle));
		const FSlateBrush* KeyBrush = bFullEditorStyle ? GetKeyBrush(Curve->GetKeyInterpMode(KeyHandle))
			: (IsSelected ? FAppStyle::GetBrush("CurveEd.CurveKeySelected") : FAppStyle::GetBrush("CurveEd.CurveKey"));
		int32 LayerToUse = IsSelected ? SelectedLayerId: LayerId;

		// Fade out keys that are not selected and whose curve is not selected as well.
		FLinearColor SelectionTint = !CurveViewModel->bIsSelected && !IsSelected && bAnyCurveViewModelsSelected ? FLinearColor(1.0f,1.0f,1.0f,0.2f) : FLinearColor(1.0f,1.0f,1.0f,1.0f); 

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerToUse,
			AllottedGeometry.ToPaintGeometry( CONST_KeySize, FSlateLayoutTransform(KeyIconLocation) ),
			KeyBrush,
			DrawEffects,
			KeyBrush->GetTint( InWidgetStyle ) * InWidgetStyle.GetColorAndOpacityTint() * (IsSelected ? SelectedKeyColor : KeyColor) * SelectionTint
			);

		//Handle drawing the tangent controls for curve
		bool bIsTangentSelected = false;
		bool bIsArrivalSelected = false;
		bool bIsLeaveSelected = false;
		if (bHasRichCurves)
		{
			FRichCurve* RichCurve = (FRichCurve*)Curve;
			if (IsTangentVisible(RichCurve, KeyHandle, bIsTangentSelected, bIsArrivalSelected, bIsLeaveSelected) && (RichCurve->GetKeyInterpMode(KeyHandle) == RCIM_Cubic || LastInterpMode == RCIM_Cubic))
			{
				if (bFullEditorStyle)
				{
					PaintTangentFullStyle(CurveViewModel, ScaleInfo, RichCurve, KeyHandle, KeyLocation, OutDrawElements, LayerId, AllottedGeometry, DrawEffects, LayerToUse, InWidgetStyle, bIsTangentSelected, bIsArrivalSelected, bIsLeaveSelected, bAnyCurveViewModelsSelected);
				}
				else
				{
					PaintTangent(CurveViewModel, ScaleInfo, RichCurve, KeyHandle, KeyLocation, OutDrawElements, LayerId, AllottedGeometry, MyCullingRect, DrawEffects, LayerToUse, InWidgetStyle, bIsTangentSelected, bIsArrivalSelected, bIsLeaveSelected, bAnyCurveViewModelsSelected);
				}
			}
		}

		LastInterpMode = Curve->GetKeyInterpMode(KeyHandle);
	}
}


void SCurveEditor::PaintTangent( TSharedPtr<FCurveViewModel> CurveViewModel, FTrackScaleInfo &ScaleInfo, FRichCurve* Curve, FKeyHandle KeyHandle, FVector2D KeyLocation, FSlateWindowElementList &OutDrawElements, int32 LayerId, const FGeometry &AllottedGeometry, const FSlateRect& MyCullingRect, ESlateDrawEffect DrawEffects, int32 LayerToUse, const FWidgetStyle &InWidgetStyle, bool bTangentSelected, bool bIsArrivalSelected, bool bIsLeaveSelected, bool bAnyCurveViewModelsSelected ) const
{
	FVector2D ArriveTangentLocation, LeaveTangentLocation;
	GetTangentPoints(ScaleInfo, FSelectedCurveKey(Curve,KeyHandle), ArriveTangentLocation, LeaveTangentLocation);

	FVector2f ArriveTangentIconLocation = FVector2f(ArriveTangentLocation) - (CONST_TangentSize / 2);
	FVector2f LeaveTangentIconLocation = FVector2f(LeaveTangentLocation) - (CONST_TangentSize / 2);

	const FSlateBrush* TangentBrush = FAppStyle::GetBrush("CurveEd.Tangent");
	const FSlateBrush* TangentBrushSelected = FAppStyle::GetBrush("CurveEd.TangentSelected");
	const FLinearColor TangentColor = FAppStyle::GetColor("CurveEd.TangentColor");
	const FLinearColor TangentColorSelected = FAppStyle::GetColor("CurveEd.TangentColorSelected");

	bool LeaveTangentSelected = bTangentSelected && bIsLeaveSelected;
	bool ArriveTangentSelected = bTangentSelected && bIsArrivalSelected;

	FLinearColor LeaveSelectionTint = !CurveViewModel->bIsSelected && !LeaveTangentSelected && bAnyCurveViewModelsSelected ? FLinearColor(1.0f,1.0f,1.0f,0.2f) : FLinearColor(1.0f,1.0f,1.0f,1.0f);
	FLinearColor ArriveSelectionTint = !CurveViewModel->bIsSelected && !ArriveTangentSelected && bAnyCurveViewModelsSelected ? FLinearColor(1.0f,1.0f,1.0f,0.2f) : FLinearColor(1.0f,1.0f,1.0f,1.0f);

	//Add lines from tangent control point to 'key'
	TArray<FVector2f> LinePoints;
	LinePoints.Add(FVector2f(KeyLocation));
	LinePoints.Add(FVector2f(ArriveTangentLocation));
	FSlateDrawElement::MakeLines(
		OutDrawElements,
		LayerId,
		AllottedGeometry.ToPaintGeometry(),
		LinePoints,
		DrawEffects,
		ArriveTangentSelected ? TangentColorSelected * ArriveSelectionTint : TangentColor * ArriveSelectionTint
		);

	LinePoints.Empty();
	LinePoints.Add(FVector2f(KeyLocation));
	LinePoints.Add(FVector2f(LeaveTangentLocation));
	FSlateDrawElement::MakeLines(
		OutDrawElements,
		LayerId,
		AllottedGeometry.ToPaintGeometry(),
		LinePoints,
		DrawEffects,
		LeaveTangentSelected ? TangentColorSelected * LeaveSelectionTint : TangentColor * LeaveSelectionTint
		);

	//Arrive tangent control
	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerToUse,
		AllottedGeometry.ToPaintGeometry( CONST_TangentSize, FSlateLayoutTransform(ArriveTangentIconLocation) ),
		ArriveTangentSelected ? TangentBrushSelected : TangentBrush,
		DrawEffects,
		ArriveTangentSelected ? TangentBrushSelected->GetTint( InWidgetStyle ) * ArriveSelectionTint : TangentBrush->GetTint( InWidgetStyle ) * InWidgetStyle.GetColorAndOpacityTint() * ArriveSelectionTint
		);
	//Leave tangent control
	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerToUse,
		AllottedGeometry.ToPaintGeometry( CONST_TangentSize, FSlateLayoutTransform(LeaveTangentIconLocation) ),
		LeaveTangentSelected ? TangentBrushSelected : TangentBrush,
		DrawEffects,
		LeaveTangentSelected ? TangentBrushSelected->GetTint( InWidgetStyle ) * LeaveSelectionTint : TangentBrush->GetTint( InWidgetStyle ) * InWidgetStyle.GetColorAndOpacityTint() * LeaveSelectionTint
		);
}

void SCurveEditor::PaintTangentFullStyle(TSharedPtr<FCurveViewModel> CurveViewModel, FTrackScaleInfo& ScaleInfo, FRichCurve* Curve, FKeyHandle KeyHandle, FVector2D KeyLocation, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& AllottedGeometry, ESlateDrawEffect DrawEffects, int32 LayerToUse, const FWidgetStyle& InWidgetStyle, bool bTangentSelected, bool bIsArrivalSelected, bool bIsLeaveSelected, bool bAnyCurveViewModelsSelected) const
{
	FVector2D ArriveTangentLocation, LeaveTangentLocation;
	GetTangentPoints(ScaleInfo, FSelectedCurveKey(Curve,KeyHandle), ArriveTangentLocation, LeaveTangentLocation);

	// As in the newer curve editor: the handle and its line share the key's color, or the selection color when selected
	const FSlateBrush* TangentBrush = FAppStyle::GetBrush("GenericCurveEditor.TangentHandle");
	const FLinearColor TangentColor = GetKeyDrawColor(CurveViewModel) * InWidgetStyle.GetColorAndOpacityTint();
	const FLinearColor TangentColorSelected = (Settings ? Settings->GetSelectionColor() : FLinearColor::White) * InWidgetStyle.GetColorAndOpacityTint();

	auto PaintHandle = [&](const FVector2D& InTangentLocation, bool bInSelected)
	{
		// Fade out tangents whose curve is not selected (when other curves are)
		const FLinearColor SelectionTint = !CurveViewModel->bIsSelected && !bInSelected && bAnyCurveViewModelsSelected ? FLinearColor(1.0f,1.0f,1.0f,0.2f) : FLinearColor(1.0f,1.0f,1.0f,1.0f);
		const FLinearColor Color = (bInSelected ? TangentColorSelected : TangentColor) * SelectionTint;

		// The line starts at the edge of the key rather than its center
		const FVector2D ToHandle = InTangentLocation - KeyLocation;
		const FVector2D LineStart = ToHandle.SizeSquared() > FMath::Square(0.5 * CONST_KeySize.X)
			? KeyLocation + ToHandle.GetSafeNormal() * (0.5 * CONST_KeySize.X)
			: KeyLocation;

		TArray<FVector2f> LinePoints;
		LinePoints.Add(FVector2f(LineStart));
		LinePoints.Add(FVector2f(InTangentLocation));
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, Color, true, 1.0f);

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerToUse,
			AllottedGeometry.ToPaintGeometry( CONST_FullTangentSize, FSlateLayoutTransform(FVector2f(InTangentLocation) - (CONST_FullTangentSize / 2)) ),
			TangentBrush,
			DrawEffects,
			TangentBrush->GetTint( InWidgetStyle ) * Color
			);
	};

	PaintHandle(ArriveTangentLocation, bTangentSelected && bIsArrivalSelected);
	PaintHandle(LeaveTangentLocation, bTangentSelected && bIsLeaveSelected);
}

FLinearColor SCurveEditor::GetKeyDrawColor(const TSharedPtr<FCurveViewModel>& InCurveViewModel) const
{
	// The curve's color, brightened (saturation x 1.1, value x 2) as in the newer curve editor; desaturated for locked curves
	const FLinearColor CurveColor = InCurveViewModel->bIsLocked ? InCurveViewModel->Color.Desaturate(0.6f) : InCurveViewModel->Color;
	FLinearColor HSV = CurveColor.LinearRGBToHSV();
	HSV.G = FMath::Clamp(HSV.G * 1.1f, 0.0f, 1.0f);
	HSV.B = HSV.B * 2.0f;
	FLinearColor KeyColor = HSV.HSVToLinearRGB();
	KeyColor.A = CurveColor.A;
	return KeyColor;
}

const FSlateBrush* SCurveEditor::GetKeyBrush(ERichCurveInterpMode InInterpMode)
{
	// The key's shape shows its interpolation, as in the newer curve editor
	switch (InInterpMode)
	{
	case RCIM_Cubic:
		return FAppStyle::GetBrush("GenericCurveEditor.CubicKey");
	case RCIM_Linear:
		return FAppStyle::GetBrush("GenericCurveEditor.LinearKey");
	case RCIM_Constant:
		return FAppStyle::GetBrush("GenericCurveEditor.ConstantKey");
	default:
		return FAppStyle::GetBrush("GenericCurveEditor.Key");
	}
}


float SCurveEditor::CalcGridLineStepDistancePow2(double RawValue)
{
	return float(double(FMath::RoundUpToPowerOfTwo(uint32(RawValue*1024.0))>>1)/1024.0);
}

namespace UE::CurveEditor::Private
{
	/** Grid spacing as in the newer curve editor: a "nice" 1, 2 or 5 x 10^n step close to the desired on-screen spacing */
	static double ComputeGridStep(double InUnitsPerPixel, double InDesiredPixels)
	{
		const double RawStep = InUnitsPerPixel * InDesiredPixels;
		if (!(RawStep > 0.0) || !FMath::IsFinite(RawStep))
		{
			return 0.0;
		}

		const double Order = FMath::Pow(10.0, FMath::FloorToDouble(FMath::LogX(10.0, RawStep)));
		const double Scale = RawStep / Order;
		const double Base = Scale < 1.5 ? 1.0 : (Scale < 3.5 ? 2.0 : (Scale < 7.5 ? 5.0 : 10.0));
		return Base * Order;
	}

	/** Minor grid lines per major grid line, as in the newer curve editor */
	static constexpr int32 GridMinorDivisions = 4;

	/** Major vertical (value) grid step: about a fifth of the curve area's height, as in the newer curve editor */
	static double GetValueGridStep(const FTrackScaleInfo& InScaleInfo)
	{
		return InScaleInfo.PixelsPerOutput > 0.0f ? ComputeGridStep(1.0 / InScaleInfo.PixelsPerOutput, FMath::Max(InScaleInfo.WidgetSize.Y / 5.0, 24.0)) : 0.0;
	}
}

float SCurveEditor::GetTimeStep(FTrackScaleInfo &ScaleInfo) const
{
	if (!bFullEditorStyle)
	{
		// Compact (inline) editors: power of two steps
		const float MaxGridPixelSpacing = 150.0f;
		const float GridPixelSpacing = FMath::Min(ScaleInfo.WidgetSize.GetMin()/1.5f, MaxGridPixelSpacing);
		double MaxTimeStep = ScaleInfo.LocalXToInput(ViewMinInput.Get() + GridPixelSpacing) - ScaleInfo.LocalXToInput(ViewMinInput.Get());
		return CalcGridLineStepDistancePow2(MaxTimeStep);
	}

	// Full editor: major horizontal (time) grid step about 120 pixels apart, as in the newer curve editor
	return ScaleInfo.PixelsPerInput > 0.0f ? float(UE::CurveEditor::Private::ComputeGridStep(1.0 / ScaleInfo.PixelsPerInput, 120.0)) : 0.0f;
}

void SCurveEditor::PaintGridLinesCompact(const FGeometry &AllottedGeometry, FTrackScaleInfo &ScaleInfo, FSlateWindowElementList &OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffects) const
{
	const float MaxGridPixelSpacing = 150.0f;

	const float GridPixelSpacing = FMath::Min(ScaleInfo.WidgetSize.GetMin()/1.5f, MaxGridPixelSpacing);

	//Vertical grid(time)
	{
		float TimeStep = GetTimeStep(ScaleInfo);
		float ScreenStepTime = ScaleInfo.InputToLocalX(TimeStep) -  ScaleInfo.InputToLocalX(0.0f);

		if(ScreenStepTime >= 1.0f)
		{
			float StartTime = ScaleInfo.LocalXToInput(0.0f);
			TArray<FVector2f> LinePoints;

			//draw vertical grid lines
			float StartOffset = -FMath::Fractional(StartTime / TimeStep)*ScreenStepTime;
			for(float X = StartOffset;X< AllottedGeometry.GetLocalSize().X;X+= ScreenStepTime)
			{
				if(SMALL_NUMBER < FMath::Abs(X)) //don't show at 0 to avoid overlapping with center axis
				{
					LinePoints.Add(FVector2f(X, 0.0f));
					LinePoints.Add(FVector2f(X, AllottedGeometry.GetLocalSize().Y));
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, GridColor, false);
					LinePoints.Empty();
				}
			}
		}
	}

	//Horizontal grid(values)
	// This is only useful if the curves are visible
	if( AreCurvesVisible() )
	{
		double MaxValueStep = ScaleInfo.LocalYToOutput(0) - ScaleInfo.LocalYToOutput(GridPixelSpacing) ;
		float ValueStep = CalcGridLineStepDistancePow2(MaxValueStep);
		float ScreenStepValue = ScaleInfo.OutputToLocalY(0.0f) - ScaleInfo.OutputToLocalY(ValueStep);
		if(ScreenStepValue >= 1.0f)
		{
			float StartValue = ScaleInfo.LocalYToOutput(0.0f);
			TArray<FVector2f> LinePoints;

			float StartOffset = FMath::Fractional(StartValue / ValueStep)*ScreenStepValue;
			for(float Y = StartOffset;Y< AllottedGeometry.GetLocalSize().Y;Y+= ScreenStepValue)
			{
				if(SMALL_NUMBER < FMath::Abs(Y)) //don't show at 0 to avoid overlapping with center axis
				{
					LinePoints.Add(FVector2f(0.0f, Y));
					LinePoints.Add(FVector2f(AllottedGeometry.GetLocalSize().X,Y));
					FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, GridColor, false);
					LinePoints.Empty();
				}
			}
		}
	}
}

void SCurveEditor::PaintAxisLabelsCompact(const FGeometry& AllottedGeometry, const FGeometry& CurveAreaGeometry, const FTrackScaleInfo& InScaleInfo, FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffects) const
{
	FTrackScaleInfo ScaleInfo = InScaleInfo;
	const FVector2f Offset = GetCurveAreaOffset();
	const FVector2f AreaSize = CurveAreaGeometry.GetLocalSize();
	const FVector2f WidgetSize = AllottedGeometry.GetLocalSize();

	const FSlateFontInfo Font = FAppStyle::GetFontStyle("CurveEd.InfoFont");
	const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FLinearColor GridTextColor = FLinearColor(1.0f, 1.0f, 1.0f, 0.6f);
	constexpr int32 MaxLabels = 200;

	auto FormatLabel = [](float InValue)
	{
		// Avoid "-0.00"
		return FString::Printf(TEXT("%.2f"), FMath::IsNearlyZero(InValue, 0.0001f) ? 0.0f : InValue);
	};

	// Input (time) labels, centered under the vertical grid lines
	if (bDrawInputGridNumbers)
	{
		const float TimeStep = GetTimeStep(ScaleInfo);
		if (TimeStep > 0.0f && ScaleInfo.InputToLocalX(TimeStep) - ScaleInfo.InputToLocalX(0.0f) >= 1.0f)
		{
			float Time = FMath::CeilToFloat(ScaleInfo.LocalXToInput(0.0f) / TimeStep) * TimeStep;
			for (int32 Index = 0; Index < MaxLabels; ++Index, Time += TimeStep)
			{
				const float X = ScaleInfo.InputToLocalX(Time);
				if (X > AreaSize.X)
				{
					break;
				}

				const FString TimeStr = FormatLabel(Time);
				const FVector2f TextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(TimeStr, Font));
				const float TextX = FMath::Clamp(Offset.X + X - 0.5f * TextSize.X, 0.0f, FMath::Max(WidgetSize.X - TextSize.X, 0.0f));
				FSlateDrawElement::MakeText(OutDrawElements, LayerId,
					AllottedGeometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(FVector2f(TextX, Offset.Y + AreaSize.Y + 1.0f))),
					TimeStr, Font, DrawEffects, GridTextColor);
			}
		}
	}

	// Output (value) labels, right aligned against the curve area next to the horizontal grid lines
	if (bDrawOutputGridNumbers && AreCurvesVisible())
	{
		const float GridPixelSpacing = FMath::Min(ScaleInfo.WidgetSize.GetMin() / 1.5f, 150.0f);
		const float ValueStep = CalcGridLineStepDistancePow2(ScaleInfo.LocalYToOutput(0) - ScaleInfo.LocalYToOutput(GridPixelSpacing));
		if (ValueStep > 0.0f && ScaleInfo.OutputToLocalY(0.0f) - ScaleInfo.OutputToLocalY(ValueStep) >= 1.0f)
		{
			float Value = FMath::CeilToFloat(ScaleInfo.LocalYToOutput(AreaSize.Y) / ValueStep) * ValueStep;
			for (int32 Index = 0; Index < MaxLabels; ++Index, Value += ValueStep)
			{
				const float Y = ScaleInfo.OutputToLocalY(Value);
				if (Y < 0.0f)
				{
					break;
				}

				const FString ValueStr = FormatLabel(Value);
				const FVector2f TextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(ValueStr, Font));
				const float TextX = FMath::Max(Offset.X - TextSize.X - 4.0f, 0.0f);
				const float TextY = FMath::Clamp(Offset.Y + Y - 0.5f * TextSize.Y, Offset.Y, Offset.Y + AreaSize.Y - TextSize.Y);
				FSlateDrawElement::MakeText(OutDrawElements, LayerId,
					AllottedGeometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(FVector2f(TextX, TextY))),
					ValueStr, Font, DrawEffects, GridTextColor);
			}
		}
	}
}

void SCurveEditor::PaintGridLines(const FGeometry &AllottedGeometry, FTrackScaleInfo &ScaleInfo, FSlateWindowElementList &OutDrawElements,
	int32 LayerId, const FSlateRect& MyCullingRect, ESlateDrawEffect DrawEffects )const
{
	if (!bFullEditorStyle)
	{
		PaintGridLinesCompact(AllottedGeometry, ScaleInfo, OutDrawElements, LayerId, DrawEffects);
		return;
	}

	using namespace UE::CurveEditor::Private;

	// As in the newer curve editor: solid 1px major lines, and minor lines between them at half the opacity
	const FLinearColor MajorColor = FLinearColor(0.1f, 0.1f, 0.1f, 1.0f);
	const FLinearColor MinorColor = MajorColor.CopyWithNewOpacity(0.5f);
	const FVector2f AreaSize = AllottedGeometry.GetLocalSize();
	constexpr int32 MaxLines = 1000;

	auto DrawLines = [&](bool bVertical, double InMajorStep)
	{
		const double MinorStep = InMajorStep / GridMinorDivisions;
		if (MinorStep <= 0.0)
		{
			return;
		}

		const double RangeStart = bVertical ? ScaleInfo.LocalXToInput(0.0f) : ScaleInfo.LocalYToOutput(AreaSize.Y);
		const double RangeEnd = bVertical ? ScaleInfo.LocalXToInput(AreaSize.X) : ScaleInfo.LocalYToOutput(0.0f);
		const int64 FirstLine = FMath::CeilToInt64(RangeStart / MinorStep);

		TArray<FVector2f> LinePoints;
		LinePoints.SetNum(2);
		for (int64 Line = FirstLine, Count = 0; Line * MinorStep <= RangeEnd && Count < MaxLines; ++Line, ++Count)
		{
			const bool bMajor = Line % GridMinorDivisions == 0;
			const double Value = Line * MinorStep;
			float Position = bVertical ? ScaleInfo.InputToLocalX(Value) : ScaleInfo.OutputToLocalY(Value);
			if (bMajor)
			{
				Position = FMath::RoundToFloat(Position);
			}

			LinePoints[0] = bVertical ? FVector2f(Position, 0.0f) : FVector2f(0.0f, Position);
			LinePoints[1] = bVertical ? FVector2f(Position, AreaSize.Y) : FVector2f(AreaSize.X, Position);
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects,
				bMajor ? MajorColor : MinorColor, false);
		}
	};

	// Vertical lines (time)
	DrawLines(true, GetTimeStep(ScaleInfo));

	// Horizontal lines (values), only useful if the curves are visible
	if (AreCurvesVisible())
	{
		DrawLines(false, GetValueGridStep(ScaleInfo));
	}
}

void SCurveEditor::PaintAxisLabels(const FGeometry& AllottedGeometry, const FGeometry& CurveAreaGeometry, const FTrackScaleInfo& InScaleInfo, FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect DrawEffects) const
{
	if (!bFullEditorStyle)
	{
		PaintAxisLabelsCompact(AllottedGeometry, CurveAreaGeometry, InScaleInfo, OutDrawElements, LayerId, DrawEffects);
		return;
	}

	using namespace UE::CurveEditor::Private;

	FTrackScaleInfo ScaleInfo = InScaleInfo;
	const FVector2f Offset = GetCurveAreaOffset();
	const FVector2f AreaSize = CurveAreaGeometry.GetLocalSize();
	const FVector2f WidgetSize = AllottedGeometry.GetLocalSize();

	// The same font, color and number formatting as the newer curve editor's grid labels
	const FSlateFontInfo Font = FCoreStyle::Get().GetFontStyle("ToolTip.LargerFont");
	const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FLinearColor GridTextColor = FLinearColor(1.0f, 1.0f, 1.0f, 0.65f);
	constexpr int32 MaxLabels = 200;

	FNumberFormattingOptions NumberFormat;
	NumberFormat.MaximumFractionalDigits = 6;
	auto FormatLabel = [&NumberFormat](double InValue)
	{
		// Avoid "-0"
		return FText::AsNumber(FMath::IsNearlyZero(InValue, 1.0e-6) ? 0.0 : InValue, &NumberFormat).ToString();
	};

	// Input (time) labels, centered under the major vertical grid lines
	if (bDrawInputGridNumbers)
	{
		const double TimeStep = GetTimeStep(ScaleInfo);
		if (TimeStep > 0.0)
		{
			const int64 FirstLine = FMath::CeilToInt64(ScaleInfo.LocalXToInput(0.0f) / TimeStep);
			for (int64 Line = FirstLine; Line < FirstLine + MaxLabels; ++Line)
			{
				const double Time = Line * TimeStep;
				const float X = ScaleInfo.InputToLocalX(Time);
				if (X > AreaSize.X)
				{
					break;
				}

				const FString TimeStr = FormatLabel(Time);
				const FVector2f TextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(TimeStr, Font));
				const float TextX = FMath::Clamp(Offset.X + X - 0.5f * TextSize.X, 0.0f, FMath::Max(WidgetSize.X - TextSize.X, 0.0f));
				FSlateDrawElement::MakeText(OutDrawElements, LayerId,
					AllottedGeometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(FVector2f(TextX, Offset.Y + AreaSize.Y + 1.0f))),
					TimeStr, Font, DrawEffects, GridTextColor);
			}
		}
	}

	// Output (value) labels, right aligned against the curve area next to the major horizontal grid lines
	if (bDrawOutputGridNumbers && AreCurvesVisible())
	{
		const double ValueStep = GetValueGridStep(ScaleInfo);
		if (ValueStep > 0.0)
		{
			const int64 FirstLine = FMath::CeilToInt64(ScaleInfo.LocalYToOutput(AreaSize.Y) / ValueStep);
			for (int64 Line = FirstLine; Line < FirstLine + MaxLabels; ++Line)
			{
				const double Value = Line * ValueStep;
				const float Y = ScaleInfo.OutputToLocalY(Value);
				if (Y < 0.0f)
				{
					break;
				}

				const FString ValueStr = FormatLabel(Value);
				const FVector2f TextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(ValueStr, Font));
				const float TextX = FMath::Max(Offset.X - TextSize.X - 4.0f, 0.0f);
				const float TextY = FMath::Clamp(Offset.Y + Y - 0.5f * TextSize.Y, Offset.Y, Offset.Y + AreaSize.Y - TextSize.Y);
				FSlateDrawElement::MakeText(OutDrawElements, LayerId,
					AllottedGeometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(FVector2f(TextX, TextY))),
					ValueStr, Font, DrawEffects, GridTextColor);
			}
		}
	}
}

void SCurveEditor::PaintMarquee(const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId) const
{
	FVector2D MarqueTopLeft(
		FMath::Min(MouseDownLocation.X, MouseMoveLocation.X),
		FMath::Min(MouseDownLocation.Y, MouseMoveLocation.Y)
		);

	FVector2D MarqueBottomRight(
		FMath::Max(MouseDownLocation.X, MouseMoveLocation.X),
		FMath::Max(MouseDownLocation.Y, MouseMoveLocation.Y)
		);

	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerId,
		AllottedGeometry.ToPaintGeometry(FVector2f(MarqueBottomRight - MarqueTopLeft), FSlateLayoutTransform(FVector2f(MarqueTopLeft))),
		FAppStyle::GetBrush(TEXT("MarqueeSelection"))
		);
}

float SCurveEditor::GetInputNumericEntryBoxDelta() const
{
	return bInputSnappingEnabled.Get() ? InputSnap.Get() : 0;
}

float SCurveEditor::GetOutputNumericEntryBoxDelta() const
{
	return bOutputSnappingEnabled.Get() ? OutputSnap.Get() : 0;
}

void SCurveEditor::SetCurveOwner(FCurveOwnerInterface* InCurveOwner, bool bCanEdit)
{
	if(InCurveOwner != CurveOwner)
	{
		EmptyAllSelection();
		DetachPopOut();
	}

	GradientViewer->SetCurveOwner(InCurveOwner);

	CurveOwner = InCurveOwner;
	bCanEditTrack = bCanEdit;

	if (bAreCurvesVisible.IsBound() == false || SetAreCurvesVisibleHandler.IsBound() == false)
	{
		bAreCurvesVisible = !IsLinearColorCurve();
	}

	bIsGradientEditorVisible = IsLinearColorCurve();

	CurveViewModels.Empty();
	if(CurveOwner != NULL)
	{
		for (const FRichCurveEditInfo& CurveInfo : CurveOwner->GetCurves())
		{
			CurveViewModels.Add(TSharedPtr<FCurveViewModel>(new FCurveViewModel(CurveInfo, CurveOwner->GetCurveColor(CurveInfo), !bCanEdit)));
		}
		if (bCanEdit)
		{
			CurveOwner->MakeTransactional();
		}
	}

	ValidateSelection();

	if (GetAutoFrame())
	{
		if( bZoomToFitVertical )
		{
			ZoomToFitVertical();
		}

		if ( bZoomToFitHorizontal )
		{
			ZoomToFitHorizontal();
		}
	}

	CurveSelectionWidget.Pin()->SetContent(CreateCurveSelectionWidget());

	AttachToExistingPopOut();

	// Hosts without a PopOutId still get their collapsed state remembered, keyed by the objects and curves being edited
	if (PopOutId.IsEmpty() && CurveOwner && bAllowCollapse)
	{
		FString Key = TEXT("Owner:");
		for (const UObject* Owner : CurveOwner->GetOwners())
		{
			Key += GetPathNameSafe(Owner) + TEXT(";");
		}
		for (const TSharedPtr<FCurveViewModel>& CurveViewModel : CurveViewModels)
		{
			Key += CurveViewModel->CurveInfo.CurveName.ToString() + TEXT(";");
		}

		CollapsedStateKey = Key;
		RestoreCollapsedState();
	}
}

void SCurveEditor::RestoreCollapsedState()
{
	if (const UE::CurveEditor::Private::FCollapsedState* State = CollapsedStateKey.IsEmpty() ? nullptr : UE::CurveEditor::Private::GetCollapsedStates().Find(CollapsedStateKey))
	{
		SetCollapsed(State->bCollapsed);
	}
}

void SCurveEditor::RegisterToPropertyChangedEvent(const TSharedPtr<IPropertyHandle>& InRootPropertyHandle)
{
	RootPropertyHandleWeak = InRootPropertyHandle.ToWeakPtr();
	const auto OnChildPropertyChanged = TDelegate<void(const FPropertyChangedEvent&)>::CreateSP(this, &SCurveEditor::OnRootPropertyChanged);

	if (const TSharedPtr<IPropertyHandle> RootPropertyHandle = RootPropertyHandleWeak.Pin())
	{
		RootPropertyHandle->SetOnChildPropertyValueChangedWithData(OnChildPropertyChanged);
	}
}

void SCurveEditor::SetZoomToFit(bool bNewZoomToFitVertical, bool bNewZoomToFitHorizontal)
{
	bZoomToFitVertical = bNewZoomToFitVertical;
	bZoomToFitHorizontal = bNewZoomToFitHorizontal;
}

void SCurveEditor::SetRequireFocusToZoom(bool bInRequireFocusToZoom)
{
	bRequireFocusToZoom = bInRequireFocusToZoom;
}

TOptional<bool> SCurveEditor::OnQueryShowFocus(const EFocusCause InFocusCause) const
{
	if (bRequireFocusToZoom)
	{
		// Enable showing a focus rectangle when the widget has keyboard focus
		return TOptional<bool>(true);
	}
	return TOptional<bool>();
}

FCurveOwnerInterface* SCurveEditor::GetCurveOwner() const
{
	return CurveOwner;
}

FRealCurve* SCurveEditor::GetCurve(int32 CurveIndex) const
{
	if(CurveIndex < CurveViewModels.Num())
	{
		return CurveViewModels[CurveIndex]->CurveInfo.CurveToEdit;
	}
	return NULL;
}

void SCurveEditor::DeleteSelectedKeys()
{
	if (!CurveOwner)
	{
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("CurveEditor_RemoveKeys", "Delete Key(s)"));
	CurveOwner->ModifyOwner();
	TSet<FRealCurve*> ChangedCurves;

	// While there are still keys
	while(SelectedKeys.Num() > 0)
	{
		// Pull one out of the selected set
		FSelectedCurveKey Key = SelectedKeys.Pop();
		if(IsValidCurve(Key.Curve))
		{
			// Remove from the curve
			Key.Curve->DeleteKey(Key.KeyHandle);
			ChangedCurves.Add(Key.Curve);
		}
	}

	TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
	for (auto CurveViewModel : CurveViewModels)
	{
		if (ChangedCurves.Contains(CurveViewModel->CurveInfo.CurveToEdit))
		{
			ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
		}
	}

	CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
}

FReply SCurveEditor::OnMouseButtonDown( const FGeometry& InWidgetGeometry, const FPointerEvent& InMouseEvent)
{
	// Collapsed, the editor is a read-only preview. A left click expands it (on release, like a button). Other buttons pass
	// through to the host (e.g. a graph node's context menu). Dragging a graph node by its collapsed curve pin isn't possible.
	if (bCollapsed)
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		return FReply::Unhandled();
	}

	// Clicks on empty parts of the header shouldn't affect the curves (e.g. clear the selection)
	if (InWidgetGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()).Y < GetCurveAreaOffset().Y)
	{
		return FReply::Handled();
	}

	const FGeometry InMyGeometry = GetCurveAreaGeometry(InWidgetGeometry);

	// End any transactions that weren't ended cleanly
	EndDragTransaction();

	const bool bLeftMouseButton = InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton;
	const bool bMiddleMouseButton = InMouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton;
	const bool bRightMouseButton = InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton;

	DragState = EDragState::PreDrag;
	MovementAxisLock = EMovementAxisLock::None;

	if (bLeftMouseButton || bMiddleMouseButton || bRightMouseButton)
	{
		MouseDownLocation = FVector2D(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));

		// Set keyboard focus to this so that selected text box doesn't try to apply to newly selected keys
		if(!HasKeyboardFocus())
		{
			FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::SetDirectly);
		}

		// Always capture mouse if we left or right click on the widget
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	return FReply::Unhandled();
}

void SCurveEditor::AddNewKey(FGeometry InMyGeometry, FVector2D ScreenPosition, TSharedPtr<TArray<TSharedPtr<FCurveViewModel>>> CurvesToAddKeysTo, bool bAddKeysInline)
{
	if (!CurveOwner)
	{
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("CurveEditor_AddKey", "Add Key(s)"));
	CurveOwner->ModifyOwner();
	
	TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
	for (TSharedPtr<FCurveViewModel> CurveViewModel : *CurvesToAddKeysTo)
	{
		if (!CurveViewModel->bIsLocked)
		{
			FRealCurve* SelectedCurve = CurveViewModel->CurveInfo.CurveToEdit;
			if (IsValidCurve(SelectedCurve))
			{
				FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());

				FVector2D LocalClickPos = FVector2D(InMyGeometry.AbsoluteToLocal(FVector2f(ScreenPosition)));

				float Input = ScaleInfo.LocalXToInput(LocalClickPos.X);
				float Output;
				if (bAddKeysInline)
			{
					Output = SelectedCurve->Eval(Input);
				}
				else
				{
					Output = ScaleInfo.LocalYToOutput(LocalClickPos.Y);
				}
				FVector2D NewKeyLocation = SnapLocation(FVector2D(Input, Output));

				// The curve's slope where the key goes, so a new user/break tangent key doesn't change the curve's shape
				const float SlopeDelta = 0.001f;
				const float Slope = (SelectedCurve->Eval(NewKeyLocation.X + SlopeDelta) - SelectedCurve->Eval(NewKeyLocation.X - SlopeDelta)) / (2.0f * SlopeDelta);

				FKeyHandle NewKeyHandle = SelectedCurve->AddKey(NewKeyLocation.X, NewKeyLocation.Y);

				// New keys use the interpolation and tangent mode of the key before them (or after, for a new first key)
				if (HasRichCurves())
				{
					FRichCurve* RichCurve = static_cast<FRichCurve*>(SelectedCurve);
					FKeyHandle NeighborKey = RichCurve->GetPreviousKey(NewKeyHandle);
					if (!RichCurve->IsKeyHandleValid(NeighborKey))
					{
						NeighborKey = RichCurve->GetNextKey(NewKeyHandle);
					}

					if (RichCurve->IsKeyHandleValid(NeighborKey))
					{
						const ERichCurveTangentMode TangentMode = RichCurve->GetKeyTangentMode(NeighborKey);
						RichCurve->SetKeyInterpMode(NewKeyHandle, RichCurve->GetKeyInterpMode(NeighborKey), false);
						RichCurve->SetKeyTangentMode(NewKeyHandle, TangentMode, false);
						if (TangentMode == RCTM_User || TangentMode == RCTM_Break)
						{
							FRichCurveKey& NewKey = RichCurve->GetKey(NewKeyHandle);
							NewKey.ArriveTangent = Slope;
							NewKey.LeaveTangent = Slope;
						}
						RichCurve->AutoSetTangents();
					}
				}

				EmptyAllSelection();
				AddToKeySelection(FSelectedCurveKey(SelectedCurve, NewKeyHandle));
				ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
			}
		}
	}

	if (ChangedCurveEditInfos.Num() > 0)
	{
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

void SCurveEditor::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	// if we began a drag transaction we need to finish it to make sure undo doesn't get out of sync
	if (DragState == EDragState::DragKey || DragState == EDragState::FreeDrag || DragState == EDragState::DragTangent)
	{
		EndDragTransaction();
	}
	DragState = EDragState::None;
}

FReply SCurveEditor::OnMouseButtonUp( const FGeometry& InWidgetGeometry, const FPointerEvent& InMouseEvent )
{
	if (bCollapsed)
	{
		if (!HasMouseCapture())
		{
			return FReply::Unhandled();
		}

		// Releasing a left click over the collapsed preview expands the editor, like its arrow (shift: the whole group)
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && InWidgetGeometry.IsUnderLocation(InMouseEvent.GetScreenSpacePosition()))
		{
			if (InMouseEvent.IsShiftDown())
			{
				SetGroupCollapsed(false);
			}
			else
			{
				SetCollapsed(false);
			}
		}
		return FReply::Handled().ReleaseMouseCapture();
	}

	const FGeometry InMyGeometry = GetCurveAreaGeometry(InWidgetGeometry);

	if (this->HasMouseCapture())
	{
		if (DragState == EDragState::PreDrag)
		{
			// If the user didn't start dragging, handle the mouse operation as a click.
			ProcessClick(InMyGeometry, InMouseEvent);
		}
		else
		{
			EndDrag(InMyGeometry, InMouseEvent);
		}
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

void ClampViewRangeToDataIfBound( float& NewViewMin, float& NewViewMax, const TAttribute< TOptional<float> > & DataMin, const TAttribute< TOptional<float> > & DataMax, const float ViewRange)
{
	// if we have data bound
	const TOptional<float> & Min = DataMin.Get();
	const TOptional<float> & Max = DataMax.Get();
	if ( Min.IsSet() && NewViewMin < Min.GetValue())
	{
		// if we have min data set
		NewViewMin = Min.GetValue();
		NewViewMax = ViewRange;
	}
	else if ( Max.IsSet() && NewViewMax > Max.GetValue() )
	{
		// if we have min data set
		NewViewMin = Max.GetValue() - ViewRange;
		NewViewMax = Max.GetValue();
	}
}

FReply SCurveEditor::OnMouseMove( const FGeometry& InWidgetGeometry, const FPointerEvent& InMouseEvent )
{
	if (bCollapsed)
	{
		return FReply::Unhandled();
	}

	const FGeometry InMyGeometry = GetCurveAreaGeometry(InWidgetGeometry);

	// The hovered curve is drawn thicker (not while dragging, which keeps whatever was hovered when the drag started)
	if (!HasMouseCapture())
	{
		HoveredCurveViewModel = HitTestCurves(InMyGeometry, InMouseEvent);
	}

	UpdateCurveToolTip(InMyGeometry, InMouseEvent);

	FRealCurve* Curve = GetCurve(0);
	if( Curve != NULL && this->HasMouseCapture())
	{
		if (DragState == EDragState::PreDrag)
		{
			TryStartDrag(InMyGeometry, InMouseEvent);
		}
		if (DragState != EDragState::None)
		{
			ProcessDrag(InMyGeometry, InMouseEvent);
		}
		MouseMoveLocation = FVector2D(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));

		// Show what the marquee will select while dragging, rather than only on release
		if (DragState == EDragState::MarqueeSelect)
		{
			UpdateMarqueeSelection(InMyGeometry, InMouseEvent.IsControlDown(), InMouseEvent.IsShiftDown());
		}
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FText SCurveEditor::GetInterpolationDisplayName(FRealCurve* InCurve, FKeyHandle InKeyHandle) const
{
	// Use the same names as the interpolation commands in the key context menu
	const FCurveEditorCommands& CurveCommands = FCurveEditorCommands::Get();
	switch (InCurve->GetKeyInterpMode(InKeyHandle))
	{
	case RCIM_Constant:
		return CurveCommands.InterpolationConstant->GetLabel();
	case RCIM_Linear:
		return CurveCommands.InterpolationLinear->GetLabel();
	case RCIM_Cubic:
		if (HasRichCurves())
		{
			switch (static_cast<FRichCurve*>(InCurve)->GetKeyTangentMode(InKeyHandle))
			{
			case RCTM_Auto:
				return CurveCommands.InterpolationCubicAuto->GetLabel();
			case RCTM_SmartAuto:
				return CurveCommands.InterpolationCubicSmartAuto->GetLabel();
			case RCTM_User:
				return CurveCommands.InterpolationCubicUser->GetLabel();
			case RCTM_Break:
				return CurveCommands.InterpolationCubicBreak->GetLabel();
			default:
				break;
			}
		}
		return LOCTEXT("InterpolationCubic", "Cubic");
	default:
		return FText::GetEmpty();
	}
}

void SCurveEditor::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseLeave(MouseEvent);
	HoveredCurveViewModel.Reset();
}

void SCurveEditor::UpdateCurveToolTip(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (Settings->GetShowCurveEditorCurveToolTips())
	{
		TSharedPtr<FCurveViewModel> HoveredCurve = HitTestCurves(InMyGeometry, InMouseEvent);
		//Display the tooltip only when the curve is visible
		if (HoveredCurve.IsValid() && HoveredCurve->bIsVisible)
		{
			FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());
			const FVector2D HitPosition = FVector2D(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
			float Time = ScaleInfo.LocalXToInput(HitPosition.X);
			float Value = HoveredCurve->CurveInfo.CurveToEdit->Eval(Time);

			// Full editor style: default number formatting and a "Name:" line (none for unnamed curves), as in the newer curve
			// editor's tooltip. Compact editors: two decimal places and the curve's name.
			FNumberFormattingOptions FormattingOptions;
			if (bFullEditorStyle)
			{
				CurveToolTipNameText = HoveredCurve->CurveInfo.CurveName.IsNone()
					? FText::GetEmpty()
					: FText::Format(LOCTEXT("CurveToolTipNameFormat", "Name: {0}"), FText::FromName(HoveredCurve->CurveInfo.CurveName));
			}
			else
			{
				FormattingOptions.MaximumFractionalDigits = 2;
				CurveToolTipNameText = FText::FromName(HoveredCurve->CurveInfo.CurveName);
			}
			CurveToolTipOutputText = FText::Format(LOCTEXT("CurveToolTipValueFormat", "{0}: {1}"), OutputAxisName, FText::AsNumber(Value, &FormattingOptions));

			// The interpolation of the key under the mouse, or of the segment the mouse is over (set by the key it starts from)
			{
				FRealCurve* Curve = HoveredCurve->CurveInfo.CurveToEdit;
				FKeyHandle InterpKey = HitTestKeys(InMyGeometry, FVector2D(InMouseEvent.GetScreenSpacePosition())).KeyHandle;
				if (!Curve->IsKeyHandleValid(InterpKey))
				{
					InterpKey = FKeyHandle::Invalid();
					for (auto It = Curve->GetKeyHandleIterator(); It; ++It)
					{
						if (Curve->GetKeyTime(*It) > Time)
						{
							break;
						}
						InterpKey = *It;
					}
				}
				CurveToolTipTangentText = Curve->IsKeyHandleValid(InterpKey)
					? FText::Format(LOCTEXT("CurveToolTipTangentFormat", "Tangent: {0}"), GetInterpolationDisplayName(Curve, InterpKey))
					: FText::GetEmpty();
			}

			if (ShowTimeInFrames())
			{
				CurveToolTipInputText = FText::Format(LOCTEXT("CurveToolTipFrameFormat", "{0}: {1}"), GetInputAxisName(), FText::AsNumber(TimeToFrame(Time)));
			}
			else
			{
				CurveToolTipInputText = FText::Format(LOCTEXT("CurveToolTipTimeFormat", "{0}: {1}"), GetInputAxisName(), FText::AsNumber(Time, &FormattingOptions));
			}

			if (CurveToolTip.IsValid() == false)
			{
				SetToolTip(
					SAssignNew(CurveToolTip, SToolTip)
					.BorderImage( FCoreStyle::Get().GetBrush( "ToolTip.BrightBackground" ) )
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						[
							SNew(STextBlock)
							.Text(this, &SCurveEditor::GetCurveToolTipNameText)
							.Visibility_Lambda([this]() { return CurveToolTipNameText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
							.Font(FCoreStyle::Get().GetFontStyle("ToolTip.LargerFont"))
							.ColorAndOpacity( FLinearColor::Black)
						]
						+ SVerticalBox::Slot()
						[
							SNew(STextBlock)
							.Text(this, &SCurveEditor::GetCurveToolTipInputText)
							.Font(FCoreStyle::Get().GetFontStyle("ToolTip.LargerFont"))
							.ColorAndOpacity(FLinearColor::Black)
						]
						+ SVerticalBox::Slot()
						[
							SNew(STextBlock)
							.Text(this, &SCurveEditor::GetCurveToolTipOutputText)
							.Font(FCoreStyle::Get().GetFontStyle("ToolTip.LargerFont"))
							.ColorAndOpacity(FLinearColor::Black)
						]
						+ SVerticalBox::Slot()
						[
							SNew(STextBlock)
							.Text_Lambda([this]() { return CurveToolTipTangentText; })
							.Visibility_Lambda([this]() { return CurveToolTipTangentText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
							.Font(FCoreStyle::Get().GetFontStyle("ToolTip.LargerFont"))
							.ColorAndOpacity(FLinearColor::Black)
						]
					]);
			}
		}
		else
		{
			CurveToolTip.Reset();
			SetToolTip(CurveToolTip);
		}
	}
}

FReply SCurveEditor::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bCollapsed)
	{
		return FReply::Unhandled();
	}

	// Let a scroll that started outside us (e.g. scrolling the details panel) continue, rather than zooming
	UE::CurveEditor::Private::FWheelScrollLatch& WheelLatch = UE::CurveEditor::Private::FWheelScrollLatch::Get();
	if ((!bRequireFocusToZoom || HasKeyboardFocus()) && WheelLatch.ShouldZoom(this))
	{
		WheelLatch.Claim(this);
		ZoomView(FVector2D(MouseEvent.GetWheelDelta(), MouseEvent.GetWheelDelta()));
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SCurveEditor::ZoomView(FVector2D Delta)
{
	const FVector2D ZoomDelta = -0.1f * Delta;

	if (bAllowZoomOutput)
	{
		const float OutputViewSize = ViewMaxOutput.Get() - ViewMinOutput.Get();
		const float OutputChange = OutputViewSize * ZoomDelta.Y;

		const float NewMinOutput = (ViewMinOutput.Get() - (OutputChange * 0.5f));
		const float NewMaxOutput = (ViewMaxOutput.Get() + (OutputChange * 0.5f));

		SetOutputMinMax(NewMinOutput, NewMaxOutput);
	}

	{
		const float InputViewSize = ViewMaxInput.Get() - ViewMinInput.Get();
		const float InputChange = InputViewSize * ZoomDelta.X;

		const float NewMinInput = ViewMinInput.Get() - (InputChange * 0.5f);
		const float NewMaxInput = ViewMaxInput.Get() + (InputChange * 0.5f);

		SetInputMinMax(NewMinInput, NewMaxInput);
	}
}

FReply SCurveEditor::OnKeyDown( const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent )
{
	if (bCollapsed)
	{
		return FReply::Unhandled();
	}

	if (InKeyEvent.GetKey() == EKeys::Platform_Delete && SelectedKeys.Num() != 0)
	{
		DeleteSelectedKeys();
		return FReply::Handled();
	}
	else
	{
		if( Commands->ProcessCommandBindings( InKeyEvent ) )
		{
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}
}

void SCurveEditor::TryStartDrag(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	const bool bLeftMouseButton = InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton);
	const bool bMiddleMouseButton = InMouseEvent.IsMouseButtonDown(EKeys::MiddleMouseButton);
	const bool bRightMouseButton = InMouseEvent.IsMouseButtonDown(EKeys::RightMouseButton);
	const bool bControlDown = InMouseEvent.IsControlDown();
	const bool bShiftDown = InMouseEvent.IsShiftDown();
	const bool bAltDown = InMouseEvent.IsAltDown();

	FVector2D MousePosition = FVector2D(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
	FVector2D DragVector = MousePosition - MouseDownLocation;
	if (DragVector.SizeSquared() >= FMath::Square(DragThreshold))
	{
		if (bShiftDown)
		{
			if(FMath::Abs(MousePosition.X - MouseDownLocation.X) > FMath::Abs(MousePosition.Y - MouseDownLocation.Y))
			{
				MovementAxisLock = EMovementAxisLock::AxisLock_Horizontal;
			}
			else
			{
				MovementAxisLock = EMovementAxisLock::AxisLock_Vertical;
			}
		}

		if (bLeftMouseButton)
		{
			// Check if we should start dragging keys.
			FSelectedCurveKey HitKey = HitTestKeys(InMyGeometry, FVector2D(InMyGeometry.LocalToAbsolute(FVector2f(MouseDownLocation))));
			if (HitKey.IsValid())
			{
				EmptyTangentSelection();

				if (!IsKeySelected(HitKey))
				{
					if (!bControlDown)
					{
						EmptyKeySelection();
					}
					AddToKeySelection(HitKey);
				}

				BeginDragTransaction();
				DragState = EDragState::DragKey;
				DraggedKeyHandle = HitKey.KeyHandle;
				PreDragKeyLocations.Empty();
				for (auto SelectedKey : SelectedKeys)
				{
					PreDragKeyLocations.Add(SelectedKey.KeyHandle, FVector2D
					(
						SelectedKey.Curve->GetKeyTime(SelectedKey.KeyHandle),
						SelectedKey.Curve->GetKeyValue(SelectedKey.KeyHandle)
					));
				}
			}
			else
			{
				// Check if we should start dragging a tangent.
				FSelectedTangent Tangent = HitTestCubicTangents(InMyGeometry, FVector2D(InMyGeometry.LocalToAbsolute(FVector2f(MouseDownLocation))));
				if (Tangent.IsValid())
				{
					EmptyKeySelection();

					if (!IsTangentSelected(Tangent))
					{
						if (!bControlDown)
						{
							EmptyTangentSelection();
						}
						AddToTangentSelection(Tangent);
					}

					BeginDragTransaction();
					DragState = EDragState::DragTangent;
					PreDragTangents.Empty();
					for (auto SelectedTangent : SelectedTangents)
					{
						FRichCurve* Curve = (FRichCurve*)SelectedTangent.Key.Curve;
						FKeyHandle KeyHandle = SelectedTangent.Key.KeyHandle;

						float ArriveTangent = Curve->GetKey(KeyHandle).ArriveTangent;
						float LeaveTangent = Curve->GetKey(KeyHandle).LeaveTangent;

						PreDragTangents.Add(KeyHandle, FVector2D(ArriveTangent, LeaveTangent));
					}
				}
				else
				{
					// Otherwise if the user left clicked on nothing and start a marquee select.
					DragState = EDragState::MarqueeSelect;
					PreMarqueeSelectedKeys = SelectedKeys;
					PreMarqueeSelectedTangents = SelectedTangents;
				}
			}
		}
		else if (bMiddleMouseButton)
		{
			// Middle mouse either pans the view or does nothing (Editor Preferences > Curve Editor > Inline Curve Editors)
			DragState = Settings->InlineMiddleMouseAction == EInlineCurveEditorMiddleMouseAction::Pan ? EDragState::Pan : EDragState::None;
		}
		else if (bRightMouseButton)
		{
			if (bAltDown)
			{
				DragState = EDragState::Zoom;
			}
			else
			{
				DragState = EDragState::Pan;
			}
		}
		else
		{
			DragState = EDragState::None;
		}
	}
}

/* Given a tangent value for a key, calculates the 2D delta vector from that key in curve space */
static inline FVector2D CalcTangentDir(float Tangent)
{
	const float Angle = FMath::Atan(Tangent);
	return FVector2D( FMath::Cos(Angle), -FMath::Sin(Angle) );
}

/*Given a 2d delta vector in curve space, calculates a tangent value */
static inline float CalcTangent(const FVector2D& HandleDelta)
{
	// Ensure X is positive and non-zero.
	// Tangent is gradient of handle.
	return HandleDelta.Y / FMath::Max<double>(HandleDelta.X, KINDA_SMALL_NUMBER);
}

void SCurveEditor::ProcessDrag(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());
	FVector2D ScreenDelta = FVector2D(InMouseEvent.GetCursorDelta());

	FVector2D InputDelta;
	InputDelta.X = ScreenDelta.X / ScaleInfo.PixelsPerInput;
	InputDelta.Y = -ScreenDelta.Y / ScaleInfo.PixelsPerOutput;

	if (DragState == EDragState::DragKey)
	{
		FVector2D MousePosition = FVector2D(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
		FVector2D NewLocation = FVector2D(ScaleInfo.LocalXToInput(MousePosition.X), ScaleInfo.LocalYToOutput(MousePosition.Y));
		FVector2D SnappedNewLocation = SnapLocation(NewLocation);
		FVector2D Delta = SnappedNewLocation - PreDragKeyLocations[DraggedKeyHandle];

		MoveSelectedKeys(Delta);
	}
	else if (DragState == EDragState::FreeDrag)
	{
		FVector2D MousePosition = FVector2D(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
		FVector2D NewLocation = FVector2D(ScaleInfo.LocalXToInput(MousePosition.X), ScaleInfo.LocalYToOutput(MousePosition.Y));
		FVector2D Delta = NewLocation - FVector2D(ScaleInfo.LocalXToInput(MouseDownLocation.X), ScaleInfo.LocalYToOutput(MouseDownLocation.Y));

		MoveSelectedKeys(Delta);
	}
	else if (DragState == EDragState::DragTangent)
	{
		FVector2D MousePositionScreen = FVector2D(InMyGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
		FVector2D MouseDownPositionScreen = MouseDownLocation;
		MoveTangents(ScaleInfo, MousePositionScreen - MouseDownPositionScreen);
	}
	else if (DragState == EDragState::Pan)
	{
		if (MovementAxisLock == EMovementAxisLock::AxisLock_Horizontal)
		{
			InputDelta.Y = 0;
		}
		else if (MovementAxisLock == EMovementAxisLock::AxisLock_Vertical)
		{
			InputDelta.X = 0;
		}

		// Output is not clamped.
		const float NewMinOutput = (ViewMinOutput.Get() - InputDelta.Y);
		const float NewMaxOutput = (ViewMaxOutput.Get() - InputDelta.Y);

		SetOutputMinMax(NewMinOutput, NewMaxOutput);

		// Input maybe clamped if DataMinInput or DataMaxOutput was set. Clamp to the view range itself, not the scale info's
		// range (which includes the framing padding), so hitting a bound doesn't change the zoom.
		float NewMinInput = ViewMinInput.Get() - InputDelta.X;
		float NewMaxInput = ViewMaxInput.Get() - InputDelta.X;
		ClampViewRangeToDataIfBound(NewMinInput, NewMaxInput, DataMinInput, DataMaxInput, ViewMaxInput.Get() - ViewMinInput.Get());

		SetInputMinMax(NewMinInput, NewMaxInput);
	}
	else if (DragState == EDragState::Zoom)
	{
		FVector2D Delta = FVector2D(ScreenDelta.X * 0.05f, ScreenDelta.X * 0.05f);

		if (MovementAxisLock == EMovementAxisLock::AxisLock_Horizontal)
		{
			Delta.Y = 0;
		}
		else if (MovementAxisLock == EMovementAxisLock::AxisLock_Vertical)
		{
			Delta.X = 0;
			Delta.Y = -ScreenDelta.Y * 0.1f;
		}

		ZoomView(Delta);
	}
}

void SCurveEditor::UpdateMarqueeSelection(const FGeometry& InMyGeometry, bool bControlDown, bool bShiftDown)
{
	FVector2D MarqueTopLeft
	(
		FMath::Min(MouseDownLocation.X, MouseMoveLocation.X),
		FMath::Min(MouseDownLocation.Y, MouseMoveLocation.Y)
	);

	FVector2D MarqueBottomRight
	(
		FMath::Max(MouseDownLocation.X, MouseMoveLocation.X),
		FMath::Max(MouseDownLocation.Y, MouseMoveLocation.Y)
	);

	TArray<FSelectedTangent> SelectedCurveTangents = GetEditableTangentsWithinMarquee(InMyGeometry, MarqueTopLeft, MarqueBottomRight);

	TArray<FSelectedCurveKey> SelectedCurveKeys = GetEditableKeysWithinMarquee(InMyGeometry, MarqueTopLeft, MarqueBottomRight);

	// Start from the selection the drag started with, so keys leaving the marquee return to their original state
	if (bControlDown || bShiftDown)
	{
		SelectedKeys = PreMarqueeSelectedKeys;
		SelectedTangents = PreMarqueeSelectedTangents;
		ValidateSelection();
	}
	else
	{
		EmptyAllSelection();
	}

	if (SelectedCurveKeys.Num())
	{
		EmptyTangentSelection();

		for (auto SelectedCurveKey : SelectedCurveKeys)
		{
			if (IsKeySelected(SelectedCurveKey))
			{
				RemoveFromKeySelection(SelectedCurveKey);
			}
			else
			{
				AddToKeySelection(SelectedCurveKey);
			}
		}
	}

	// Keys take priority over tangents; only switch to selecting tangents if the marquee contains some
	if (!SelectedCurveKeys.Num() && SelectedCurveTangents.Num())
	{
		EmptyKeySelection();

		for (auto SelectedCurveTangent : SelectedCurveTangents)
		{
			if (IsTangentSelected(SelectedCurveTangent))
			{
				RemoveFromTangentSelection(SelectedCurveTangent);
			}
			else
			{
				AddToTangentSelection(SelectedCurveTangent);
			}
		}
	}
}

void SCurveEditor::EndDrag(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	const bool bControlDown = InMouseEvent.IsControlDown();
	const bool bShiftDown = InMouseEvent.IsShiftDown();

	if (DragState == EDragState::DragKey || DragState == EDragState::FreeDrag || DragState == EDragState::DragTangent)
	{
		EndDragTransaction();
	}
	else if (DragState == EDragState::MarqueeSelect)
	{
		// The selection is updated live while dragging; apply the final marquee in case the mouse moved since
		UpdateMarqueeSelection(InMyGeometry, bControlDown, bShiftDown);
	}
	DragState = EDragState::None;
	MovementAxisLock = EMovementAxisLock::None;
}

void SCurveEditor::AddKeyAtMouse(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	const bool bControlDown = InMouseEvent.IsControlDown();

	TSharedPtr<TArray<TSharedPtr<FCurveViewModel>>> CurvesToAddKeysTo = MakeShareable(new TArray<TSharedPtr<FCurveViewModel>>());
	TSharedPtr<FCurveViewModel> HoveredCurve = HitTestCurves(InMyGeometry, InMouseEvent);
	bool bAddKeysInline;
	//To snap a point on the hovered curve the curve must be visible and unlock
	if (HoveredCurve.IsValid() && !HoveredCurve->bIsLocked && HoveredCurve->bIsVisible)
	{
		CurvesToAddKeysTo->Add(HoveredCurve);
		bAddKeysInline = true;
	}
	else
	{
		//Add all unlock curves in the editable array
		for (auto CurveViewModel : CurveViewModels)
		{
			if (!CurveViewModel->bIsLocked)
			{
				CurvesToAddKeysTo->Add(CurveViewModel);
			}
		}

		//If linear color curve and no show curve, always insert inline
		//If the user is holding ctrl we snap all curve to the mouse position. (false value)
		//Otherwise we snap to mouse only if there is only one editable curve. (false value)
		//In all other case we add key directly on the curve. (true value)
		bAddKeysInline = (IsLinearColorCurve() && !bAreCurvesVisible.Get()) || ((!bControlDown) && (CurvesToAddKeysTo->Num() != 1));
	}
	AddNewKey(InMyGeometry, FVector2D(InMouseEvent.GetScreenSpacePosition()), CurvesToAddKeysTo, bAddKeysInline);
}

FReply SCurveEditor::OnMouseButtonDoubleClick(const FGeometry& InWidgetGeometry, const FPointerEvent& InMouseEvent)
{
	// Still collapsed (e.g. the first click's release missed the preview): treat the press like a single click
	if (bCollapsed)
	{
		return OnMouseButtonDown(InWidgetGeometry, InMouseEvent);
	}

	const FGeometry InMyGeometry = GetCurveAreaGeometry(InWidgetGeometry);

	// Always handled, so hosts (graph nodes, details rows) don't also react to double clicks on the curve editor. Only double
	// clicks inside the curve area (not the header or the axis label gutters) add keys, so new keys land inside the view.
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !InMyGeometry.IsUnderLocation(InMouseEvent.GetScreenSpacePosition()))
	{
		return FReply::Handled();
	}

	// Double clicking empty space (or a curve) adds a key; double clicking an existing key or tangent does nothing extra
	if (IsEditingEnabled()
		&& !HitTestKeys(InMyGeometry, FVector2D(InMouseEvent.GetScreenSpacePosition())).IsValid()
		&& !HitTestCubicTangents(InMyGeometry, FVector2D(InMouseEvent.GetScreenSpacePosition())).IsValid())
	{
		AddKeyAtMouse(InMyGeometry, InMouseEvent);
	}

	return FReply::Handled();
}

void SCurveEditor::ProcessClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	const bool bLeftMouseButton = InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton;
	const bool bRightMouseButton = InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton;
	const bool bControlDown = InMouseEvent.IsControlDown();
	const bool bShiftDown = InMouseEvent.IsShiftDown();

	FSelectedCurveKey HitKey = HitTestKeys(InMyGeometry, FVector2D(InMouseEvent.GetScreenSpacePosition()));
	FSelectedTangent HitTangent = HitTestCubicTangents(InMyGeometry, FVector2D(InMouseEvent.GetScreenSpacePosition()));

	if (bLeftMouseButton)
	{
		// If the user left clicked a key, update selection based on modifier key state.
		if (HitKey.IsValid())
		{
			EmptyTangentSelection();

			if (!IsKeySelected(HitKey))
			{
				if (!bControlDown && !bShiftDown)
				{
					EmptyAllSelection();
				}
				AddToKeySelection(HitKey);
			}
			else if (bControlDown)
			{
				RemoveFromKeySelection(HitKey);
			}
		}
		else if (HitTangent.IsValid())
		{
			EmptyKeySelection();

			if (!IsTangentSelected(HitTangent))
			{
				if (!bControlDown && !bShiftDown)
				{
					EmptyAllSelection();
				}
				AddToTangentSelection(HitTangent);
			}
			else if (bControlDown)
			{
				RemoveFromTangentSelection(HitTangent);
			}
		}
		else
		{
			// If the user didn't click a key, add a new one if shift is held down (inside the curve area, so it lands in the view),
			// or try to select a curve.
			if (bShiftDown && IsEditingEnabled() && InMyGeometry.IsUnderLocation(InMouseEvent.GetScreenSpacePosition()))
			{
				AddKeyAtMouse(InMyGeometry, InMouseEvent);
			}
			else
			{
				// clicking on background clears all selection
				EmptyAllSelection();
			}
		}
	}
	else if (bRightMouseButton)
	{
		// If the user right clicked, handle opening context menus.
		if (HitKey.IsValid())
		{
			// Make sure key is selected in readiness for context menu
			EmptyTangentSelection();

			if (!IsKeySelected(HitKey))
			{
				EmptyAllSelection();
				AddToKeySelection(HitKey);
			}
			PushKeyMenu(InMyGeometry, InMouseEvent);
		}
		else if (HitTangent.IsValid())
		{
			// Make sure key is selected in readiness for context menu
			EmptyKeySelection();

			if (!IsTangentSelected(HitTangent))
			{
				EmptyAllSelection();
				AddToTangentSelection(HitTangent);
			}
			PushKeyMenu(InMyGeometry, InMouseEvent);
		}
		else
		{
			CreateContextMenu(InMyGeometry, InMouseEvent);
		}
	}
}

TOptional<float> SCurveEditor::OnGetTime() const
{
	TOptional<float> Time;

	// Return the time if all selected keys have the same time, otherwise return an unset value
	if (SelectedKeys.Num() > 0)
	{
		Time = GetKeyTime(SelectedKeys[0]);
		for (int32 i = 1; i < SelectedKeys.Num(); i++)
		{
			TOptional<float> NewTime = GetKeyTime(SelectedKeys[i]);
			bool bAreEqual = ((!Time.IsSet() && !NewTime.IsSet()) || (Time.IsSet() && NewTime.IsSet() && Time.GetValue() == NewTime.GetValue()));
			if (!bAreEqual)
			{
				return TOptional<float>();
			}
		}
	}

	return Time;
}

void SCurveEditor::OnTimeComitted(float NewTime, ETextCommit::Type CommitType)
{
	// Don't digest the number if we just clicked away from the pop-up
	if ( !bIsUsingSlider && ((CommitType == ETextCommit::OnEnter) || ( CommitType == ETextCommit::OnUserMovedFocus )) )
	{
		for(FSelectedCurveKey Key : SelectedKeys)
		{
			UpdateCurveTimeSingleKey(Key, NewTime);
		}

		FSlateApplication::Get().DismissAllMenus();
	}
}

void SCurveEditor::OnTimeChanged(float NewTime)
{
	if ( bIsUsingSlider )
	{
		for (FSelectedCurveKey Key : SelectedKeys)
		{
			UpdateCurveTimeSingleKey(Key, NewTime);
		}
	}
}

TOptional<int32> SCurveEditor::OnGetTimeInFrames() const
{
	TOptional<float> Time;

	// Return the time in frames if all selected keys have the same time, otherwise return an unset value
	if (SelectedKeys.Num() > 0)
	{
		Time = GetKeyTime(SelectedKeys[0]);
		for (int32 i = 1; i < SelectedKeys.Num(); i++)
		{
			TOptional<float> NewTime = GetKeyTime(SelectedKeys[i]);
			bool bAreEqual = ((!Time.IsSet() && !NewTime.IsSet()) || (Time.IsSet() && NewTime.IsSet() && Time.GetValue() == NewTime.GetValue()));
			if (!bAreEqual)
			{
				return TOptional<int32>();
			}
		}
	}

	if (Time.IsSet())
	{
		return TOptional<int32>(TimeToFrame(Time.GetValue()));
	}

	return TOptional<int32>();
}

void SCurveEditor::OnTimeInFramesComitted(int32 NewFrame, ETextCommit::Type CommitType)
{
	// Don't digest the number if we just clicked away from the pop-up
	if ( !bIsUsingSlider && ((CommitType == ETextCommit::OnEnter) || ( CommitType == ETextCommit::OnUserMovedFocus )) )
	{
		for (FSelectedCurveKey Key : SelectedKeys)
		{
			UpdateCurveTimeSingleKey(Key, NewFrame);
		}

		FSlateApplication::Get().DismissAllMenus();
	}
}

void SCurveEditor::OnTimeInFramesChanged(int32 NewFrame)
{
	if ( bIsUsingSlider )
	{
		for (FSelectedCurveKey Key : SelectedKeys)
		{
			UpdateCurveTimeSingleKey(Key, NewFrame);
		}
	}
}

void SCurveEditor::UpdateCurveTimeSingleKey(FSelectedCurveKey Key, float NewTime, bool bSetFromFrame)
{
	if (!CurveOwner)
	{
		return;
	}
	
	// If the curve is valid and doesn't already have a key at that time
	if (IsValidCurve(Key.Curve))
	{
		if (!Key.Curve->KeyExistsAtTime(NewTime))
		{
			FText TransactionText = bSetFromFrame ? LOCTEXT("CurveEditor_NewFrame", "New Frame Entered") : LOCTEXT("CurveEditor_NewTime", "New Time Entered");
			const FScopedTransaction Transaction(TransactionText);
			CurveOwner->ModifyOwner();
			Key.Curve->SetKeyTime(Key.KeyHandle, NewTime);
			TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
			ChangedCurveEditInfos.Add(GetViewModelForCurve(Key.Curve)->CurveInfo);
			CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
		}
		// if the existing key is not this key
		else if (Key.Curve->FindKey(NewTime) != Key.KeyHandle)
		{
			LogAndToastCurveTimeWarning(Key.Curve);
		}
	}
}

void SCurveEditor::UpdateCurveTimeSingleKey(FSelectedCurveKey Key, int32 NewFrame)
{
	UpdateCurveTimeSingleKey(Key, FrameToTime(NewFrame), true);
}

void SCurveEditor::LogAndToastCurveTimeWarning(FRealCurve* Curve)
{
	FText Error = FText::Format(LOCTEXT("KeyTimeCollision","A key on {0} could not be moved because there was already a key at that time."), FText::FromName(GetViewModelForCurve(Curve)->CurveInfo.CurveName));
	FNotificationInfo Info(Error);
	Info.ExpireDuration = 5.0f;
	FSlateNotificationManager::Get().AddNotification(Info);

	UE_LOGF(LogSCurveEditor, Warning, "%ls", *Error.ToString());
}

TOptional<float> SCurveEditor::OnGetValue() const
{
	TOptional<float> Value;

	// Return the value string if all selected keys have the same output string, otherwise empty
	if ( SelectedKeys.Num() > 0 )
	{
		Value = GetKeyValue(SelectedKeys[0]);
		for ( int32 i=1; i < SelectedKeys.Num(); i++ )
		{
			TOptional<float> NewValue = GetKeyValue(SelectedKeys[i]);
			bool bAreEqual = ( ( !Value.IsSet() && !NewValue.IsSet() ) || ( Value.IsSet() && NewValue.IsSet() && Value.GetValue() == NewValue.GetValue() ) );
			if ( !bAreEqual )
			{
				return TOptional<float>();
			}
		}
	}

	return Value;
}

void SCurveEditor::OnValueComitted(float NewValue, ETextCommit::Type CommitType)
{
	if (!CurveOwner)
	{
		return;
	}
	
	// Don't digest the number if we just clicked away from the popup
	if ( !bIsUsingSlider && ((CommitType == ETextCommit::OnEnter) || ( CommitType == ETextCommit::OnUserMovedFocus )) )
	{
		const FScopedTransaction Transaction( LOCTEXT( "CurveEditor_NewValue", "New Value Entered" ) );
		CurveOwner->ModifyOwner();
		TSet<FRealCurve*> ChangedCurves;

		// Iterate over selected set
		for ( int32 i=0; i < SelectedKeys.Num(); i++ )
		{
			auto Key = SelectedKeys[i];
			if ( IsValidCurve(Key.Curve) )
			{
				// Fill in each element of this key
				Key.Curve->SetKeyValue(Key.KeyHandle, NewValue);
				ChangedCurves.Add(Key.Curve);
			}
		}

		TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
		for (auto CurveViewModel : CurveViewModels)
		{
			if (ChangedCurves.Contains(CurveViewModel->CurveInfo.CurveToEdit))
			{
				ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
			}
		}
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);

		FSlateApplication::Get().DismissAllMenus();
	}
}

void SCurveEditor::OnValueChanged(float NewValue)
{
	if (!CurveOwner)
	{
		return;
	}
	
	if ( bIsUsingSlider )
	{
		const FScopedTransaction Transaction(LOCTEXT("CurveEditor_NewValue", "New Value Entered"));
		TSet<FRealCurve*> ChangedCurves;

		// Iterate over selected set
		for ( int32 i=0; i < SelectedKeys.Num(); i++ )
		{
			auto Key = SelectedKeys[i];
			if ( IsValidCurve(Key.Curve) )
			{
				CurveOwner->ModifyOwner();

				// Fill in each element of this key
				Key.Curve->SetKeyValue(Key.KeyHandle, NewValue);
				ChangedCurves.Add(Key.Curve);
			}
		}

		TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
		for (auto CurveViewModel : CurveViewModels)
		{
			if (ChangedCurves.Contains(CurveViewModel->CurveInfo.CurveToEdit))
			{
				ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
			}
		}
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

void SCurveEditor::OnBeginSliderMovement(FText TransactionName)
{
	bIsUsingSlider = true;

	if (CurveOwner)
	{
		CurveOwner->SetOnCurveChangedIsInteractive(true);
	}

	GEditor->BeginTransaction(TransactionName);
}

void SCurveEditor::OnEndSliderMovement(float NewValue)
{
	EndSliderMovement();
}

void SCurveEditor::OnEndSliderMovement(int32 NewValue)
{
	EndSliderMovement();
}

void SCurveEditor::EndSliderMovement()
{
	bIsUsingSlider = false;

	if (CurveOwner)
	{
		CurveOwner->SetOnCurveChangedIsInteractive(false);
	}

	GEditor->EndTransaction();
}


SCurveEditor::FSelectedCurveKey SCurveEditor::HitTestKeys(const FGeometry& InMyGeometry, const FVector2D& HitScreenPosition)
{	
	FSelectedCurveKey SelectedKey(NULL,FKeyHandle::Invalid());

	if( AreCurvesVisible() )
	{
		bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

		FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());

		const FVector2D HitPosition = FVector2D(InMyGeometry.AbsoluteToLocal( FVector2f(HitScreenPosition) ));

		for(auto CurveViewModel : CurveViewModels)
		{
			if (IsCurveSelectable(CurveViewModel))
			{
				FRealCurve* Curve = CurveViewModel->CurveInfo.CurveToEdit;
				if(Curve != NULL)
				{
					for (auto It(Curve->GetKeyHandleIterator()); It; ++It)
					{
						float KeyScreenX = ScaleInfo.InputToLocalX(Curve->GetKeyTime(*It));
						float KeyScreenY = ScaleInfo.OutputToLocalY(Curve->GetKeyValue(*It));

						if(	HitPosition.X > (KeyScreenX - (0.5f * CONST_KeySize.X)) && 
							HitPosition.X < (KeyScreenX + (0.5f * CONST_KeySize.X)) &&
							HitPosition.Y > (KeyScreenY - (0.5f * CONST_KeySize.Y)) &&
							HitPosition.Y < (KeyScreenY + (0.5f * CONST_KeySize.Y)) )
						{
							return FSelectedCurveKey(Curve, *It);
						}
					}
				}
			}
		}
	}

	return SelectedKey;
}

void SCurveEditor::MoveSelectedKeys(FVector2D Delta)
{
	if (!CurveOwner)
	{
		return;
	}
	
	TArray<FRichCurveEditInfo> ChangedCurveEditInfos;

	const FScopedTransaction Transaction( LOCTEXT("CurveEditor_MoveKeys", "Move Keys") );
	CurveOwner->ModifyOwnerChange();

	// track all unique curves encountered so their tangents can be updated later
	TSet<FRealCurve*> UniqueCurves;

	// The total move distance for all keys is the difference between the current snapped location
	// and the start location of the key which was actually dragged.

	FVector2D TotalMoveDistance = Delta;

	for (int32 i = 0; i < SelectedKeys.Num(); i++)
	{
		FSelectedCurveKey OldKey = SelectedKeys[i];

		if (!IsValidCurve(OldKey.Curve))
		{
			continue;
		}

		FKeyHandle OldKeyHandle = OldKey.KeyHandle;
		FRealCurve* Curve = OldKey.Curve;

		FVector2D PreDragLocation = PreDragKeyLocations[OldKeyHandle];
		FVector2D NewLocation = PreDragLocation + TotalMoveDistance;

		// Update the key's value without updating the tangents.
		if (MovementAxisLock != EMovementAxisLock::AxisLock_Horizontal)
		{
			Curve->SetKeyValue(OldKeyHandle, NewLocation.Y, false);
		}

		// Changing the time of a key returns a new handle, so make sure to update existing references.
		if (MovementAxisLock != EMovementAxisLock::AxisLock_Vertical)
		{
			Curve->SetKeyTime(OldKeyHandle, NewLocation.X);
			SelectedKeys[i] = FSelectedCurveKey(Curve, OldKeyHandle);
			PreDragKeyLocations.Remove(OldKeyHandle);
			PreDragKeyLocations.Add(OldKeyHandle, PreDragLocation);
		}

		UniqueCurves.Add(Curve);
		ChangedCurveEditInfos.Add(GetViewModelForCurve(Curve)->CurveInfo);
	}

	if (HasRichCurves())
	{
		// update auto tangents for all curves encountered, once each only
		for(TSet<FRealCurve*>::TIterator SetIt(UniqueCurves);SetIt;++SetIt)
		{
			((FRichCurve*)(*SetIt))->AutoSetTangents();
		}
	}

	if (ChangedCurveEditInfos.Num())
	{
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

TOptional<float> SCurveEditor::GetKeyValue(FSelectedCurveKey Key) const
{
	if(IsValidCurve(Key.Curve))
	{
		return Key.Curve->GetKeyValue(Key.KeyHandle);
	}

	return TOptional<float>();
}

TOptional<float> SCurveEditor::GetKeyTime(FSelectedCurveKey Key) const
{
	if ( IsValidCurve(Key.Curve) )
	{
		return Key.Curve->GetKeyTime(Key.KeyHandle);
	}

	return TOptional<float>();
}

void SCurveEditor::EmptyKeySelection()
{
	SelectedKeys.Empty();
}

void SCurveEditor::AddToKeySelection(FSelectedCurveKey Key)
{
	SelectedKeys.AddUnique(Key);
}

void SCurveEditor::RemoveFromKeySelection(FSelectedCurveKey Key)
{
	SelectedKeys.Remove(Key);
}

bool SCurveEditor::IsKeySelected(FSelectedCurveKey Key) const
{
	return SelectedKeys.Contains(Key);
}

bool SCurveEditor::AreKeysSelected() const
{
	return SelectedKeys.Num() > 0;
}

void SCurveEditor::EmptyTangentSelection()
{
	SelectedTangents.Empty();
}

void SCurveEditor::AddToTangentSelection(FSelectedTangent Tangent)
{
	SelectedTangents.Add(Tangent);
}

void SCurveEditor::RemoveFromTangentSelection(FSelectedTangent Tangent)
{
	SelectedTangents.Remove(Tangent);
}

bool SCurveEditor::IsTangentSelected(FSelectedTangent Tangent) const
{
	return SelectedTangents.Contains(Tangent);
}

bool SCurveEditor::AreTangentsSelected() const
{
	return SelectedTangents.Num() > 0;
}

bool SCurveEditor::IsTangentVisible(FRichCurve* Curve, FKeyHandle KeyHandle, bool& bIsTangentSelected, bool& bIsArrivalSelected, bool& bIsLeaveSelected) const
{
	bIsTangentSelected = false;
	bIsArrivalSelected = false;
	bIsLeaveSelected = false;

	bool IsSelected = IsKeySelected(FSelectedCurveKey(Curve,KeyHandle));
	for (auto SelectedTangent : SelectedTangents)
	{
		if (SelectedTangent.Key.KeyHandle == KeyHandle)
		{
			if (SelectedTangent.bIsArrival)
				bIsArrivalSelected = true;
			else
				bIsLeaveSelected = true;
			bIsTangentSelected = true;
		}
	}

	return (IsSelected || bIsTangentSelected || Settings->GetTangentVisibility() == ECurveEditorTangentVisibility::AllTangents) && Settings->GetTangentVisibility() != ECurveEditorTangentVisibility::NoTangents;
}

void SCurveEditor::EmptyAllSelection()
{
	EmptyKeySelection();
	EmptyTangentSelection();
}

void SCurveEditor::ValidateSelection()
{
	//remove all selection if we no longer have a curve interface (Curve Owner)
	if (!CurveOwner)
	{
		EmptyAllSelection();
		return;
	}

	//remove any invalid keys
	for(int32 i = 0;i<SelectedKeys.Num();++i)
	{
		auto Key = SelectedKeys[i];
		if(!IsValidCurve(Key.Curve) || !Key.IsValid())
		{
			SelectedKeys.RemoveAt(i);
			i--;
		}
	}

	// remove any invalid tangents
	for (int32 i = 0;i<SelectedTangents.Num();++i)
	{
		auto Tangent = SelectedTangents[i];
		if (!IsValidCurve(Tangent.Key.Curve) || !Tangent.Key.IsValid())
		{
			SelectedTangents.RemoveAt(i);
			i--;
		}
	}
}

bool SCurveEditor::GetAutoFrame() const
{
	return Settings->GetAutoFrameCurveEditor() && GetAllowAutoFrame();
}

TArray<FRealCurve*> SCurveEditor::GetCurvesToFit() const
{
	TArray<FRealCurve*> FitCurves;

	for(const TSharedPtr<FCurveViewModel>& CurveViewModel : CurveViewModels)
	{
		if (CurveViewModel->bIsVisible && CurveViewModel->CurveInfo.CurveToEdit != nullptr)
		{
			FitCurves.Add(CurveViewModel->CurveInfo.CurveToEdit);
		}
	}

	return FitCurves;
}


bool SCurveEditor::GetFramingRange(const bool bHorizontal, const bool bFrameAll, float& OutMin, float& OutMax) const
{
	auto GetKeyCoord = [bHorizontal](const FRealCurve* Curve, FKeyHandle KeyHandle)
	{
		return bHorizontal ? Curve->GetKeyTime(KeyHandle) : Curve->GetKeyValue(KeyHandle);
	};

	OutMin = FLT_MAX;
	OutMax = -FLT_MAX;
	bool bCenterOnKey = false;
	float Center = 0.0f;

	if (!bFrameAll && SelectedKeys.Num() == 1)
	{
		// One key: center it, using the keys either side of it to decide how much to show
		const FSelectedCurveKey& Key = SelectedKeys[0];
		if (!Key.IsValid())
		{
			return false;
		}

		bCenterOnKey = true;
		Center = GetKeyCoord(Key.Curve, Key.KeyHandle);
		float HalfRange = 0.0f;
		for (FKeyHandle Neighbor : { Key.Curve->GetPreviousKey(Key.KeyHandle), Key.Curve->GetNextKey(Key.KeyHandle) })
		{
			if (Key.Curve->IsKeyHandleValid(Neighbor))
			{
				HalfRange = FMath::Max(HalfRange, FMath::Abs(GetKeyCoord(Key.Curve, Neighbor) - Center));
			}
		}
		OutMin = Center - HalfRange;
		OutMax = Center + HalfRange;
	}
	else if (!bFrameAll && SelectedKeys.Num() > 1)
	{
		// Several keys: frame exactly those keys
		for (const FSelectedCurveKey& Key : SelectedKeys)
		{
			if (Key.IsValid())
			{
				const float Coord = GetKeyCoord(Key.Curve, Key.KeyHandle);
				OutMin = FMath::Min(OutMin, Coord);
				OutMax = FMath::Max(OutMax, Coord);
			}
		}
	}
	else
	{
		// Nothing selected (or framing all): frame every key on the visible curves
		for (FRealCurve* Curve : GetCurvesToFit())
		{
			if (Curve->GetNumKeys() > 0)
			{
				float CurveMin, CurveMax;
				if (bHorizontal)
				{
					Curve->GetTimeRange(CurveMin, CurveMax);
				}
				else
				{
					Curve->GetValueRange(CurveMin, CurveMax);
				}
				OutMin = FMath::Min(OutMin, CurveMin);
				OutMax = FMath::Max(OutMax, CurveMax);
			}
		}
	}

	if (OutMin > OutMax)
	{
		// No keys
		return false;
	}

	if (OutMax - OutMin < CONST_MinViewRange)
	{
		// A single position (e.g. a flat curve, or one key with no neighbors): center it with a range relative to its size
		if (!bCenterOnKey)
		{
			Center = 0.5f * (OutMin + OutMax);
		}
		const float HalfRange = 0.5f * FMath::Max(FMath::Abs(Center), CONST_DefaultZoomRange);
		OutMin = Center - HalfRange;
		OutMax = Center + HalfRange;
	}

	return true;
}

void SCurveEditor::ZoomToFitHorizontal(const bool bZoomToFitAll)
{
	if (CurveViewModels.Num() > 0)
	{
		float InMin, InMax;
		if (GetFramingRange(true, bZoomToFitAll, InMin, InMax))
		{
			const float Size = InMax - InMin;
			InMin -= CONST_FitMargin * Size;
			InMax += CONST_FitMargin * Size;
		}
		else
		{
			InMin = -CONST_FitMargin*2.0f;
			InMax = (CONST_DefaultZoomRange + CONST_FitMargin)*2.0;
		}

		SetInputMinMax(InMin, InMax);
	}
}

FReply SCurveEditor::ZoomToFitHorizontalClicked()
{
	ZoomToFitHorizontal();
	return FReply::Handled();
}

/** Set Default output values when range is too small **/
void SCurveEditor::SetDefaultOutput(const float MinZoomRange)
{
	const float NewMinOutput = (ViewMinOutput.Get() - (0.5f*MinZoomRange));
	const float NewMaxOutput = (ViewMaxOutput.Get() + (0.5f*MinZoomRange));

	SetOutputMinMax(NewMinOutput, NewMaxOutput);
}

void SCurveEditor::ZoomToFitVertical(const bool bZoomToFitAll)
{
	if (GetCurvesToFit().Num() > 0)
	{
		float InMin, InMax;
		if (!GetFramingRange(false, bZoomToFitAll, InMin, InMax))
		{
			// No keys: keep the existing behavior of growing the current view to the default range
			SetDefaultOutput(CONST_DefaultZoomRange);
			InMin = ViewMinOutput.Get();
			InMax = ViewMaxOutput.Get();
		}

		// add margin
		const float Size = InMax - InMin;
		const float NewMinOutput = (InMin - CONST_FitMargin*Size);
		const float NewMaxOutput = (InMax + CONST_FitMargin*Size);

		SetOutputMinMax(NewMinOutput, NewMaxOutput);
	}
}

FReply SCurveEditor::ZoomToFitVerticalClicked()
{
	ZoomToFitVertical();
	return FReply::Handled();
}

void SCurveEditor::ZoomToFit(const bool bZoomToFitAll)
{
	ZoomToFitHorizontal(bZoomToFitAll);
	ZoomToFitVertical(bZoomToFitAll);
}

void SCurveEditor::ToggleInputSnapping()
{
	if (bInputSnappingEnabled.IsBound() == false)
	{
		bInputSnappingEnabled = !bInputSnappingEnabled.Get();
	}
}

void SCurveEditor::ToggleOutputSnapping()
{
	if (bOutputSnappingEnabled.IsBound() == false)
	{
		bOutputSnappingEnabled = !bOutputSnappingEnabled.Get();
	}
}

bool SCurveEditor::IsInputSnappingEnabled() const
{
	return bInputSnappingEnabled.Get();
}

bool SCurveEditor::IsOutputSnappingEnabled() const
{
	return bOutputSnappingEnabled.Get();
}

bool SCurveEditor::ShowTimeInFrames() const
{
	return bShowTimeInFrames.Get();
}

void SCurveEditor::CreateContextMenu(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	TSharedPtr<TArray<TSharedPtr<FCurveViewModel>>> CurvesToAddKeysTo = MakeShareable(new TArray<TSharedPtr<FCurveViewModel>>());

	bool bHoveredCurveValid = false;
	TSharedPtr<FCurveViewModel> HoveredCurve = HitTestCurves(InMyGeometry, InMouseEvent);
	//Curve must be visible and unlocked to show context menu
	if (HoveredCurve.IsValid() && !HoveredCurve->bIsLocked && HoveredCurve->bIsVisible)
	{
		CurvesToAddKeysTo->Add(HoveredCurve);
		bHoveredCurveValid = true;
	}
	else
	{
		// Get all editable curves
		for (auto CurveViewModel : CurveViewModels)
		{
			if (!CurveViewModel->bIsLocked)
			{
				CurvesToAddKeysTo->Add(CurveViewModel);
			}
		}
	}

	const bool bCreateExternalCurve = OnCreateAsset.IsBound() && IsEditingEnabled();
	const bool bShowLinearColorCurve = IsLinearColorCurve();

	// Early out if there's no menu items to show
	if (CurvesToAddKeysTo->Num() == 0 && !bCreateExternalCurve && !bShowLinearColorCurve)
	{
		return;
	}	

	const FVector2D ScreenPosition = FVector2D(InMouseEvent.GetScreenSpacePosition());

	const bool CloseAfterSelection = true;
	FMenuBuilder MenuBuilder( CloseAfterSelection, NULL );

	MenuBuilder.BeginSection("EditCurveEditorActions", LOCTEXT("Actions", "Actions"));
	{
		FText MenuItemLabel;
		FText MenuItemToolTip;

		FText AddKeyToCurveLabelFormat = LOCTEXT("AddKeyToCurveLabelFormat", "Add key to {0}");
		FText AddKeyToCurveToolTipFormat = LOCTEXT("AddKeyToCurveToolTipFormat", "Add a new key at the hovered time to the {0} curve.  Keys can also be added with Shift + Click.");

		FVector2D Position = FVector2D(InMouseEvent.GetScreenSpacePosition());

		if (bHoveredCurveValid)
		{
			MenuItemLabel = FText::Format(AddKeyToCurveLabelFormat, FText::FromName(HoveredCurve->CurveInfo.CurveName));
			MenuItemToolTip = FText::Format(AddKeyToCurveToolTipFormat, FText::FromName(HoveredCurve->CurveInfo.CurveName));
			FUIAction Action = FUIAction(FExecuteAction::CreateSP(this, &SCurveEditor::AddNewKey, InMyGeometry, Position, CurvesToAddKeysTo, true));
			MenuBuilder.AddMenuEntry(MenuItemLabel, MenuItemToolTip, FSlateIcon(), Action);
		}
		else
		{
			if (CurvesToAddKeysTo->Num() == 1)
			{
				MenuItemLabel = FText::Format(AddKeyToCurveLabelFormat, FText::FromName((*CurvesToAddKeysTo)[0]->CurveInfo.CurveName));
				MenuItemToolTip = FText::Format(AddKeyToCurveToolTipFormat, FText::FromName((*CurvesToAddKeysTo)[0]->CurveInfo.CurveName));
				FUIAction Action = FUIAction(FExecuteAction::CreateSP(this, &SCurveEditor::AddNewKey, InMyGeometry, Position, CurvesToAddKeysTo, false));
				MenuBuilder.AddMenuEntry(MenuItemLabel, MenuItemToolTip, FSlateIcon(), Action);
			}
			else if (CurvesToAddKeysTo->Num() > 1) //Dont show the menu if we cannot edit any curve
			{
				//add key to all curve menu entry
				MenuItemLabel = LOCTEXT("AddKeyToAllCurves", "Add key to all curves");
				MenuItemToolTip = LOCTEXT("AddKeyToAllCurveToolTip", "Adds a key at the hovered time to all curves.  Keys can also be added with Shift + Click.");
				FUIAction Action = FUIAction(FExecuteAction::CreateSP(this, &SCurveEditor::AddNewKey, InMyGeometry, Position, CurvesToAddKeysTo, true));
				MenuBuilder.AddMenuEntry(MenuItemLabel, MenuItemToolTip, FSlateIcon(), Action);
				
				//This menu is not required when there is no curve display (color track can hide and show curves)
				if (bAreCurvesVisible.Get())
				{
					//add key and value to all curve menu entry
					MenuItemLabel = LOCTEXT("AddKeyValueToAllCurves", "Add key & value to all curves");
					MenuItemToolTip = LOCTEXT("AddKeyValueToAllCurveToolTip", "Adds a key & value at the hovered time to all curves.  Keys can also be added with Shift + ctrl + Click.");
					Action = FUIAction(FExecuteAction::CreateSP(this, &SCurveEditor::AddNewKey, InMyGeometry, Position, CurvesToAddKeysTo, false));
					MenuBuilder.AddMenuEntry(MenuItemLabel, MenuItemToolTip, FSlateIcon(), Action);
				}
			}
		}
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("CurveEditorActions", LOCTEXT("CurveAction", "Curve Actions") );
	{
		if( bCreateExternalCurve )
		{
			FUIAction Action = FUIAction( FExecuteAction::CreateSP( this, &SCurveEditor::OnCreateExternalCurveClicked ) );
			MenuBuilder.AddMenuEntry
			( 
				LOCTEXT("CreateExternalCurve", "Create External Curve"),
				LOCTEXT("CreateExternalCurve_ToolTip", "Create an external asset using this internal curve"), 
				FSlateIcon(), 
				Action
			);
		}

		if( IsLinearColorCurve() && !bAlwaysDisplayColorCurves )
		{
			FUIAction ShowCurveAction( FExecuteAction::CreateSP( this, &SCurveEditor::OnShowCurveToggled ), FCanExecuteAction(), FIsActionChecked::CreateSP( this, &SCurveEditor::AreCurvesVisible ) );
			MenuBuilder.AddMenuEntry
			(
				LOCTEXT("ShowCurves","Show Curves"),
				LOCTEXT("ShowCurves_ToolTip", "Toggles displaying the curves for linear colors"),
				FSlateIcon(),
				ShowCurveAction,
				NAME_None,
				EUserInterfaceActionType::ToggleButton 
			);
		}

		if( IsLinearColorCurve() && !bAlwaysHideGradientEditor)
		{
			FUIAction ShowGradientAction( FExecuteAction::CreateSP( this, &SCurveEditor::OnShowGradientToggled ), FCanExecuteAction(), FIsActionChecked::CreateSP( this, &SCurveEditor::IsGradientEditorVisible ) );
			MenuBuilder.AddMenuEntry
			(
				LOCTEXT("ShowGradient","Show Gradient"),
				LOCTEXT("ShowGradient_ToolTip", "Toggles displaying the gradient for linear colors"),
				FSlateIcon(),
				ShowGradientAction,
				NAME_None,
				EUserInterfaceActionType::ToggleButton 
			);
		}
	}

	MenuBuilder.EndSection();

	FWidgetPath WidgetPath = InMouseEvent.GetEventPath() != nullptr ? *InMouseEvent.GetEventPath() : FWidgetPath();
	FSlateApplication::Get().PushMenu(SharedThis(this), WidgetPath, MenuBuilder.MakeWidget(), FSlateApplication::Get().GetCursorPos(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

void SCurveEditor::OnCreateExternalCurveClicked()
{
	OnCreateAsset.ExecuteIfBound();
}

void SCurveEditor::OnShowCurveToggled()
{
	if (bAreCurvesVisible.IsBound() && SetAreCurvesVisibleHandler.IsBound())
	{
		SetAreCurvesVisibleHandler.Execute(!bAreCurvesVisible.Get());
	}
	else
	{
		bAreCurvesVisible = !bAreCurvesVisible.Get();
	}
}

UObject* SCurveEditor::CreateCurveObject( TSubclassOf<UCurveBase> CurveType, UObject* PackagePtr, FName& AssetName )
{
	UObject* NewObj = NULL;
	CurveFactory = Cast<UCurveFactory>(NewObject<UFactory>(GetTransientPackage(), UCurveFactory::StaticClass()));
	if(CurveFactory)
	{
		CurveFactory->CurveClass = CurveType;
		NewObj = CurveFactory->FactoryCreateNew( CurveFactory->GetSupportedClass(), PackagePtr, AssetName, RF_Public|RF_Standalone, NULL, GWarn );
	}
	CurveFactory = NULL;
	return NewObj;
}

bool SCurveEditor::IsEditingEnabled() const
{
	return bCanEditTrack;
}

void SCurveEditor::AddReferencedObjects( FReferenceCollector& Collector )
{
	Collector.AddReferencedObject( Settings );
	Collector.AddReferencedObject( CurveFactory );
}

TSharedPtr<FUICommandList> SCurveEditor::GetCommands()
{
	return Commands;
}

bool SCurveEditor::IsValidCurve( FRealCurve* Curve ) const
{
	bool bIsValid = false;
	if(Curve && CurveOwner)
	{
		for(auto CurveViewModel : CurveViewModels)
		{
			if(CurveViewModel->CurveInfo.CurveToEdit == Curve && CurveOwner->IsValidCurve(CurveViewModel->CurveInfo))
			{
				bIsValid = true;
				break;
			}
		}
	}
	return bIsValid;
}

void SCurveEditor::SetInputMinMax(float NewMin, float NewMax)
{
	if (SetInputViewRangeHandler.IsBound())
	{
		SetInputViewRangeHandler.Execute(NewMin, NewMax);
	}
	else
	{
		//if no delegate and view min input isn't using a delegate just set value directly
		if (ViewMinInput.IsBound() == false)
		{
			ViewMinInput.Set(NewMin);
		}

		if (ViewMaxInput.IsBound() == false)
		{
			ViewMaxInput.Set(NewMax);
		}
	}
}

void SCurveEditor::SetOutputMinMax(float NewMin, float NewMax)
{
	if (SetOutputViewRangeHandler.IsBound())
	{
		SetOutputViewRangeHandler.Execute(NewMin, NewMax);
	}
	else
	{
		//if no delegate and view min output isn't using a delegate just set value directly
		if (ViewMinOutput.IsBound() == false)
		{
			ViewMinOutput.Set(NewMin);
		}

		if (ViewMaxOutput.IsBound() == false)
		{
			ViewMaxOutput.Set(NewMax);
		}
	}
}

void SCurveEditor::EmptyAllCurveViewModels()
{
	CurveViewModels.Empty();
}

void SCurveEditor::ClearSelectedCurveViewModels()
{
	for(auto CurveViewModel : CurveViewModels)
	{
		CurveViewModel->bIsSelected = false;
	}
}

void SCurveEditor::SetSelectedCurveViewModel(FRealCurve* CurveToSelect)
{
	TSharedPtr<FCurveViewModel> ViewModel = GetViewModelForCurve(CurveToSelect);
	if (ViewModel.IsValid())
	{
		ViewModel.Get()->bIsSelected = true;
	}
}

bool SCurveEditor::AnyCurveViewModelsSelected() const
{
	for (auto CurveViewModel : CurveViewModels)
	{
		if (CurveViewModel->bIsSelected)
		{
			return true;
		}
	}
	return false;
}

TSharedPtr<FCurveViewModel> SCurveEditor::HitTestCurves(  const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent )
{
	if( AreCurvesVisible() )
	{
		FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());

		const FVector2D HitPosition = FVector2D(InMyGeometry.AbsoluteToLocal( InMouseEvent.GetScreenSpacePosition()  ));

		TArray<FRealCurve*> CurvesHit;

		for(auto CurveViewModel : CurveViewModels)
		{

			FRealCurve* Curve = CurveViewModel->CurveInfo.CurveToEdit;

			if (IsValidCurve(Curve))
			{
				float Time		 = ScaleInfo.LocalXToInput(HitPosition.X);
				float KeyScreenY = ScaleInfo.OutputToLocalY(Curve->Eval(Time));

				if( HitPosition.Y > (KeyScreenY - (0.5f * CONST_CurveSize.Y)) &&
					HitPosition.Y < (KeyScreenY + (0.5f * CONST_CurveSize.Y)))
				{
					return CurveViewModel;
				}
			}
		}
	}

	return TSharedPtr<FCurveViewModel>();
}

bool SCurveEditor::IsCurveSelectable(TSharedPtr<FCurveViewModel> CurveViewModel) const
{		
	bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();
	bool bDisabled = bAnyCurveViewModelsSelected && !CurveViewModel->bIsSelected;

	return !CurveViewModel->bIsLocked && CurveViewModel->bIsVisible && !bDisabled;
}

SCurveEditor::FSelectedTangent SCurveEditor::HitTestCubicTangents( const FGeometry& InMyGeometry, const FVector2D& HitScreenPosition )
{
	FSelectedTangent Tangent;

	if( AreCurvesVisible() && HasRichCurves() )
	{
		FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());

		const FVector2D HitPosition = FVector2D(InMyGeometry.AbsoluteToLocal( FVector2f(HitScreenPosition)));

		for (auto CurveViewModel : CurveViewModels)
		{
			if (IsCurveSelectable(CurveViewModel))
			{
				FRichCurve* Curve = (FRichCurve*)CurveViewModel->CurveInfo.CurveToEdit;
				if (Curve != NULL)
				{
					for (auto It(Curve->GetKeyHandleIterator()); It; ++It)
					{
						FKeyHandle KeyHandle = *It;
						FSelectedCurveKey SelectedCurveKey(Curve, KeyHandle);

						if(SelectedCurveKey.IsValid())
						{
							bool bIsTangentSelected = false;
							bool bIsArrivalSelected = false;
							bool bIsLeaveSelected = false;
							bool bIsTangentVisible = IsTangentVisible(Curve, KeyHandle, bIsTangentSelected, bIsArrivalSelected, bIsLeaveSelected);

							if (bIsTangentVisible)
							{
								float Time		 = ScaleInfo.LocalXToInput(HitPosition.X);
								float KeyScreenY = ScaleInfo.OutputToLocalY(Curve->Eval(Time));

								FVector2D Arrive, Leave;
								GetTangentPoints(ScaleInfo, SelectedCurveKey, Arrive, Leave);

								if( HitPosition.Y > (Arrive.Y - (0.5f * CONST_CurveSize.Y)) &&
									HitPosition.Y < (Arrive.Y + (0.5f * CONST_CurveSize.Y)) &&
									HitPosition.X > (Arrive.X - (0.5f * CONST_TangentSize.X)) && 
									HitPosition.X < (Arrive.X + (0.5f * CONST_TangentSize.X)))
								{
									Tangent.Key = SelectedCurveKey;
									Tangent.bIsArrival = true;
									break;
								}
								if( HitPosition.Y > (Leave.Y - (0.5f * CONST_CurveSize.Y)) &&
									HitPosition.Y < (Leave.Y  + (0.5f * CONST_CurveSize.Y)) &&
									HitPosition.X > (Leave.X - (0.5f * CONST_TangentSize.X)) && 
									HitPosition.X < (Leave.X + (0.5f * CONST_TangentSize.X)))
								{
									Tangent.Key = SelectedCurveKey;
									Tangent.bIsArrival = false;
									break;
								}
							}
						}
					}
				}
			}
		}
	}

	return Tangent;
}

void SCurveEditor::OnSelectInterpolationMode(ERichCurveInterpMode InterpMode, ERichCurveTangentMode TangentMode)
{
	const bool bHasRichCurves = HasRichCurves();
	if (CurveOwner && (SelectedKeys.Num() > 0 || SelectedTangents.Num() > 0) && (InterpMode != RCIM_Cubic || bHasRichCurves))
	{
		const FScopedTransaction Transaction(LOCTEXT("CurveEditor_SetInterpolationMode", "Select Interpolation Mode"));
		CurveOwner->ModifyOwner();

		if (bHasRichCurves)
		{
			for (auto It = SelectedKeys.CreateIterator(); It; ++It)
			{
				FSelectedCurveKey& Key = *It;
				FRichCurve* RichCurve = (FRichCurve*)Key.Curve;
				check(IsValidCurve(RichCurve));
				RichCurve->SetKeyInterpMode(Key.KeyHandle, InterpMode);
				RichCurve->SetKeyTangentMode(Key.KeyHandle, TangentMode);
			}

			for (auto It = SelectedTangents.CreateIterator(); It; ++It)
			{
				FSelectedTangent& Tangent = *It;
				FRichCurve* RichCurve = (FRichCurve*)Tangent.Key.Curve;
				check(IsValidCurve(RichCurve));
				RichCurve->SetKeyInterpMode(Tangent.Key.KeyHandle, InterpMode);
				RichCurve->SetKeyTangentMode(Tangent.Key.KeyHandle, TangentMode);
			}
		}
		else
		{
			for (auto It = SelectedKeys.CreateIterator(); It; ++It)
			{
				FSelectedCurveKey& Key = *It;
				FSimpleCurve* SimpleCurve = (FSimpleCurve*)Key.Curve;
				check(IsValidCurve(SimpleCurve));
				SimpleCurve->SetKeyInterpMode(InterpMode);
			}
		}

		TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

bool SCurveEditor::IsInterpolationModeSelected(ERichCurveInterpMode InterpMode, ERichCurveTangentMode TangentMode)
{
	const bool bHasRichCurves = HasRichCurves();
	if (SelectedKeys.Num() > 0)
	{
		for (auto SelectedKey : SelectedKeys)
		{
			if (SelectedKey.Curve->GetKeyInterpMode(SelectedKey.KeyHandle) != InterpMode || (bHasRichCurves && ((FRichCurve*)SelectedKey.Curve)->GetKeyTangentMode(SelectedKey.KeyHandle) != TangentMode))
			{
				return false;
			}
		}
		return true;
	}
	else if (SelectedTangents.Num() > 0)
	{
		for (auto SelectedTangent : SelectedTangents)
		{
			if (SelectedTangent.Key.Curve->GetKeyInterpMode(SelectedTangent.Key.KeyHandle) != InterpMode || ((FRichCurve*)SelectedTangent.Key.Curve)->GetKeyTangentMode(SelectedTangent.Key.KeyHandle) != TangentMode)
			{
				return false;
			}
		}
		return true;
	}
	else
	{
		return false;
	}
}

bool SCurveEditor::HasRichCurves() const
{
	return CurveOwner && CurveOwner->HasRichCurves();
}

void SCurveEditor::OnFlattenOrStraightenTangents(bool bFlattenTangents)
{
	if (CurveOwner && (SelectedKeys.Num() > 0 || SelectedTangents.Num() > 0) && HasRichCurves())
	{
		const FScopedTransaction Transaction(LOCTEXT("CurveEditor_FlattenTangents", "Flatten Tangents"));
		CurveOwner->ModifyOwner();

		auto OnFlattenOrStraightenTangents_Internal = [this, bFlattenTangents](FSelectedCurveKey& Key)
		{
			FRichCurve* RichCurve = (FRichCurve*)Key.Curve;
			check(IsValidCurve(RichCurve));

			float LeaveTangent = RichCurve->GetKey(Key.KeyHandle).LeaveTangent;
			float ArriveTangent = RichCurve->GetKey(Key.KeyHandle).ArriveTangent;

			if (bFlattenTangents)
			{
				LeaveTangent = 0;
				ArriveTangent = 0;
			}
			else
			{
				LeaveTangent = (LeaveTangent + ArriveTangent) * 0.5f;
				ArriveTangent = LeaveTangent;
			}

			RichCurve->GetKey(Key.KeyHandle).LeaveTangent = LeaveTangent;
			RichCurve->GetKey(Key.KeyHandle).ArriveTangent = ArriveTangent;
			if (RichCurve->GetKey(Key.KeyHandle).InterpMode == RCIM_Cubic &&
				RichCurve->GetKey(Key.KeyHandle).TangentMode == RCTM_Auto)
			{
				RichCurve->GetKey(Key.KeyHandle).TangentMode = RCTM_User;
			}
		};

		for(auto It = SelectedKeys.CreateIterator();It;++It)
		{
			OnFlattenOrStraightenTangents_Internal(*It);
		}
				
		for(auto It = SelectedTangents.CreateIterator();It;++It)
		{
			OnFlattenOrStraightenTangents_Internal(It->Key);
		}

		TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

void SCurveEditor::OnBakeCurve()
{
	float BakeSampleRate = InputSnap.IsSet() ? InputSnap.Get() : 0.05f;

	// Display dialog and let user enter sample rate.
	GenericTextEntryModeless(
		NSLOCTEXT("CurveEditor.Popups", "BakeSampleRate", "Sample Rate"),
		FText::AsNumber( BakeSampleRate ),
		FOnTextCommitted::CreateSP(this, &SCurveEditor::OnBakeCurveSampleRateCommitted)
		);
}

void SCurveEditor::OnBakeCurveSampleRateCommitted(const FText& InText, ETextCommit::Type CommitInfo)
{
	if (!CurveOwner)
	{
		return;
	}
	
	CloseEntryPopupMenu();
	if (CommitInfo == ETextCommit::OnEnter)
	{
		double NewBakeSampleRate = FCString::Atod(*InText.ToString());
		const bool bIsNumber = InText.IsNumeric(); 
		if (!bIsNumber)
		{
			return;
		}
		if (NewBakeSampleRate <= 0.0)
		{
			UE_LOGF(LogSCurveEditor, Error, "Invalid Bake Sample Rate");
			return;
		}

		const float BakeSampleRate = (float)NewBakeSampleRate;

		const FScopedTransaction Transaction(LOCTEXT("CurveEditor_BakeCurve", "Bake Curve"));
		CurveOwner->ModifyOwner();

		bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

		TArray<FRichCurveEditInfo> ChangedCurveEditInfos;

		// If keys are selected, bake between them
		TMap<FRealCurve*, TInterval<float> > CurveRangeMap;
		for (auto SelectedKey : SelectedKeys)
		{
			float SelectedTime = SelectedKey.Curve->GetKeyTime(SelectedKey.KeyHandle);
			if (CurveRangeMap.Find(SelectedKey.Curve) != nullptr)
			{
				CurveRangeMap[SelectedKey.Curve].Include(SelectedTime);
			}
			else
			{
				CurveRangeMap.Add(SelectedKey.Curve, TInterval<float>(SelectedTime, SelectedTime));
			}
		}

		if (CurveRangeMap.Num())
		{
			for (auto CurveToBake : CurveRangeMap)
			{
				if (CurveToBake.Value.Min != CurveToBake.Value.Max)
				{
					CurveToBake.Key->BakeCurve(BakeSampleRate, CurveToBake.Value.Min, CurveToBake.Value.Max);
					ChangedCurveEditInfos.Add(GetViewModelForCurve(CurveToBake.Key)->CurveInfo);
				}
				else
				{
					UE_LOGF(LogSCurveEditor, Warning, "Unable to bake single-point curve. Check if you don't have a single key selected before Baking.");
				}
			}
		}
		else
		{
			for (auto CurveViewModel : CurveViewModels)
			{
				if (!bAnyCurveViewModelsSelected || CurveViewModel->bIsSelected)
				{
					CurveViewModel->CurveInfo.CurveToEdit->BakeCurve(BakeSampleRate);
					ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
				}
			}
		}

		if (ChangedCurveEditInfos.Num())
		{
			CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
		}
	}
}

void SCurveEditor::OnReduceCurve()
{
	// Display dialog and let user enter tolerance.
	GenericTextEntryModeless(
		NSLOCTEXT("CurveEditor.Popups", "ReduceCurveTolerance", "Tolerance"),
		FText::AsNumber( ReduceTolerance ),
		FOnTextCommitted::CreateSP(this, &SCurveEditor::OnReduceCurveToleranceCommitted)
		);
}

void SCurveEditor::OnReduceCurveToleranceCommitted(const FText& InText, ETextCommit::Type CommitInfo)
{
	if (!CurveOwner)
	{
		return;
	}
	
	CloseEntryPopupMenu();
	if (CommitInfo == ETextCommit::OnEnter)
	{
		double NewTolerance = FCString::Atod(*InText.ToString());
		const bool bIsNumber = InText.IsNumeric(); 
		if(!bIsNumber)
			return;

		ReduceTolerance = (float)NewTolerance;

		const FScopedTransaction Transaction(LOCTEXT("CurveEditor_ReduceCurve", "Reduce Curve"));
		CurveOwner->ModifyOwner();

		bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

		TArray<FRichCurveEditInfo> ChangedCurveEditInfos;

		// If keys are selected, bake between them
		TMap<FRealCurve*, TInterval<float> > CurveRangeMap;
		for (auto SelectedKey : SelectedKeys)
		{
			float SelectedTime = SelectedKey.Curve->GetKeyTime(SelectedKey.KeyHandle);
			if (CurveRangeMap.Find(SelectedKey.Curve) != nullptr)
			{
				CurveRangeMap[SelectedKey.Curve].Include(SelectedTime);
			}
			else
			{
				CurveRangeMap.Add(SelectedKey.Curve, TInterval<float>(SelectedTime, SelectedTime));
			}
		}

		if (CurveRangeMap.Num())
		{
			for (auto CurveToBake : CurveRangeMap)
			{
				CurveToBake.Key->RemoveRedundantKeys(ReduceTolerance, CurveToBake.Value.Min, CurveToBake.Value.Max);
				ChangedCurveEditInfos.Add(GetViewModelForCurve(CurveToBake.Key)->CurveInfo);
			}
		}
		else
		{
			for (auto CurveViewModel : CurveViewModels)
			{
				if (!bAnyCurveViewModelsSelected || CurveViewModel->bIsSelected)
				{
					CurveViewModel->CurveInfo.CurveToEdit->RemoveRedundantKeys(ReduceTolerance);
					ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
				}
			}
		}

		if (ChangedCurveEditInfos.Num())
		{
			CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
		}
	}
}


void SCurveEditor::OnSelectPreInfinityExtrap(ERichCurveExtrapolation Extrapolation)
{
	if (!CurveOwner)
	{
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("CurveEditor_SetPreInfinityExtrapolation", "Set Pre-Infinity Extrapolation"));
	CurveOwner->ModifyOwner();

	bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

	TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
	for (auto CurveViewModel : CurveViewModels)
	{
		if (!bAnyCurveViewModelsSelected || CurveViewModel->bIsSelected)
		{
			if (CurveViewModel->CurveInfo.CurveToEdit->PreInfinityExtrap != Extrapolation)
			{
				CurveViewModel->CurveInfo.CurveToEdit->PreInfinityExtrap = Extrapolation;
				ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
			}
		}
	}

	if (ChangedCurveEditInfos.Num())
	{
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

bool SCurveEditor::IsPreInfinityExtrapSelected(ERichCurveExtrapolation Extrapolation)
{
	bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

	for (auto CurveViewModel : CurveViewModels)
	{
		// If there are any curves selected, the setting must match all of the selected curves
		if (bAnyCurveViewModelsSelected)
		{
			if (CurveViewModel->bIsSelected)
			{
				if (CurveViewModel->CurveInfo.CurveToEdit->PreInfinityExtrap != Extrapolation)
				{
					return false;
				}
			}
		}
		else
		{
			if (CurveViewModel->CurveInfo.CurveToEdit->PreInfinityExtrap != Extrapolation)
			{
				return false;
			}
		}
	}

	return CurveViewModels.Num() > 0;
}

void SCurveEditor::OnSelectPostInfinityExtrap(ERichCurveExtrapolation Extrapolation)
{
	if (!CurveOwner)
	{
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("CurveEditor_SetPostInfinityExtrapolation", "Set Post-Infinity Extrapolation"));
	CurveOwner->ModifyOwner();

	bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

	TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
	for (auto CurveViewModel : CurveViewModels)
	{
		if (!bAnyCurveViewModelsSelected || CurveViewModel->bIsSelected)
		{
			if (CurveViewModel->CurveInfo.CurveToEdit->PostInfinityExtrap != Extrapolation)
			{
				CurveViewModel->CurveInfo.CurveToEdit->PostInfinityExtrap = Extrapolation;
				ChangedCurveEditInfos.Add(CurveViewModel->CurveInfo);
			}
		}
	}

	if (ChangedCurveEditInfos.Num())
	{
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

bool SCurveEditor::IsPostInfinityExtrapSelected(ERichCurveExtrapolation Extrapolation)
{
	bool bAnyCurveViewModelsSelected = AnyCurveViewModelsSelected();

	for (auto CurveViewModel : CurveViewModels)
	{
		// If there are any curves selected, the setting must match all of the selected curves
		if (bAnyCurveViewModelsSelected)
		{
			if (CurveViewModel->bIsSelected)
			{
				if (CurveViewModel->CurveInfo.CurveToEdit->PostInfinityExtrap != Extrapolation)
				{
					return false;
				}
			}
		}
		else
		{
			if (CurveViewModel->CurveInfo.CurveToEdit->PostInfinityExtrap != Extrapolation)
			{
				return false;
			}
		}
	}

	return CurveViewModels.Num() > 0;
}

void SCurveEditor::MoveTangents(FTrackScaleInfo& ScaleInfo, FVector2D Delta)
{
	if (!CurveOwner)
	{
		return;
	}
	
	TArray<FRichCurveEditInfo> ChangedCurveEditInfos;
	CurveOwner->ModifyOwnerChange();

	for (const FSelectedTangent& SelectedTangent : SelectedTangents)
	{
		FRichCurveKey& RichKey = ((FRichCurve*)SelectedTangent.Key.Curve)->GetKey(SelectedTangent.Key.KeyHandle);

		const FSelectedCurveKey &Key = SelectedTangent.Key;
		float PreDragArriveTangent = PreDragTangents[SelectedTangent.Key.KeyHandle][0];
		float PreDragLeaveTangent = PreDragTangents[SelectedTangent.Key.KeyHandle][1];

		// Get tangent points in screen space
		FVector2D ArriveTangentDir = CalcTangentDir( PreDragArriveTangent );
		FVector2D LeaveTangentDir = CalcTangentDir( PreDragLeaveTangent );

		FVector2D KeyPosition( Key.Curve->GetKeyTime(Key.KeyHandle),Key.Curve->GetKeyValue(Key.KeyHandle) );

		ArriveTangentDir.Y *= -1.0f;
		LeaveTangentDir.Y *= -1.0f;
		FVector2D ArrivePosition = -ArriveTangentDir + KeyPosition;

		FVector2D LeavePosition = LeaveTangentDir + KeyPosition;

		FVector2D Arrive = FVector2D(ScaleInfo.InputToLocalX(ArrivePosition.X), ScaleInfo.OutputToLocalY(ArrivePosition.Y));
		FVector2D Leave = FVector2D(ScaleInfo.InputToLocalX(LeavePosition.X), ScaleInfo.OutputToLocalY(LeavePosition.Y));

		FVector2D KeyScreenPosition = FVector2D(ScaleInfo.InputToLocalX(KeyPosition.X), ScaleInfo.OutputToLocalY(KeyPosition.Y));

		FVector2D ToArrive = Arrive - KeyScreenPosition;
		ToArrive.Normalize();

		Arrive = KeyScreenPosition + ToArrive*CONST_KeyTangentOffset;

		FVector2D ToLeave = Leave - KeyScreenPosition;
		ToLeave.Normalize();

		Leave = KeyScreenPosition + ToLeave*CONST_KeyTangentOffset;

		// New arrive and leave directions in screen space
		if (SelectedTangent.bIsArrival)
		{
			Arrive += Delta;
			Leave -= Delta;
		}
		else
		{
			Arrive -= Delta;
			Leave += Delta;
		}

		// Convert back to input/output space
		FVector2D NewArriveDir(ScaleInfo.LocalXToInput(Arrive.X), ScaleInfo.LocalYToOutput(Arrive.Y));
		FVector2D NewLeaveDir(ScaleInfo.LocalXToInput(Leave.X), ScaleInfo.LocalYToOutput(Leave.Y));

		// Compute tangents
		float NewArriveTangent = CalcTangent(-1.f*(NewArriveDir - KeyPosition));
		float NewLeaveTangent = CalcTangent(NewLeaveDir - KeyPosition);

		if(RichKey.TangentMode != RCTM_Break)
		{
			RichKey.ArriveTangent = NewArriveTangent;
			RichKey.LeaveTangent = NewLeaveTangent;
		
			RichKey.TangentMode = RCTM_User;
		}
		else
		{
			if(SelectedTangent.bIsArrival)
			{
				RichKey.ArriveTangent = NewArriveTangent;
			}
			else
			{
				RichKey.LeaveTangent = NewLeaveTangent;
			}
		}	

		RichKey.InterpMode = RCIM_Cubic;

		ChangedCurveEditInfos.Add(GetViewModelForCurve(SelectedTangent.Key.Curve)->CurveInfo);
	}

	if (ChangedCurveEditInfos.Num())
	{
		CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
	}
}

void SCurveEditor::GetTangentPoints(  FTrackScaleInfo &ScaleInfo, const FSelectedCurveKey &Key, FVector2D& Arrive, FVector2D& Leave ) const
{
	FVector2D ArriveTangentDir = CalcTangentDir( ((FRichCurve*)Key.Curve)->GetKey(Key.KeyHandle).ArriveTangent);
	FVector2D LeaveTangentDir = CalcTangentDir( ((FRichCurve*)Key.Curve)->GetKey(Key.KeyHandle).LeaveTangent);

	FVector2D KeyPosition( Key.Curve->GetKeyTime(Key.KeyHandle),Key.Curve->GetKeyValue(Key.KeyHandle) );

	ArriveTangentDir.Y *= -1.0f;
	LeaveTangentDir.Y *= -1.0f;
	FVector2D ArrivePosition = -ArriveTangentDir + KeyPosition;

	FVector2D LeavePosition = LeaveTangentDir + KeyPosition;

	Arrive = FVector2D(ScaleInfo.InputToLocalX(ArrivePosition.X), ScaleInfo.OutputToLocalY(ArrivePosition.Y));
	Leave = FVector2D(ScaleInfo.InputToLocalX(LeavePosition.X), ScaleInfo.OutputToLocalY(LeavePosition.Y));

	FVector2D KeyScreenPosition = FVector2D(ScaleInfo.InputToLocalX(KeyPosition.X), ScaleInfo.OutputToLocalY(KeyPosition.Y));

	FVector2D ToArrive = Arrive - KeyScreenPosition;
	ToArrive.Normalize();

	Arrive = KeyScreenPosition + ToArrive*CONST_KeyTangentOffset;

	FVector2D ToLeave = Leave - KeyScreenPosition;
	ToLeave.Normalize();

	Leave = KeyScreenPosition + ToLeave*CONST_KeyTangentOffset;
}

TArray<SCurveEditor::FSelectedCurveKey> SCurveEditor::GetEditableKeysWithinMarquee(const FGeometry& InMyGeometry, FVector2D MarqueeTopLeft, FVector2D MarqueeBottomRight) const
{
	TArray<FSelectedCurveKey> KeysWithinMarquee;
	if (AreCurvesVisible())
	{
		FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());
		for (auto CurveViewModel : CurveViewModels)
		{
			if (IsCurveSelectable(CurveViewModel))
			{
				FRealCurve* Curve = CurveViewModel->CurveInfo.CurveToEdit;
				if (Curve != NULL)
				{
					for (auto It(Curve->GetKeyHandleIterator()); It; ++It)
					{
						float KeyScreenX = ScaleInfo.InputToLocalX(Curve->GetKeyTime(*It));
						float KeyScreenY = ScaleInfo.OutputToLocalY(Curve->GetKeyValue(*It));

						if (KeyScreenX >= (MarqueeTopLeft.X - (0.5f * CONST_KeySize.X)) &&
							KeyScreenX <= (MarqueeBottomRight.X + (0.5f * CONST_KeySize.X)) &&
							KeyScreenY >= (MarqueeTopLeft.Y - (0.5f * CONST_KeySize.Y)) &&
							KeyScreenY <= (MarqueeBottomRight.Y + (0.5f * CONST_KeySize.Y)))
						{
							KeysWithinMarquee.Add(FSelectedCurveKey(Curve, *It));
						}
					}
				}
			}
		}
	}

	return KeysWithinMarquee;
}

TArray<SCurveEditor::FSelectedTangent> SCurveEditor::GetEditableTangentsWithinMarquee(const FGeometry& InMyGeometry, FVector2D MarqueeTopLeft, FVector2D MarqueeBottomRight) const
{
	FBox MarqueeBox;
	MarqueeBox.Min = FVector(MarqueeTopLeft.X, MarqueeTopLeft.Y, 0);
	MarqueeBox.Max = FVector(MarqueeBottomRight.X, MarqueeBottomRight.Y, 0);

	TArray<FSelectedTangent> TangentsWithinMarquee;
	if (AreCurvesVisible() && HasRichCurves())
	{
		FTrackScaleInfo ScaleInfo = MakeScaleInfo(InMyGeometry.GetLocalSize());
		for (auto CurveViewModel : CurveViewModels)
		{
			if (IsCurveSelectable(CurveViewModel))
			{
				FRichCurve* Curve = (FRichCurve*)CurveViewModel->CurveInfo.CurveToEdit;
				if (Curve != NULL)
				{
					for (auto It(Curve->GetKeyHandleIterator()); It; ++It)
					{
						FKeyHandle KeyHandle = *It;
						FSelectedCurveKey SelectedCurveKey(Curve, KeyHandle);

						if(SelectedCurveKey.IsValid())
						{
							bool bIsTangentSelected = false;
							bool bIsArrivalSelected = false;
							bool bIsLeaveSelected = false;
							bool bIsTangentVisible = IsTangentVisible(Curve, KeyHandle, bIsTangentSelected, bIsArrivalSelected, bIsLeaveSelected);

							if (bIsTangentVisible)
							{
								FVector2D Arrive, Leave;
								GetTangentPoints(ScaleInfo, SelectedCurveKey, Arrive, Leave);

								bool bArriveInside = MarqueeBox.IsInsideOrOn(FVector(Arrive.X, Arrive.Y, 0));
								bool bLeaveInside = MarqueeBox.IsInsideOrOn(FVector(Leave.X, Leave.Y, 0));

								if (bArriveInside || bLeaveInside)
								{
									FSelectedTangent SelectedTangent(SelectedCurveKey);
									SelectedTangent.bIsArrival = bArriveInside;
									TangentsWithinMarquee.Add(SelectedTangent);
								}	
							}
						}
					}
				}
			}
		}
	}
	return TangentsWithinMarquee;
}

void SCurveEditor::BeginDragTransaction()
{
	TransactionIndex = GEditor->BeginTransaction( LOCTEXT("CurveEditor_Drag", "Mouse Drag") );
	if (CurveOwner)
	{
		CurveOwner->ModifyOwner();
		CurveOwner->SetOnCurveChangedIsInteractive(true);
	}
}

void SCurveEditor::EndDragTransaction()
{
	if (CurveOwner)
	{
		CurveOwner->SetOnCurveChangedIsInteractive(false);
	}

	if ( TransactionIndex >= 0 )
	{
		TArray<FRichCurveEditInfo> ChangedCurveEditInfos;

		if (DragState == EDragState::DragKey || DragState == EDragState::FreeDrag)
		{
			for (auto SelectedKey : SelectedKeys)
			{
				ChangedCurveEditInfos.Add(GetViewModelForCurve(SelectedKey.Curve)->CurveInfo);
			}
		}
		else if (DragState == EDragState::DragTangent)
		{
			for (auto SelectedTangent : SelectedTangents)
			{
				ChangedCurveEditInfos.Add(GetViewModelForCurve(SelectedTangent.Key.Curve)->CurveInfo);
			}
		}

		if (CurveOwner && ChangedCurveEditInfos.Num())
		{
			CurveOwner->OnCurveChanged(ChangedCurveEditInfos);
		}
		
		GEditor->EndTransaction();
		TransactionIndex = -1;
	}
}

bool SCurveEditor::FSelectedTangent::IsValid() const
{
	return Key.IsValid();
}

void SCurveEditor::UndoAction()
{
	GEditor->UndoTransaction();
}

void SCurveEditor::RedoAction()
{
	GEditor->RedoTransaction();
}

void SCurveEditor::RefreshDetailsView()
{
	check(!bIsPendingRebuilt);

	bIsPendingRebuilt = true;

	//To clean up dangling references
	EmptyAllSelection();
	EmptyAllCurveViewModels();

	// Refresh will still happen in the current frame, but it's important to make it asynchronous because its possible the user sets value through property handle multiple times inside an atomic action
	// Making it synchronous will invalidate property nodes for all the subsequent property handle set value operation.
	RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSPLambda(
		this,
		[this](double, float)
		{
			if(const TSharedPtr<IPropertyUtilities> PropertyUtilities = PropertyUtilitiesWeak.Pin())
			{
				//Rebuild the widget so it will reference to the new correct address of Curves, and show things correctly
				PropertyUtilities->ForceRefresh();
			}
			else
			{
				// No details view to rebuild us (e.g. the pop-out editor, whose owner is a proxy, or a graph pin): re-read the curves
				// from the owner ourselves so the editor doesn't stay empty, and allow later refreshes
				bIsPendingRebuilt = false;
				if (CurveOwner)
				{
					SetCurveOwner(CurveOwner, bCanEditTrack);
				}
			}

			return EActiveTimerReturnType::Stop;
		}
	));

	ValidateSelection();
}

void SCurveEditor::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
	if (CurveOwner && CurveOwner->GetOwners().Contains(Object))
	{
		if (!bIsPendingRebuilt)
		{
			if (GIsTransacting)
			{
				RefreshDetailsView();
			}
			else
			{
				// The curves may have been edited elsewhere (e.g. in the pop-out editor, which replaces the owner's keys): drop any
				// selected keys whose handles no longer exist
				ValidateSelection();
			}
		}
	}
}

bool SCurveEditor::HaveCurveAddressesChanged() const
{
	if (CurveOwner == nullptr)
	{
		return true;
	}

	TArray<FRichCurveEditInfo> CachedCurveEditInfos;
	for (const TSharedPtr<FCurveViewModel>& CurveViewModel : CurveViewModels)
	{
		CachedCurveEditInfos.Add(CurveViewModel->CurveInfo);
	}

	return CurveOwner->HaveCurveAddressesChanged(CachedCurveEditInfos);
}

void SCurveEditor::OnRootPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	if (!bIsPendingRebuilt)
	{
		// CurveEditor will hold dangling references to CurveData and access them in some cases :
		// - Curve Data is inline allocated, or wrapped by InstancedStruct, in a container. And we do Array Remove/Clear op, or Add that causes resize
		// - Curve Data is wrapped by InstancedStruct in a Container, and we do undo/redo(will trigger emptying and refilling the container, causing address changed)
		// - Curve Data is wrapped by InstancedStruct and InstancedStruct is being reset/replaced, causing actual memory address changed
		// todo: should only rebuild when it's the InstanceStruct with ValueSet. But currently there is no way to detect if there is an InstanceStruct in the PropertyNode Hierarchy.
		// Removal, reorder and reset can bind the editor to different data while leaving it at the same address,
		// so an address comparison cannot detect them and they always rebuild.
		const bool bMustRebuild = (PropertyChangedEvent.ChangeType
			& (EPropertyChangeType::ArrayRemove
			| EPropertyChangeType::ArrayClear
			| EPropertyChangeType::ArrayMove
			| EPropertyChangeType::ResetToDefault)) != 0;

		// Additions, duplication and value edits leave the editor bound to the same element, but can still relocate it;
		// rebuild only when the cached addresses actually moved. Duplication before the bound element shifts its address,
		// while duplication after it leaves the existing binding unchanged.
		const bool bCurveAddressChanged = (PropertyChangedEvent.ChangeType
			& (EPropertyChangeType::ArrayAdd
			| EPropertyChangeType::Duplicate
			| EPropertyChangeType::ValueSet)) != 0
			&& HaveCurveAddressesChanged();

		if (bMustRebuild || bCurveAddressChanged)
		{
			RefreshDetailsView();
		}
	}

	ValidateSelection();
}

void SCurveEditor::HandlePackageReloaded(const EPackageReloadPhase InPackageReloadPhase, FPackageReloadedEvent* InPackageReloadedEvent)
{
	if (InPackageReloadPhase == EPackageReloadPhase::OnPackageFixup && CurveOwner)
	{
		// Our curve owner may be an object that has been reloaded, so we need to check that and update the curve editor appropriately
		// We have to do this via the interface as the object addresses stored in the remap table will be offset from the interface pointer due to multiple inheritance
		FCurveOwnerInterface* NewCurveOwner = nullptr;
		if (CurveOwner->RepointCurveOwner(*InPackageReloadedEvent, NewCurveOwner))
		{
			SetCurveOwner(NewCurveOwner, bCanEditTrack);
		}
	}
}

void SCurveEditor::PostUndo(bool bSuccess)
{
	ValidateSelection();
}

bool SCurveEditor::IsLinearColorCurve() const 
{
	return CurveOwner && CurveOwner->IsLinearColorCurve();
}

FVector2D SCurveEditor::SnapLocation(FVector2D InLocation)
{
	if (bInputSnappingEnabled.Get())
	{
		const float InputSnapNow = InputSnap.Get();

		InLocation.X = InputSnapNow != 0 ? FMath::RoundToInt(InLocation.X / InputSnapNow) * InputSnapNow : InLocation.X;
	}

	if (bOutputSnappingEnabled.Get())
	{
		const float OutputSnapNow = OutputSnap.Get();

		InLocation.Y = OutputSnapNow != 0 ? FMath::RoundToInt(InLocation.Y / OutputSnapNow) * OutputSnapNow : InLocation.Y;
	}
	return InLocation;
}

TSharedPtr<FCurveViewModel> SCurveEditor::GetViewModelForCurve(FRealCurve* InCurve)
{
	for (auto CurveViewModel : CurveViewModels)
	{
		if (InCurve == CurveViewModel->CurveInfo.CurveToEdit)
		{
			return CurveViewModel;
		}
	}
	return TSharedPtr<FCurveViewModel>();
}

void SCurveEditor::GenericTextEntryModeless(const FText& DialogText, const FText& DefaultText, FOnTextCommitted OnTextComitted)
{
	TSharedRef<STextEntryPopup> TextEntryPopup = 
		SNew(STextEntryPopup)
		.Label(DialogText)
		.DefaultText(DefaultText)
		.OnTextCommitted(OnTextComitted)
		.ClearKeyboardFocusOnCommit(false)
		.SelectAllTextWhenFocused(true)
		.MaxWidth(1024.0f);

	EntryPopupMenu = FSlateApplication::Get().PushMenu(
		SharedThis(this),
		FWidgetPath(),
		TextEntryPopup,
		FSlateApplication::Get().GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::TypeInPopup)
	);
}


void SCurveEditor::CloseEntryPopupMenu()
{
	if (EntryPopupMenu.IsValid())
	{
		EntryPopupMenu.Pin()->Dismiss();
	}
}

	
int32 SCurveEditor::TimeToFrame(float InTime) const
{
	const float FrameRate = InputSnap.IsSet() ? 1.0f / InputSnap.Get() : 1.f;
	float Frame = InTime * FrameRate;
	return FMath::RoundToInt(Frame);
}


float SCurveEditor::FrameToTime(int32 InFrame) const
{
	const float FrameRate = InputSnap.IsSet() ? 1.0f / InputSnap.Get() : 1.f;
	return InFrame / FrameRate;
}

#undef LOCTEXT_NAMESPACE
