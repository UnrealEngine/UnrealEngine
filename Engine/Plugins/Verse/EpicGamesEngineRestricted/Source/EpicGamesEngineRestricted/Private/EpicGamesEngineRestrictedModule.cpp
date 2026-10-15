// Copyright Epic Games, Inc. All Rights Reserved.

#include "IEpicGamesEngineRestrictedModule.h"
#include "Modules/ModuleManager.h"
#include "EpicGamesEngineRestrictedAttribHandler.h"
#include "EpicGamesEngineRestrictedLogging.h"

class AUTORTFM_DISABLE FEpicGamesEngineRestrictedModule : public IEpicGamesEngineRestrictedModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	FEpicGamesEngineRestrictedAttribHandler AttribHandler;
};

void FEpicGamesEngineRestrictedModule::StartupModule()
{
	EPICGAMESENGINERESTRICTED_LOGF(Verbose, "EpicGamesEngineRestricted: StartupModule");

	AttribHandler.RegisterHandlerForAttributes();
}

void FEpicGamesEngineRestrictedModule::ShutdownModule()
{
	EPICGAMESENGINERESTRICTED_LOGF(Verbose, "EpicGamesEngineRestricted: ShutdownModule");
}

IEpicGamesEngineRestrictedModule& IEpicGamesEngineRestrictedModule::Get()
{
	return FModuleManager::GetModuleChecked<IEpicGamesEngineRestrictedModule>(TEXT("EpicGamesEngineRestricted"));
}
	
IMPLEMENT_MODULE(FEpicGamesEngineRestrictedModule, EpicGamesEngineRestricted)
