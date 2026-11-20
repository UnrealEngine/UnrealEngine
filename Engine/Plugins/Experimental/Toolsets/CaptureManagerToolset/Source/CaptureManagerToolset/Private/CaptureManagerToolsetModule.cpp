// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerInspectionTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FCaptureManagerToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		InspectionToolsetClass = UCaptureManagerInspectionTools::StaticClass();
		UToolsetRegistry::RegisterToolsetClass(InspectionToolsetClass);
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(InspectionToolsetClass);
		}
	}

private:

	UClass* InspectionToolsetClass = nullptr;
};

IMPLEMENT_MODULE(FCaptureManagerToolsetModule, CaptureManagerToolset);
