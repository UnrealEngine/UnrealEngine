// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerDeviceTools.h"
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
		DeviceToolsetClass = UCaptureManagerDeviceTools::StaticClass();
		UToolsetRegistry::RegisterToolsetClass(IngestToolsetClass);
		UToolsetRegistry::RegisterToolsetClass(InspectionToolsetClass);
		UToolsetRegistry::RegisterToolsetClass(DeviceToolsetClass);
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(IngestToolsetClass);
			UToolsetRegistry::UnregisterToolsetClass(InspectionToolsetClass);
			UToolsetRegistry::UnregisterToolsetClass(DeviceToolsetClass);
		}
	}

private:

	UClass* IngestToolsetClass;
	UClass* InspectionToolsetClass;
	UClass* DeviceToolsetClass;
};

IMPLEMENT_MODULE(FCaptureManagerToolsetModule, CaptureManagerToolset);
