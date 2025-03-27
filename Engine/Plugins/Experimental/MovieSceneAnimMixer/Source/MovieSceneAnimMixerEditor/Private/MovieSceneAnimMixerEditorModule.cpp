// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimMixerEditorModule.h"

#include "ISequencerModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "MovieSceneAnimationMixerTrackEditor.h"

namespace UE::MovieScene
{
	FLazyName SequencerModuleName("Sequencer");

	void FMovieSceneAnimMixerEditorModule::StartupModule()
	{
		using namespace UE::Sequencer;

		ISequencerModule& SequencerModule = FModuleManager::Get().LoadModuleChecked<ISequencerModule>(SequencerModuleName.Resolve());
		AnimationTrackEditorHandle = SequencerModule.RegisterTrackEditor(FOnCreateTrackEditor::CreateStatic( &FAnimationMixerTrackEditor::CreateTrackEditor));
	}

	void FMovieSceneAnimMixerEditorModule::ShutdownModule()
	{
		if (ISequencerModule* SequencerModule = FModuleManager::Get().GetModulePtr<ISequencerModule>(SequencerModuleName.Resolve()))
		{
			SequencerModule->UnregisterTrackModel(AnimationTrackEditorHandle);
		}
	}
}

IMPLEMENT_MODULE(UE::MovieScene::FMovieSceneAnimMixerEditorModule, MovieSceneAnimMixerEditor)