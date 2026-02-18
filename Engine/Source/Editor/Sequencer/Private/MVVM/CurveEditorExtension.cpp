// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVM/CurveEditorExtension.h"
#include "MVVM/Selection/Selection.h"

#include "FrameNumberDetailsCustomization.h"
#include "Filters/FilterConfigIdentifiers.h"
#include "Filters/SCurveEditorFilterPanel.h"
#include "Filters/ViewModels/Linking/ILinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterFactoryViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/MakeLinkedFilterViewModelArgs.h"
#include "Framework/Docking/TabManager.h"
#include "IPropertyRowGenerator.h"
#include "IStructureDetailsView.h"
#include "MVVM/ViewModels/ViewModelIterators.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/Extensions/IOutlinerExtension.h"
#include "CurveEditorAxis.h"
#include "ICurveEditorExtension.h"
#include "SCurveEditorView.h"
#include "SCurveEditorPanel.h"
#include "SCurveEditorToolProperties.h"
#include "SCurveKeyDetailPanel.h"
#include "SPopoutTabInlineContent.h"
#include "SSequencerTreeFilterStatusBar.h"
#include "STemporarilyFocusedSpinBox.h"
#include "Sequencer.h"
#include "SequencerCommands.h"
#include "Menus/SequencerToolbarUtils.h"
#include "Modification/Resolution/CurveMetaDataIdentifiers.h"
#include "Modification/Resolution/CurveModelLookUpInfo.h"
#include "Modification/Utils/ScopedSelectionChange.h"
#include "Toolkits/IToolkitHost.h"
#include "Tree/SCurveEditorTree.h"
#include "Tree/SCurveEditorTreeFilterStatusBar.h"
#include "Tree/SCurveEditorTreeTextFilter.h"
#include "Widgets/CurveEditor/SSequencerCurveEditor.h"
#include "Widgets/CurveEditor/SequencerCurveEditorTimeSliderController.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "ViewModels/SequencerEditorViewModelImpl.h"
#include "Views/CurveEditor/CurveEditorWidgetOwner.h"

#define LOCTEXT_NAMESPACE "SequencerCurveEditorExtension"

namespace UE
{
namespace Sequencer
{

/** Custom curve editor axis that displays the 'current time' in display rate */
class FSequencerTimeCurveEditorAxis : public FLinearCurveEditorAxis
{
public:

	TWeakPtr<FSequencer> WeakSequencer;
	FSequencerTimeCurveEditorAxis(TWeakPtr<FSequencer> InWeakSequencer)
		: WeakSequencer(InWeakSequencer)
	{
	}

	void GetGridLines(const FCurveEditor& CurveEditor, const SCurveEditorView& View, FCurveEditorViewAxisID AxisID, TArray<double>& OutMajorGridLines, TArray<double>& OutMinorGridLines, ECurveEditorAxisOrientation Axis) const override
	{
		TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();

		if (!Sequencer.IsValid())
		{
			return;
		}

		double ToSeconds = Sequencer->GetFocusedTickResolution().AsInterval();

		double MajorGridStep = 0.0;
		int32  MinorDivisions = 0;


		float Size = 1.0;
		float Min  = 0.0;
		float Max  = 1.0;

		if (Axis == ECurveEditorAxisOrientation::Horizontal)
		{
			FCurveEditorScreenSpaceH AxisSpace = View.GetHorizontalAxisSpace(AxisID);
			Size = AxisSpace.GetPhysicalWidth();
			Min  = AxisSpace.GetInputMin();
			Max  = AxisSpace.GetInputMax();
		}
		else
		{
			FCurveEditorScreenSpaceV AxisSpace = View.GetVerticalAxisSpace(AxisID);
			Size = AxisSpace.GetPhysicalHeight();
			Min = AxisSpace.GetOutputMin();
			Max = AxisSpace.GetOutputMax();
		}

		if (Sequencer.IsValid() && Sequencer->GetGridMetrics(Size, Min, Max, MajorGridStep, MinorDivisions))
		{
			double FirstMajorLine = FMath::FloorToDouble(Min / MajorGridStep) * MajorGridStep;
			double LastMajorLine = FMath::CeilToDouble(Max / MajorGridStep) * MajorGridStep;

			for (double CurrentMajorLine = FirstMajorLine; CurrentMajorLine < LastMajorLine; CurrentMajorLine += MajorGridStep)
			{
				OutMajorGridLines.Add(CurrentMajorLine);

				for (int32 Step = 1; Step < MinorDivisions; ++Step)
				{
					double MinorLine = CurrentMajorLine + Step * MajorGridStep / MinorDivisions;
					OutMinorGridLines.Add(MinorLine);
				}
			}
		}
	}
};

class FSequencerCurveEditor : public FCurveEditor
{
public:
	TWeakPtr<FSequencer> WeakSequencer;
	TSharedPtr<FLinearCurveEditorAxis> FocusedTimeAxis;

