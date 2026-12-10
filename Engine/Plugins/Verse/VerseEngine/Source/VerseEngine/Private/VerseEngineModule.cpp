// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	VERSEENGINE_LOGF(Verbose, "VerseEngine: StartupModule");
}

void FVerseEngineModule::ShutdownModule()
{
	VERSEENGINE_LOGF(Verbose, "VerseEngine: ShutdownModule");
}

IVerseEngineModule& IVerseEngineModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseEngineModule>(TEXT("VerseEngine"));
}
	
IMPLEMENT_MODULE(FVerseEngineModule, VerseEngine)
