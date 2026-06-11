// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseEngineModule.h"
#include "Modules/ModuleManager.h"
#include "VerseEngineLogging.h"

class FVerseEngineModule : public IVerseEngineModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FVerseEngineModule::StartupModule()
{
	VERSEENGINE_LOG(Verbose, TEXT("VerseEngine: StartupModule"));
}

void FVerseEngineModule::ShutdownModule()
{
	VERSEENGINE_LOG(Verbose, TEXT("VerseEngine: ShutdownModule"));
}

IVerseEngineModule& IVerseEngineModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseEngineModule>(TEXT("VerseEngine"));
}
	
IMPLEMENT_MODULE(FVerseEngineModule, VerseEngine)
