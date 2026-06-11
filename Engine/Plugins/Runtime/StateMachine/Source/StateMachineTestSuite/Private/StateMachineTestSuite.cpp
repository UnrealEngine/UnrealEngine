// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

class FStateMachineTestSuite : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FStateMachineTestSuite::StartupModule()
{
}

void FStateMachineTestSuite::ShutdownModule()
{
}

IMPLEMENT_MODULE(FStateMachineTestSuite, StateMachineTestSuite)
