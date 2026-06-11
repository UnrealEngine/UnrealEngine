// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

class FStateMachinePatternsModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FStateMachinePatternsModule::StartupModule()
{
}

void FStateMachinePatternsModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FStateMachinePatternsModule, StateMachinePatterns)
