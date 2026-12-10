// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	VERSE_LOGF(Verbose, "Verse: StartupModule");

	verse::LocalizationTypes::RegisterTypes();
	verse::Verse::InitializeTransactionTime();
	verse::Verse::RegisterDiagnosableObjectPrinter();
}

void FVerseModule::ShutdownModule()
{
	VERSE_LOGF(Verbose, "Verse: ShutdownModule");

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
