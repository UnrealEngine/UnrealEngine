// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ISequencerToolsProvider.h"

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"

static ISequencerToolsProvider* GSequencerToolsProvider = nullptr;

void SetSequencerToolsProvider(ISequencerToolsProvider* InProvider)
{
	GSequencerToolsProvider = InProvider;
}

ISequencerToolsProvider* GetSequencerToolsProvider()
{
	if (!GSequencerToolsProvider && !IsEngineExitRequested())
	{
		// Registers the provider synchronously in FMovieSceneToolsModule::StartupModule; the module is not
		// guaranteed to be resident otherwise (callers used to hard-link it). Null after module shutdown.
		FModuleManager::Get().LoadModule(TEXT("MovieSceneTools"));
	}
	return GSequencerToolsProvider;
}
