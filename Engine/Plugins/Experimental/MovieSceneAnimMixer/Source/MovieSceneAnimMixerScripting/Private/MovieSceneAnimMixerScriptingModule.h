// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Guid.h"
#include "Modules/ModuleManager.h"

class FMovieSceneAnimMixerScriptingModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** Handle for the SequencerScripting custom-channels callback registered in StartupModule. */
	FGuid CustomChannelsHandle;
};
