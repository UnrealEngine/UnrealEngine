// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVerseExperimentalModule.h"
#include "Modules/ModuleManager.h"
#include "VerseExperimentalLogging.h"
#include "date_time.h"
#include "VerseTimeSpan.h"

#include "VerseExperimental.VerseExperimental.gen.ipp"

class FVerseExperimentalModule : public IVerseExperimentalModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FVerseExperimentalModule::StartupModule()
{
	VERSEEXPERIMENTAL_LOGF(Verbose, "VerseExperimental: StartupModule");
}

void FVerseExperimentalModule::ShutdownModule()
{
	VERSEEXPERIMENTAL_LOGF(Verbose, "VerseExperimental: ShutdownModule");
}

IVerseExperimentalModule& IVerseExperimentalModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseExperimentalModule>(TEXT("VerseExperimental"));
}
	
IMPLEMENT_MODULE(FVerseExperimentalModule, VerseExperimental)