	FSequencerCurveEditor(TWeakPtr<FSequencer> InSequencer, TSharedPtr<INumericTypeInterface<double>> InNumericTypeInterface)
		: WeakSequencer(InSequencer)
	{
		FocusedTimeAxis = MakeShared<FSequencerTimeCurveEditorAxis>(InSequencer);
		FocusedTimeAxis->NumericTypeInterface = InNumericTypeInterface;

		InSequencer.Pin()->OnActivateSequence().AddRaw(this, &FSequencerCurveEditor::HandleSequenceActivated);

		AddAxis("FocusedSequenceTime", FocusedTimeAxis);
	}

	~FSequencerCurveEditor()
	{
		if (TSharedPtr< FSequencer> Sequencer = WeakSequencer.Pin())
		{
			Sequencer->OnActivateSequence().RemoveAll(this);
		}
	}

	virtual void GetGridLinesX(TArray<float>& MajorGridLines, TArray<float>& MinorGridLines, TArray<FText>* MajorGridLabels) const override
	{
		TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
		FCurveEditorScreenSpaceH PanelInputSpace = GetPanelInputSpace();

		double MajorGridStep = 0.0;
		int32  MinorDivisions = 0;

		if (Sequencer.IsValid() && Sequencer->GetGridMetrics(PanelInputSpace.GetPhysicalWidth(), PanelInputSpace.GetInputMin(), PanelInputSpace.GetInputMax(), MajorGridStep, MinorDivisions))
		{
			const double FirstMajorLine = FMath::FloorToDouble(PanelInputSpace.GetInputMin() / MajorGridStep) * MajorGridStep;
			const double LastMajorLine = FMath::CeilToDouble(PanelInputSpace.GetInputMax() / MajorGridStep) * MajorGridStep;

			for (double CurrentMajorLine = FirstMajorLine; CurrentMajorLine < LastMajorLine; CurrentMajorLine += MajorGridStep)
			{
				MajorGridLines.Add(PanelInputSpace.SecondsToScreen(CurrentMajorLine));

				for (int32 Step = 1; Step < MinorDivisions; ++Step)
				{
					MinorGridLines.Add(PanelInputSpace.SecondsToScreen(CurrentMajorLine + Step * MajorGridStep / MinorDivisions));
				}
			}
		}
	}
	int32 GetSupportedTangentTypes() override
	{
		return ((int32)ECurveEditorTangentTypes::InterpolationConstant	|
			(int32)ECurveEditorTangentTypes::InterpolationLinear		|
			(int32)ECurveEditorTangentTypes::InterpolationCubicAuto		|
			(int32)ECurveEditorTangentTypes::InterpolationCubicUser		|
			(int32)ECurveEditorTangentTypes::InterpolationCubicBreak	|
			(int32)ECurveEditorTangentTypes::InterpolationCubicWeighted |
			(int32)ECurveEditorTangentTypes::InterpolationCubicSmartAuto);
	}

	void HandleSequenceActivated(FMovieSceneSequenceIDRef NewSequenceID)
	{
		FocusedTimeAxis->NumericTypeInterface = WeakSequencer.Pin()->GetNumericTypeInterface();
	}
};

struct FSequencerCurveEditorBounds : ICurveEditorBounds
{
	FSequencerCurveEditorBounds(TSharedRef<FSequencer> InSequencer)
		: WeakSequencer(InSequencer)
	{
		TRange<double> Bounds = InSequencer->GetViewRange();
		InputMin = Bounds.GetLowerBoundValue();
		InputMax = Bounds.GetUpperBoundValue();
	}

