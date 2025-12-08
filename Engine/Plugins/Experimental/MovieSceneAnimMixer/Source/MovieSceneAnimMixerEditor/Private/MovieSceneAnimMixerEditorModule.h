// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IAnimGraph_SequencerMixerTargetConnector.h"
#include "Modules/ModuleInterface.h"

namespace UE::MovieScene
{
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
	};
}


