// Copyright Epic Games, Inc. All Rights Reserved.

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
	VERSEEXPERIMENTAL_LOG(Verbose, TEXT("VerseExperimental: StartupModule"));
}

void FVerseExperimentalModule::ShutdownModule()
{
	VERSEEXPERIMENTAL_LOG(Verbose, TEXT("VerseExperimental: ShutdownModule"));
}

IVerseExperimentalModule& IVerseExperimentalModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseExperimentalModule>(TEXT("VerseExperimental"));
}
	
IMPLEMENT_MODULE(FVerseExperimentalModule, VerseExperimental)
