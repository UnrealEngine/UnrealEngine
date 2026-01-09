// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneMixedControlRigModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "IMovieSceneModule.h"
#include "MovieSceneMirroringDecoration.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"

DEFINE_LOG_CATEGORY(LogMovieSceneMixedControlRig);

#define LOCTEXT_NAMESPACE "FMixedControlRigModule"

namespace UE::MovieScene
{

void FMovieSceneMixedControlRigModule::StartupModule()
{
	IMovieSceneModule::Get().RegisterCompatibleDecoration(
		UMovieSceneControlRigParameterTrack::StaticClass(),
		UMovieSceneMirroringDecoration::StaticClass());
}

void FMovieSceneMixedControlRigModule::ShutdownModule()
{
	if (IMovieSceneModule::IsAvailable())
	{
		IMovieSceneModule::Get().UnregisterCompatibleDecoration(
			UMovieSceneControlRigParameterTrack::StaticClass(),
			UMovieSceneMirroringDecoration::StaticClass());
	}
}

}

IMPLEMENT_MODULE(UE::MovieScene::FMovieSceneMixedControlRigModule, MovieSceneMixedControlRig)

#undef LOCTEXT_NAMESPACE