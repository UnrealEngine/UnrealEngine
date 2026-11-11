// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerScripting.h"
#include "Modules/ModuleManager.h"
#include "SequencerScriptingAccess.h"

#define LOCTEXT_NAMESPACE "FSequencerScriptingModule"

void FSequencerScriptingModule::StartupModule()
{
}

void FSequencerScriptingModule::ShutdownModule()
{
	UE::SequencerScripting::ShutdownAssetAccessCache();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FSequencerScriptingModule, SequencerScripting)
