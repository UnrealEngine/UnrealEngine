// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformEditorModule.h"

#include "Editor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "TransformedWaveformViewFactory.h"
#include "WaveformEditorCommands.h"
#include "WaveformEditorInstantiator.h"
#include "WaveformEditorLog.h"

DEFINE_LOG_CATEGORY(LogWaveformEditor);


void FWaveformEditorModule::StartupModule()
{
	FWaveformEditorCommands::Register();
	FTransformedWaveformViewFactory::Create();

	WaveformEditorInstantiator = MakeShared<FWaveformEditorInstantiator>();
	RegisterContentBrowserExtensions(WaveformEditorInstantiator.Get());
	WaveformEditorInstantiator->RegisterAsSoundwaveEditor();

	FEditorDelegates::OnEditorBoot.AddLambda([this](double)
		{
			bIsLevelLoaded = false;
		});

	FWorldDelegates::OnWorldTickEnd.AddLambda([this](UWorld*, ELevelTick LevelTick, float)
		{
			// Once Tick Type is LEVELTICK_ViewportsOnly we know the level and viewports are fully loaded, we can now open the waveform editor
			if (LevelTick == ELevelTick::LEVELTICK_ViewportsOnly)
			{
				bIsLevelLoaded = true;
				FWorldDelegates::OnWorldTickEnd.RemoveAll(this);
			}
		});

}

void FWaveformEditorModule::ShutdownModule()
{
	FWaveformEditorCommands::Unregister();

	FEditorDelegates::OnEditorBoot.RemoveAll(this);
	FWorldDelegates::OnWorldTickEnd.RemoveAll(this);
}

void FWaveformEditorModule::RegisterContentBrowserExtensions(IWaveformEditorInstantiator* Instantiator)
{
	WaveformEditorInstantiator->ExtendContentBrowserSelectionMenu();
}

IMPLEMENT_MODULE(FWaveformEditorModule, WaveformEditor);
