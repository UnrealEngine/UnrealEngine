// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimMixerEditorModule.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

namespace UE::MovieScene
{
	void FMovieSceneAnimMixerEditorModule::StartupModule()
	{
		
	}

	void FMovieSceneAnimMixerEditorModule::ShutdownModule()
	{
		
	}
}

IMPLEMENT_MODULE(UE::MovieScene::FMovieSceneAnimMixerEditorModule, MovieSceneAnimMixerEditor)