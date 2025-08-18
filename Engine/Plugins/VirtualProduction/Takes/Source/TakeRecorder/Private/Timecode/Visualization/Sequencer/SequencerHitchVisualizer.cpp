// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR
#include "SequencerHitchVisualizer.h"

#include "HitchVisualizationViewModel.h"
#include "ISequencerModule.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MovieScene.h"
#include "TakeRecorderCommands.h"
#include "Timecode/Visualization/HitchViewOptionUtils.h"

namespace UE::TakeRecorder
{
namespace Private
{
static void UnmapInjectedCommands(const TArray<TWeakPtr<ISequencer>>& InCustomizedSequencers)
{
	if (!FTakeRecorderCommands::IsRegistered())
	{
		return;	
	}
	for (const TWeakPtr<ISequencer>& WeakSequencer : InCustomizedSequencers)
	{
		const TSharedPtr<ISequencer> SequencerPin = WeakSequencer.Pin();
		if (!SequencerPin)
		{
			continue;
		}
		
		SequencerPin->GetCommandBindings()->UnmapAction(FTakeRecorderCommands::Get().ClearRecordingIntegrityData);
	}
}
}
	
FSequencerHitchVisualizer::FSequencerHitchVisualizer()
	: ViewOptionsExtender(TakeRecorder::ExtendSequencerViewOptionsWithHitchVisualization())
{
	ISequencerModule& SequencerModule = FModuleManager::Get().LoadModuleChecked<ISequencerModule>("Sequencer");
	OnSequencerCreatedHandle = SequencerModule.RegisterOnSequencerCreated(
		FOnSequencerCreated::FDelegate::CreateRaw(this, &FSequencerHitchVisualizer::OnSequencerCreated)
		);
	SequencerModule.GetViewMenuExtensibilityManager()->AddExtender(ViewOptionsExtender);
}

FSequencerHitchVisualizer::~FSequencerHitchVisualizer()
{
	if (ISequencerModule* SequencerModule = FModuleManager::Get().GetModulePtr<ISequencerModule>("Sequencer"))
	{
		SequencerModule->UnregisterOnSequencerCreated(OnSequencerCreatedHandle);
		SequencerModule->GetViewMenuExtensibilityManager()->RemoveExtender(ViewOptionsExtender);

		Private::UnmapInjectedCommands(CustomizedSequencers);
	}
}

void FSequencerHitchVisualizer::OnSequencerCreated(TSharedRef<ISequencer> InSequencer)
{
	using namespace UE::Sequencer;

	TOptional<FTimecodeHitchData> AnalyzedData = AnalyseHitches(*InSequencer);
	if (!AnalyzedData)
	{
		return;
	}

	// To avoid implementing an undo command for undoing clearing the take data, we'll only draw the UI when the decorator is present.
	const TAttribute<bool> CanPaint = TAttribute<bool>::CreateLambda([WeakSequencer = InSequencer.ToWeakPtr()]
	{
		const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
		return Sequencer && HasHitchData(*Sequencer);
	});
	const TSharedRef<FHitchVisualizationViewModel> Model = MakeShared<FHitchVisualizationViewModel>(InSequencer, *AnalyzedData, CanPaint);
	InSequencer->GetViewModel()->GetEditorPanels().AddChild(Model);
	CustomizedSequencers.Add(InSequencer);

	InSequencer->GetCommandBindings()->MapAction(
		FTakeRecorderCommands::Get().ClearRecordingIntegrityData,
		FExecuteAction::CreateStatic(&TakeRecorder::Execute_ClearRecordingIntegrityData, InSequencer.ToWeakPtr()),
		FCanExecuteAction::CreateStatic(&TakeRecorder::CanExecute_ClearRecordingIntegrityData, InSequencer.ToWeakPtr())
		);
}
}

#endif