	virtual void GetInputBounds(double& OutMin, double& OutMax) const override
	{
		TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
		if (Sequencer.IsValid())
		{
			const bool bLinkTimeRange = Sequencer->GetSequencerSettings()->GetLinkCurveEditorTimeRange();
			if (bLinkTimeRange)
			{
				TRange<double> Bounds = Sequencer->GetViewRange();
				OutMin = Bounds.GetLowerBoundValue();
				OutMax = Bounds.GetUpperBoundValue();
			}
			else
			{
				// If they don't want to link the time range with Sequencer we return the cached value.
				OutMin = InputMin;
				OutMax = InputMax;
			}
		}
	}

	virtual void SetInputBounds(double InMin, double InMax) override
	{
		TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
		if (Sequencer.IsValid())
		{
			const bool bLinkTimeRange = Sequencer->GetSequencerSettings()->GetLinkCurveEditorTimeRange();
			if (bLinkTimeRange)
			{
				FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();

				if (InMin * TickResolution > TNumericLimits<int32>::Lowest() && InMax * TickResolution < TNumericLimits<int32>::Max())
				{
					Sequencer->SetViewRange(TRange<double>(InMin, InMax), EViewRangeInterpolation::Immediate);
				}
			}

			// We update these even if you are linked to the Sequencer Timeline so that when you turn off the link setting
			// you don't pop to your last values, instead your view stays as is and just stops moving when Sequencer moves.
			InputMin = InMin;
			InputMax = InMax;
		}
	}

	/** The min/max values for the viewing range. Only used if Curve Editor/Sequencer aren't linked ranges. */
	double InputMin, InputMax;
	TWeakPtr<FSequencer> WeakSequencer;
};

class FSequencerCurveEditorToolbarExtender : public ICurveEditorExtension
{
	TWeakPtr<FSequencer> WeakSequencer;
public:

	explicit FSequencerCurveEditorToolbarExtender(TWeakPtr<FSequencer> InWeakSequencer) : WeakSequencer(MoveTemp(InWeakSequencer)) {}
	
	virtual void BindCommands(TSharedRef<FUICommandList> CommandBindings) override {}
	virtual TSharedPtr<FExtender> MakeToolbarExtender(const TSharedRef<FUICommandList>& InCommandList) override
	{
		TSharedRef<FExtender> Extender = MakeShared<FExtender>();
		Extender->AddToolBarExtension("Adjustment", EExtensionHook::After, InCommandList,
			FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& ToolbarBuilder)
			{
				TSharedPtr<FSequencer> SequenerPin = WeakSequencer.Pin();
				
				ToolbarBuilder.BeginSection("Keying");
				ToolbarBuilder.PushCommandList(SequenerPin->GetCommandBindings().ToSharedRef());
				AppendSequencerToolbarEntries(SequenerPin, ToolbarBuilder);
				ToolbarBuilder.PopCommandList();
				ToolbarBuilder.EndSection();
			}));
		return Extender;
	}
};

/** Constructs a FCurveModel by looking up the channel from the owning UMovieSceneSection and ChannelName. */
static TUniquePtr<FCurveModel> ResolveCurveEditorModel(const CurveEditor::FCurveModelLookUpArgs& InArgs, TWeakPtr<FSequencer> OwningSequencer)
{
	const TSharedPtr<ISequencer> SequencerPin = OwningSequencer.Pin();
	if (!SequencerPin)
	{
		return nullptr;
	}
	
	const CurveEditor::FCurveMetaDataIdentifiers* CurveMetadata = InArgs.GetCurveMetaData();
	if (!CurveMetadata)
	{
		return nullptr;
	}

	UMovieSceneSection* OwningSection = Cast<UMovieSceneSection>(CurveMetadata->Owner.Get());
	if (!OwningSection)
	{
		return nullptr;
	}

	const FMovieSceneChannelHandle ChannelHandle = OwningSection->GetChannelProxy().GetChannelByName(CurveMetadata->ChannelName);
	ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>("Sequencer");
	ISequencerChannelInterface* EditorInterface = SequencerModule.FindChannelEditorInterface(ChannelHandle.GetChannelTypeName());
	if (!EditorInterface)
	{
		return nullptr;
	}
	
	const FMovieSceneChannelMetaData* ChannelMetadata = ChannelHandle.GetMetaData();
	FCreateCurveEditorModelParams Params = {
		OwningSection,
		ChannelMetadata->WeakOwningObject.Get(),
		SequencerPin.ToSharedRef()
	};

	return EditorInterface->CreateCurveEditorModel_Raw(ChannelHandle, Params);
}

