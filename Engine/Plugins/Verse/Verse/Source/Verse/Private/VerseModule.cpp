// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseModule.h"
#include "Modules/ModuleManager.h"
#include "VerseDiagnosable.h"
#include "VerseGetSecondsSinceEpoch.h"
#include "VerseLogging.h"

#include "Localization/VerseLocalizationProcessor.h"
#include "Localization/VerseLocalizationTypes.h"

class FVerseModule : public IVerseModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual verse::FLocalizationProcessor& GetLocalizationProcessor() override { return LocalizationProcessor; }

private: 

	verse::FLocalizationProcessor LocalizationProcessor;
};

void FVerseModule::StartupModule()
{
	VERSE_LOG(Verbose, TEXT("Verse: StartupModule"));

	verse::LocalizationTypes::RegisterTypes();
	verse::Verse::InitializeTransactionTime();
	verse::Verse::RegisterDiagnosableObjectPrinter();
}

void FVerseModule::ShutdownModule()
{
	VERSE_LOG(Verbose, TEXT("Verse: ShutdownModule"));

	verse::LocalizationTypes::UnregisterTypes();
	verse::Verse::ShutdownTransactionTime();
	verse::Verse::DeregisterDiagnosableObjectPrinter();
}

IVerseModule& IVerseModule::Get()
{
	IVerseModule* VerseModule;
	UE_AUTORTFM_OPEN{ VerseModule = &FModuleManager::LoadModuleChecked<FVerseModule>(TEXT("Verse")); };
	return *VerseModule;
}
	
IMPLEMENT_MODULE(FVerseModule, Verse)
