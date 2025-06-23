// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "GlobalConfigurationDataInternal.h"
#include "Logging/LogMacros.h"
#include "Routers/GlobalConfigurationConfigRouter.h"
#include "Routers/GlobalConfigurationConsoleCommandRouter.h"

DEFINE_LOG_CATEGORY(LogGlobalConfigurationData);

class FGlobalConfigurationDataCoreModule : public IModuleInterface
{
private:
	
	// Just existing is enough for these
	FGlobalConfigurationConfigRouter ConfigRouter;
	FGlobalConfigurationConsoleCommandRouter ConsoleCommandRouter;
};

IMPLEMENT_MODULE(FGlobalConfigurationDataCoreModule, GlobalConfigurationDataCore);