const FName FCurveEditorExtension::CurveEditorTabName = FName(TEXT("SequencerGraphEditor"));

FCurveEditorExtension::FCurveEditorExtension()
{
	
}

FCurveEditorExtension::~FCurveEditorExtension()
{
	// Prevent crash on shutdown. RequestSyncSelection sets a timer that keeps a FScopedTransaction. 
	// ~FScopedTransaction expects GEditor to be valid, but it is null at shutdown.
	CleanUpPendingSyncSelection();
}

TSharedPtr<ISequencer> FCurveEditorExtension::GetSequencer() const
{
	const TSharedPtr<FSequencerEditorViewModel> OwnerModel = WeakOwnerModel.Pin();
	return OwnerModel.IsValid() ? OwnerModel->GetSequencerImpl() : nullptr;
}

USequencerSettings* FCurveEditorExtension::GetSequencerSettings() const
{
	const TSharedPtr<ISequencer> Sequencer = GetSequencer();
	return Sequencer.IsValid() ? Sequencer->GetSequencerSettings() : nullptr;
}

TSharedPtr<FTabManager> FCurveEditorExtension::GetTabManager() const
{
	const TSharedPtr<ISequencer> Sequencer = GetSequencer();
	const TSharedPtr<IToolkitHost> ToolkitHost = Sequencer.IsValid() ? Sequencer->GetToolkitHost() : nullptr;
	return ToolkitHost.IsValid() ? ToolkitHost->GetTabManager() : nullptr;
}

void FCurveEditorExtension::OnCreated(TSharedRef<FViewModel> InWeakOwner)
{
	ensureMsgf(!WeakOwnerModel.Pin().IsValid(), TEXT("This extension was already created!"));
	WeakOwnerModel = InWeakOwner->CastThisShared<FSequencerEditorViewModel>();
}

