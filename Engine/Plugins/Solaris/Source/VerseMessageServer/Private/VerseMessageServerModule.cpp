// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseMessageServerModule.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseMessageServerModule, Log, All);

class FVerseMessageServerModule : public IVerseMessageServerModule
{
public:
	FVerseMessageServerModule() = default;

private:
	//~ Begin IModuleInterface interface
	virtual void StartupModule() override {};
	virtual void ShutdownModule() override {};
	//~ End IModuleInterface interface
};

IMPLEMENT_MODULE(FVerseMessageServerModule, VerseMessageServer);