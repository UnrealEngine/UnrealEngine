// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePersonaMetadataModule.h"
#include "Modules/ModuleManager.h"

void FVersePersonaMetadataModule::StartupModule()
{
	AIDescriptionHandler.RegisterHandlerForAttributes();
}

IMPLEMENT_MODULE(FVersePersonaMetadataModule, VersePersonaMetadata)