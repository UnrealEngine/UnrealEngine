// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneMixedControlRigEditorModule.h"

#include "Modules/ModuleManager.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "Systems/MovieSceneAnimMixerSystem.h"
#include "MovieSceneAnimationMixerLayer.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"

namespace UE::MovieScene
{

UObject* FMixedControlRigLayerResolver::ResolveEditingContextToMixerLayer(
	const UMovieSceneEntitySystemLinker* Linker,
	const UObject* EditingContext) const
{
	const UControlRig* ControlRig = Cast<UControlRig>(EditingContext);
	if (!ControlRig || !Linker)
	{
		return nullptr;
	}

	const UMovieSceneAnimMixerSystem* MixerSystem = Linker->FindSystem<UMovieSceneAnimMixerSystem>();
	if (!MixerSystem)
	{
		return nullptr;
	}

	return MixerSystem->FindMixerLayer([ControlRig](UMovieSceneAnimationMixerLayer* Layer) -> bool
	{
		if (!Layer || !Layer->HasChildTrack())
		{
			return false;
		}
		const UMovieSceneControlRigParameterTrack* CRTrack =
			Cast<UMovieSceneControlRigParameterTrack>(Layer->GetChildTrack());
		return CRTrack && CRTrack->GetControlRig() == ControlRig;
	});
}

void FMovieSceneMixedControlRigEditorModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(
		IMovieSceneEditingContextLayerResolver::GetModularFeatureName(),
		&LayerResolver);
}

void FMovieSceneMixedControlRigEditorModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(
		IMovieSceneEditingContextLayerResolver::GetModularFeatureName(),
		&LayerResolver);
}

} // namespace UE::MovieScene

IMPLEMENT_MODULE(UE::MovieScene::FMovieSceneMixedControlRigEditorModule, MovieSceneMixedControlRigEditor)