void FCurveEditorExtension::CreateCurveEditor(const FTimeSliderArgs& TimeSliderArgs)
{
	const TSharedPtr<FSequencerEditorViewModel> OwnerModel = WeakOwnerModel.Pin();
	if (!ensure(OwnerModel))
	{
		return;
	}

	const TSharedPtr<FSequencer> Sequencer = OwnerModel->GetSequencerImpl();
	if (!ensure(Sequencer))
	{
		return;
	}

	USequencerSettings* const SequencerSettings = Sequencer->GetSequencerSettings();
	if (!ensure(SequencerSettings))
	{
		return;
	}

	// If they've said they want to support the curve editor then they need to provide a toolkit host
	// so that we know where to spawn our tab into.
	const TSharedPtr<IToolkitHost> ToolkitHost = Sequencer->GetToolkitHost();
	if (!ensure(ToolkitHost.IsValid()))
	{
		return;
	}

	const TSharedPtr<FTabManager> TabManager = GetTabManager();
	if (!ensure(TabManager.IsValid()))
	{
		return;
	}

	// Create the curve editor;
	{
		FCurveEditorInitParams CurveEditorInitParams;
		CurveEditorInitParams.AdditionalEditorExtensions = { MakeShared<FSequencerCurveEditorToolbarExtender>(Sequencer.ToWeakPtr()) };
		CurveEditorInitParams.ZoomScalingAttr.BindLambda([SequencerSettings]
		{
			return &SequencerSettings->GetCurveEditorZoomScaling();
		});
		CurveEditorInitParams.ResolveCurveModelDelegate.BindStatic(&ResolveCurveEditorModel, Sequencer.ToWeakPtr());
		
		CurveEditorModel = MakeShared<FSequencerCurveEditor>(Sequencer, TimeSliderArgs.NumericTypeInterface);
		CurveEditorModel->SetBounds(MakeUnique<FSequencerCurveEditorBounds>(Sequencer.ToSharedRef()));
		CurveEditorModel->InitCurveEditor(CurveEditorInitParams);

		CurveEditorModel->InputSnapEnabledAttribute = MakeAttributeLambda([SequencerSettings] { return SequencerSettings->GetIsSnapEnabled(); });
		CurveEditorModel->OnInputSnapEnabledChanged = FOnSetBoolean::CreateLambda([SequencerSettings](bool NewValue) { SequencerSettings->SetIsSnapEnabled(NewValue); });

		CurveEditorModel->OutputSnapEnabledAttribute = MakeAttributeLambda([SequencerSettings] { return SequencerSettings->GetSnapCurveValueToInterval(); });
		CurveEditorModel->OnOutputSnapEnabledChanged = FOnSetBoolean::CreateLambda([SequencerSettings](bool NewValue) { SequencerSettings->SetSnapCurveValueToInterval(NewValue); });

		CurveEditorModel->FixedGridSpacingAttribute = MakeAttributeLambda([SequencerSettings]() -> TOptional<float> { return SequencerSettings->GetGridSpacing(); });
		CurveEditorModel->InputSnapRateAttribute = MakeAttributeSP(Sequencer.Get(), &FSequencer::GetFocusedDisplayRate);

		CurveEditorModel->DefaultKeyAttributes = MakeAttributeLambda([this]() { return GetDefaultKeyAttributes(); });
	}
	
	// We create a custom Time Slider Controller which is just a wrapper around the actual one, but is 
	// aware of our custom bounds logic. Currently the range the bar displays is tied to Sequencer 
	// timeline and not the Bounds, so we need a way of changing it to look at the Bounds but only for 
	// the Curve Editor time slider controller. We want everything else to just pass through though.
	const TSharedRef<ITimeSliderController> CurveEditorTimeSliderController = MakeShared<FSequencerCurveEditorTimeSliderController>(
		TimeSliderArgs, Sequencer, CurveEditorModel.ToSharedRef());
	
	const TSharedPtr<FLinkedFilterFactoryViewModel> FilterFactory = Sequencer->GetViewModelImpl()->GetLinkedFilterViewModelFactoryImpl();
	const TSharedRef<FLinkedFilterViewModel> ViewModelImpl = FilterFactory->MakeFilteringModelImpl(
		FMakeLinkedFilterViewModelArgs(ConfigIds::CurveEditor_InstancedConfigId)
		);
	CurveEditorFilterClient = ViewModelImpl;
	WidgetOwner = MakePimpl<FCurveEditorWidgetOwner>(
		Sequencer.ToSharedRef(), CurveEditorModel.ToSharedRef(), CurveEditorTimeSliderController, ViewModelImpl
		);
	
	// TODO UE-364009: Effectively, this makes FCurveEditorIntegrationExtension bind to FilterBarProxy. In the future, refactor 
	// FCurveEditorIntegrationExtension (non-extension) to be a separate class that FCurveEditorExtension injects the dependencies to.
	OnCurveEditorCreated.Broadcast();
}

void FCurveEditorExtension::OpenCurveEditor()
{
	if (WidgetOwner)
	{
		WidgetOwner->OpenCurveEditor();
	}
}

bool FCurveEditorExtension::IsCurveEditorOpen() const
{
	return WidgetOwner && WidgetOwner->IsCurveEditorOpen();
}

void FCurveEditorExtension::CloseCurveEditor()
{
	if (WidgetOwner)
	{
		WidgetOwner->CloseCurveEditor();
	}
}

TSharedPtr<SCurveEditorTree> FCurveEditorExtension::GetCurveEditorTreeView() const
{
	return WidgetOwner ? WidgetOwner->GetTreeView() : nullptr;
}

