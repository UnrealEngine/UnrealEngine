// Copyright Epic Games, Inc. All Rights Reserved.

#include "IEpicGamesEngineRestrictedModule.h"
#include "Modules/ModuleManager.h"
#include "EpicGamesEngineRestrictedAttribHandler.h"
#include "EpicGamesEngineRestrictedLogging.h"

class FEpicGamesEngineRestrictedModule : public IEpicGamesEngineRestrictedModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	FEpicGamesEngineRestrictedAttribHandler AttribHandler;
};

void FEpicGamesEngineRestrictedModule::StartupModule()
{
	EPICGAMESENGINERESTRICTED_LOG(Verbose, TEXT("EpicGamesEngineRestricted: StartupModule"));

	AttribHandler.RegisterHandlerForAttributes();
}

void FEpicGamesEngineRestrictedModule::ShutdownModule()
{
	EPICGAMESENGINERESTRICTED_LOG(Verbose, TEXT("EpicGamesEngineRestricted: ShutdownModule"));
}

IEpicGamesEngineRestrictedModule& IEpicGamesEngineRestrictedModule::Get()
{
	return FModuleManager::GetModuleChecked<IEpicGamesEngineRestrictedModule>(TEXT("EpicGamesEngineRestricted"));
}
	
IMPLEMENT_MODULE(FEpicGamesEngineRestrictedModule, EpicGamesEngineRestricted)
