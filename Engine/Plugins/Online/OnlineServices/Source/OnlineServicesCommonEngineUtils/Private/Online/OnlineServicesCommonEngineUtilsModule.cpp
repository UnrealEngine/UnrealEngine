// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

class FOnlineServicesCommonEngineUtilsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{

	}

	virtual void ShutdownModule() override
	{

	}
};

IMPLEMENT_MODULE(FOnlineServicesCommonEngineUtilsModule, OnlineServicesCommonEngineUtils);