FKeyAttributes FCurveEditorExtension::GetDefaultKeyAttributes() const
{
	USequencerSettings* const Settings = GetSequencerSettings();
	check(Settings);

	switch (Settings->GetKeyInterpolation())
	{
	case EMovieSceneKeyInterpolation::User:     return FKeyAttributes().SetInterpMode(RCIM_Cubic).SetTangentMode(RCTM_User);
	case EMovieSceneKeyInterpolation::Break:    return FKeyAttributes().SetInterpMode(RCIM_Cubic).SetTangentMode(RCTM_Break);
	case EMovieSceneKeyInterpolation::Linear:   return FKeyAttributes().SetInterpMode(RCIM_Linear).SetTangentMode(RCTM_Auto);
	case EMovieSceneKeyInterpolation::Constant: return FKeyAttributes().SetInterpMode(RCIM_Constant).SetTangentMode(RCTM_Auto);
	case EMovieSceneKeyInterpolation::Auto:     return FKeyAttributes().SetInterpMode(RCIM_Cubic).SetTangentMode(RCTM_Auto);
	case EMovieSceneKeyInterpolation::SmartAuto:
	default:                                    return FKeyAttributes().SetInterpMode(RCIM_Cubic).SetTangentMode(RCTM_SmartAuto);
	}
}

static bool bSyncSelectionRequested = false;
void FCurveEditorExtension::RequestSyncSelection()
{
	if (bSyncSelectionRequested || !WidgetOwner)
	{
		return;
	}

	bSyncSelectionRequested = true;

	// We schedule selection syncing to the next editor tick because we might want to select items that
	// have just been added to the curve editor tree this tick. If it happened after the Slate update,
	// these items don't yet have a UI widget, and so selecting them doesn't do anything.
	//
	// Note that we capture a weak pointer of our owner model because selection changes can happen
	// right around the time when we want to unload everything (such as when loading a new map in the
	// editor). We don't want to extend the lifetime of our stuff in that case.
	TWeakPtr<FSequencerEditorViewModel> WeakRootViewModel(WeakOwnerModel);

	// Key selection supports undo. If RequestSyncSelection is called as part of an ongoing transaction, record the key selection change for undo.
	const bool bShouldRecord = GUndo != nullptr;
	// The current transaction needs to be extended until next tick...
	TSharedPtr<FScopedTransaction> Transaction = bShouldRecord
		? MakeShared<FScopedTransaction>(FText::GetEmpty(), bShouldRecord).ToSharedPtr() : nullptr;
	// ... at which point we'll diff the changes.
	TSharedPtr<CurveEditor::FScopedSelectionChange> SelectionChange = bShouldRecord
		? MakeShared<CurveEditor::FScopedSelectionChange>(CurveEditorModel).ToSharedPtr() : nullptr;
	
	SyncSelectionHandle = GEditor->GetTimerManager()->SetTimerForNextTick(
	[WeakRootViewModel, Transaction = MoveTemp(Transaction), SelectionChange = MoveTemp(SelectionChange)]() mutable
	{
		bSyncSelectionRequested = false;
	
		TSharedPtr<FSequencerEditorViewModel> RootViewModel = WeakRootViewModel.Pin();
		if (!RootViewModel.IsValid())
		{
			return;
		}
		TSharedPtr<ISequencer> Sequencer = RootViewModel->GetSequencer();
		if (!Sequencer)
		{
			return;
		}

		
		if (FCurveEditorExtension* This = RootViewModel->CastDynamic<FCurveEditorExtension>())
		{
			This->SyncSelectionHandle.Invalidate();
			This->WidgetOwner->SyncSelection();
		}

		// Order matters: this appends a sub-transaction for the selection change...
		SelectionChange.Reset();
		// ... and only then can the parent transaction be closed. 
		Transaction.Reset();
	});
}

void FCurveEditorExtension::CleanUpPendingSyncSelection()
{
	bSyncSelectionRequested = false;
	
	if (GEditor)
	{
		GEditor->GetTimerManager()->ClearTimer(SyncSelectionHandle);
	}
}

} // namespace Sequencer
} // namespace UE

#undef LOCTEXT_NAMESPACE
