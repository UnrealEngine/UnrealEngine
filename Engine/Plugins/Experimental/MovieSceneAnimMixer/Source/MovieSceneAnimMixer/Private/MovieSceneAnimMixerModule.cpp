// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimMixerModule.h"

#include "AnimNode_SequencerMixerTarget.h"
#include "MovieSceneAnimMixerSettings.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#if WITH_UNREAL_DEVELOPER_TOOLS
#include "ISettingsModule.h"
#endif

DEFINE_LOG_CATEGORY(LogMovieSceneAnimMixer);

#define LOCTEXT_NAMESPACE "FAnimMixerModule"

namespace UE::MovieScene
{
	FName GSequencerDefaultAnimNextInjectionSite = NAME_None;

	FAutoConsoleVariableRef CVarDefaultAnimNextInjectionSite(
	TEXT("Sequencer.AnimNext.DefaultInjectionSite"),
	GSequencerDefaultAnimNextInjectionSite,
	TEXT("(Default: None) Specifies the default injection site name for Sequencer Anim Next Targets that is used when none is specified on the target itself."),
	ECVF_Default
	);

void FMovieSceneAnimMixerModule::StartupModule()
{
#if WITH_UNREAL_DEVELOPER_TOOLS
	ISettingsModule& SettingsModule = FModuleManager::Get().LoadModuleChecked<ISettingsModule>("Settings");
	
	SettingsModule.RegisterSettings("Plugins", "Animation", "AnimMixer",
		LOCTEXT("RuntimeSettingsName", "Anim Mixer"),
		LOCTEXT("RuntimeSettingsDescription", "Configure project settings relating to the Anim Mixer Plugin"),
		GetMutableDefault<UMovieSceneAnimMixerSettings>()
	);
#endif

	CVarDefaultAnimNextInjectionSite->Set(*GetMutableDefault<UMovieSceneAnimMixerSettings>()->DefaultInjectionSite.ToString(), ECVF_SetByProjectSetting);
	
	IModularFeatures::Get().RegisterModularFeature(IAnimGraphRuntime_SequencerMixerTargetConnector::GetModularFeatureName(), this);
}

void FMovieSceneAnimMixerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(IAnimGraphRuntime_SequencerMixerTargetConnector::GetModularFeatureName(), this);
}

void FMovieSceneAnimMixerModule::ApplySequencerMixedPose(FPoseContext& Output, FName InTargetName) const
{
	FAnimNode_SequencerMixerTarget::ApplySequencerMixedPose(Output, InTargetName);
}

}

IMPLEMENT_MODULE(UE::MovieScene::FMovieSceneAnimMixerModule, MovieSceneAnimMixer)

#undef LOCTEXT_NAMESPACE