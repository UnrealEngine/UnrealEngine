// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerIngestTools.h"
#include "CaptureManagerInspectionTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FCaptureManagerToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		IngestToolsetClass = UCaptureManagerIngestTools::StaticClass();
		InspectionToolsetClass = UCaptureManagerInspectionTools::StaticClass();
		UToolsetRegistry::RegisterToolsetClass(IngestToolsetClass);
		UToolsetRegistry::RegisterToolsetClass(InspectionToolsetClass);
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(IngestToolsetClass);
			UToolsetRegistry::UnregisterToolsetClass(InspectionToolsetClass);
		}
	}

private:

	UClass* IngestToolsetClass;
	UClass* InspectionToolsetClass;
};

IMPLEMENT_MODULE(FCaptureManagerToolsetModule, CaptureManagerToolset);
