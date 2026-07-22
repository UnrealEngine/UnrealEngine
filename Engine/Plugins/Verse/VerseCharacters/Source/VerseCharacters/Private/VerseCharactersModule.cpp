// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseCharactersModule.h"
#include "Modules/ModuleManager.h"

class FVerseCharactersModule : public IVerseCharactersModule
{
public:
	virtual void StartupModule() override {}
	virtual void ShutdownModule() override {}
};

IVerseCharactersModule& IVerseCharactersModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseCharactersModule>(TEXT("VerseCharacters"));
}

IMPLEMENT_MODULE(FVerseCharactersModule, VerseCharacters)