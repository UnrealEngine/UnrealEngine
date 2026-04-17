// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IAnimGraph_SequencerMixerTargetConnector.h"
#include "IMovieSceneRootMotionOffsetProvider.h"
#include "Modules/ModuleInterface.h"
#include "MovieSceneAnimMixerEditor/MovieSceneAnimationMaskDecorationEditor.h"

class FAutomaticTargetMenuProvider;
class FAnimInstanceTargetMenuProvider;
class FAnimBlueprintTargetMenuProvider;
class FAnimNextInjectionTargetMenuProvider;
class FAnimBusTargetMenuProvider;
class FAnimBusSectionMenuProvider;
class FMaskDecorationMenuProvider;
class FLayerWeightDecorationMenuProvider;

namespace UE::Sequencer
{
	class FRootMotionTargetDecorationEditor;
	class FRootMotionSettingsDecorationEditor;
	class FLayerWeightDecorationEditor;
}

namespace UE::MovieScene
{
	class FAnimMixerRootMotionOffsetProvider : public IMovieSceneRootMotionOffsetProvider
	{
	public:
		virtual FTransform GetRootMotionOffset(const UMovieSceneEntitySystemLinker* Linker, UObject* AnimatedObject) const override;
		virtual FTransform GetRootMotionOffset(const UMovieSceneEntitySystemLinker* Linker, UObject* AnimatedObject, const UObject* EditingContext) const override;
	};

	class FMovieSceneAnimMixerEditorModule : public IModuleInterface, public IAnimGraph_SequencerMixerTargetConnector
	{
	public:

		// IModuleInterface interface
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;

		virtual void GetSequencerMixerTargetRequiredExtensions(TArray<TSubclassOf<UAnimBlueprintExtension>>& OutExtensions) const override;

	private:
		FDelegateHandle AnimationTrackEditorHandle;
		FDelegateHandle AnimationMixerTrackModelHandle;

		// Target menu providers
		TUniquePtr<FAutomaticTargetMenuProvider> AutomaticTargetMenuProvider;
		TUniquePtr<FAnimInstanceTargetMenuProvider> AnimInstanceTargetMenuProvider;
		TUniquePtr<FAnimBlueprintTargetMenuProvider> AnimBlueprintTargetMenuProvider;
		TUniquePtr<FAnimNextInjectionTargetMenuProvider> AnimNextInjectionTargetMenuProvider;
		TUniquePtr<FAnimBusTargetMenuProvider> BusTargetMenuProvider;

		// Bus section menu provider
		TUniquePtr<FAnimBusSectionMenuProvider> BusSectionMenuProvider;

		// Decoration editors
		TUniquePtr<UE::Sequencer::FRootMotionTargetDecorationEditor> RootMotionTargetDecorationEditor;
		TUniquePtr<UE::Sequencer::FRootMotionSettingsDecorationEditor> RootMotionSettingsDecorationEditor;
		TUniquePtr<Sequencer::FMovieSceneAnimationMaskDecorationEditor> AnimMaskingDecorationEditor;
		TUniquePtr<UE::Sequencer::FLayerWeightDecorationEditor> LayerWeightDecorationEditor;
		TUniquePtr<ISequencerDecorationEditor> MirroringDecorationEditor;

		// Decoration menu providers
		TUniquePtr<FMaskDecorationMenuProvider> MaskDecorationMenuProvider;
		TUniquePtr<FLayerWeightDecorationMenuProvider> LayerWeightDecorationMenuProvider;
		FAnimMixerRootMotionOffsetProvider AnimMixerRootMotionProvider;
	};
}


