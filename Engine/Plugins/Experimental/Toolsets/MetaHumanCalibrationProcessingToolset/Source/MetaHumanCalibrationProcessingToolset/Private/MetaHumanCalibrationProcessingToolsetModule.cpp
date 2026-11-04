// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationTools.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FMetaHumanCalibrationProcessingToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		ToolsetClass = UMetaHumanCalibrationTools::StaticClass();
		UToolsetRegistry::RegisterToolsetClass(ToolsetClass);
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(ToolsetClass);
		}
	}

private:

	UClass* ToolsetClass = nullptr;
};

IMPLEMENT_MODULE(FMetaHumanCalibrationProcessingToolsetModule, MetaHumanCalibrationProcessingToolset);
