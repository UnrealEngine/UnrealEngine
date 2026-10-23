// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Modules/ModuleInterface.h"
#include "ToolsetCore/ToolsetRegistration.h"

namespace UE::MovieScene
{

class FMovieScenePoseSearchTracksEditorModule : public IModuleInterface
{
	// IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	FDelegateHandle StitchAnimationTrackCreateEditorHandle;
	TOptional<UE::Toolset::FToolsetRegistration> StitchMixerToolsetRegistration;
};

}
