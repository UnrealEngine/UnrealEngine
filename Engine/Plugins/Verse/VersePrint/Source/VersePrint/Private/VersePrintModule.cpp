// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVersePrintModule.h"
#include "Modules/ModuleManager.h"
#include "Templates/NonNullPointer.h"
#include "VerseLogging.h"

class FVersePrintModule : public IVersePrintModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual void Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color) override;
	virtual void Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext) override;

	virtual void RegisterPrintHandler(IVersePrintHandler* PrintHandler) override;
	virtual void UnregisterPrintHandler(IVersePrintHandler* PrintHandler) override;

private: 

	TArray<IVersePrintHandler*> RegisteredPrintHandlers;
};

void FVersePrintModule::StartupModule()
{
	VERSE_LOGF(Verbose, "VersePrint: StartupModule");
}

void FVersePrintModule::ShutdownModule()
{
	VERSE_LOGF(Verbose, "VersePrint: ShutdownModule");
}

void FVersePrintModule::Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color)
{
	for (IVersePrintHandler* PrintHandler : RegisteredPrintHandlers)
	{
		PrintHandler->Print(Message, Duration, Color);
	}
}

void FVersePrintModule::Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext)
{
	for (IVersePrintHandler* PrintHandler : RegisteredPrintHandlers)
	{
		PrintHandler->Print(Message, Duration, Color, WorldContext);
	}
}

void FVersePrintModule::RegisterPrintHandler(IVersePrintHandler* PrintHandler)
{
	RegisteredPrintHandlers.AddUnique(PrintHandler);
}

void FVersePrintModule::UnregisterPrintHandler(IVersePrintHandler* PrintHandler)
{
	RegisteredPrintHandlers.Remove(PrintHandler);
}

IVersePrintModule& IVersePrintModule::Get()
{
	IVersePrintModule* VerseModule;
	UE_AUTORTFM_OPEN{ VerseModule = &FModuleManager::LoadModuleChecked<FVersePrintModule>(TEXT("VersePrint")); };
	return *VerseModule;
}
	
IMPLEMENT_MODULE(FVersePrintModule, VersePrint)
