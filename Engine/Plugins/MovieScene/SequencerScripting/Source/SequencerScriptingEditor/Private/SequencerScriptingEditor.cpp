// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerScriptingEditor.h"
#include "SequencerTools.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "FSequencerScriptingEditorModule"

void FSequencerScriptingEditorModule::StartupModule()
{
	SequencerToolsRegistration.Emplace(USequencerToolsFunctionLibrary::StaticClass());
}

void FSequencerScriptingEditorModule::ShutdownModule()
{
	SequencerToolsRegistration.Reset();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FSequencerScriptingEditorModule, SequencerScriptingEditor)
