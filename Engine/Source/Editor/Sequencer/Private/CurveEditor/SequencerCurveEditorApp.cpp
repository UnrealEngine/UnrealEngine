// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerCurveEditorApp.h"

#include "Filters/FilterConfigIdentifiers.h"
#include "Filters/ViewModels/Linking/LinkedFilterFactoryViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/MakeLinkedFilterViewModelArgs.h"
#include "ICurveEditorModule.h"
#include "MVVM/ViewModels/SequencerEditorViewModelImpl.h"
#include "Specializations/SequencerCurveEditor.h"
#include "Specializations/SequencerCurveEditorBounds.h"
#include "Specializations/SequencerCurveEditorToolbarExtender.h"
#include "Specializations/SequencerCurveModelUtils.h"
#include "TimeSliderArgs.h"
#include "MVVM/CurveEditorExtension.h"
#include "Widgets/CurveEditor/SequencerCurveEditorTimeSliderController.h"

namespace UE::Sequencer
{
class FCurveEditorExtension;

namespace CurveEditorDetail
{
static FKeyAttributes GetDefaultKeyAttributes(USequencerSettings* InSettings)
{
	switch (InSettings->GetKeyInterpolation())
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

static TSharedRef<FCurveEditor> MakeCurveEditor(const TSharedRef<FSequencer>& InSequencer, const FTimeSliderArgs& InTimeSliderArgs)
{
	USequencerSettings* const SequencerSettings = InSequencer->GetSequencerSettings();
	check(SequencerSettings);
	
	FCurveEditorInitParams CurveEditorInitParams;
	CurveEditorInitParams.AdditionalEditorExtensions = { MakeShared<FSequencerCurveEditorToolbarExtender>(InSequencer.ToWeakPtr()) };
	CurveEditorInitParams.ZoomScalingAttr.BindLambda([SequencerSettings]
	{
		return &SequencerSettings->GetCurveEditorZoomScaling();
	});
	CurveEditorInitParams.ResolveCurveModelDelegate.BindStatic(&ResolveCurveEditorModel, InSequencer.ToWeakPtr());
		
	const TSharedRef<FSequencerCurveEditor> CurveEditorModel = MakeShared<FSequencerCurveEditor>(InSequencer, InTimeSliderArgs.NumericTypeInterface);
	CurveEditorModel->SetBounds(MakeUnique<FSequencerCurveEditorBounds>(InSequencer));
	CurveEditorModel->InitCurveEditor(CurveEditorInitParams);

	CurveEditorModel->InputSnapEnabledAttribute = MakeAttributeLambda([SequencerSettings] { return SequencerSettings->GetIsSnapEnabled(); });
	CurveEditorModel->OnInputSnapEnabledChanged = FOnSetBoolean::CreateLambda([SequencerSettings](bool NewValue) { SequencerSettings->SetIsSnapEnabled(NewValue); });

	CurveEditorModel->OutputSnapEnabledAttribute = MakeAttributeLambda([SequencerSettings] { return SequencerSettings->GetSnapCurveValueToInterval(); });
	CurveEditorModel->OnOutputSnapEnabledChanged = FOnSetBoolean::CreateLambda([SequencerSettings](bool NewValue) { SequencerSettings->SetSnapCurveValueToInterval(NewValue); });

	CurveEditorModel->FixedGridSpacingAttribute = MakeAttributeLambda([SequencerSettings]() -> TOptional<float> { return SequencerSettings->GetGridSpacing(); });
	CurveEditorModel->InputSnapRateAttribute = MakeAttributeSP(InSequencer, &FSequencer::GetFocusedDisplayRate);

	CurveEditorModel->DefaultKeyAttributes = MakeAttributeLambda([SequencerSettings]() { return GetDefaultKeyAttributes(SequencerSettings); });
	
	return CurveEditorModel;
}

static TSharedRef<FLinkedFilterViewModel> MakeFilteringModel(
	const TSharedRef<FSequencer>& InSequencer, const FTimeSliderArgs& InTimeSliderArgs, const TSharedRef<FCurveEditor>& InCurveEditor
	)
{
	// We create a custom Time Slider Controller which is just a wrapper around the actual one, but is 
	// aware of our custom bounds logic. Currently the range the bar displays is tied to Sequencer 
	// timeline and not the Bounds, so we need a way of changing it to look at the Bounds but only for 
	// the Curve Editor time slider controller. We want everything else to just pass through though.
	const TSharedRef<ITimeSliderController> CurveEditorTimeSliderController = MakeShared<FSequencerCurveEditorTimeSliderController>(
		InTimeSliderArgs, InSequencer, InCurveEditor);
	
	const TSharedPtr<FLinkedFilterFactoryViewModel> FilterFactory = InSequencer->GetViewModelImpl()->GetLinkedFilterViewModelFactoryImpl();
	const TSharedRef<FLinkedFilterViewModel> ViewModelImpl = FilterFactory->MakeFilteringModelImpl(
		FMakeLinkedFilterViewModelArgs(ConfigIds::CurveEditor_InstancedConfigId)
		);
	
	return ViewModelImpl;
}
}

FSequencerCurveEditorApp::FSequencerCurveEditorApp(const TSharedRef<FSequencer>& InSequencer, const FTimeSliderArgs& InTimeSliderArgs)
	: CurveEditor(CurveEditorDetail::MakeCurveEditor(InSequencer, InTimeSliderArgs))
	, LinkedFilteringViewModel(CurveEditorDetail::MakeFilteringModel(InSequencer, InTimeSliderArgs, CurveEditor))
	, CommandBinder(InSequencer, CurveEditor, LinkedFilteringViewModel)
	, SelectionSyncLogic(InSequencer, CurveEditor, LinkedFilteringViewModel)
	, WidgetOwner(
		InSequencer, CurveEditor, 
		MakeShared<FSequencerCurveEditorTimeSliderController>(InTimeSliderArgs, InSequencer, CurveEditor), 
		LinkedFilteringViewModel, SelectionSyncLogic.GetSequencerToCurveEditorSyncer()
		)
{
	SelectionSyncLogic.OnRequestRefreshCurveEditorUI().AddLambda([this]
	{
		WidgetOwner.SyncSelection();
	});
}

FSequencerCurveEditorApp* FSequencerCurveEditorApp::Get(const ISequencer& InSequencer)
{
	const FCurveEditorExtension* CurveEditorExtension = InSequencer.GetViewModel()->CastDynamic<FCurveEditorExtension>();
	return CurveEditorExtension ? CurveEditorExtension->CurveEditorApp.Get() : nullptr;
}
} // namespace UE::Sequencer
