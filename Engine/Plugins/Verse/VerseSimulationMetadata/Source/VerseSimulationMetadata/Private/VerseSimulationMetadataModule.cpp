// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "VerseSimulationAttribHandler.h"

struct FVerseSimulationMetadataModule : public IModuleInterface
{
	/** IModuleInterface implementation */
	virtual void StartupModule() override;

private:
	FVerseSimulationAttribHandler AttribHandler;
};

void FVerseSimulationMetadataModule::StartupModule()
{
	AttribHandler.RegisterHandlerForAttributes();
}

IMPLEMENT_MODULE(FVerseSimulationMetadataModule, VerseSimulationMetadata)
