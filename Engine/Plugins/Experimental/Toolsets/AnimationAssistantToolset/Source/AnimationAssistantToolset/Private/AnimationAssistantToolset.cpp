// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimationAssistantToolset.h"

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "SequencerDirectorToolset.h"

#define LOCTEXT_NAMESPACE "FAnimationAssistantToolsetModule"

void FAnimationAssistantToolsetModule::StartupModule()
{
	// Register the module's C++ toolset definitions. The Python toolsets in
	// this plugin register themselves via toolset_registry.Registration in
	// init_unreal.py; C++ UToolsetDefinition subclasses must be registered
	// here so ToolsetRegistry picks them up at runtime.
	UToolsetRegistry::RegisterToolsetClass(USequencerDirectorToolset::StaticClass());
}

void FAnimationAssistantToolsetModule::ShutdownModule()
{
	UToolsetRegistry::UnregisterToolsetClass(USequencerDirectorToolset::StaticClass());
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FAnimationAssistantToolsetModule, AnimationAssistantToolset)