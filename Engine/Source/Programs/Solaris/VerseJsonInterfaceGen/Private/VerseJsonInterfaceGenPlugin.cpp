// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "uLang/Common/Misc/Optional.h"
#include "uLang/Toolchain/ModularFeatureManager.h"
#include "VerseJsonInterfaceGenInjection.h"

class FVerseJsonInterfaceGenModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	uLang::TOptional<uLang::TModularFeatureRegHandle<FVerseJsonInterfaceGenInjection>> Injection;
};

void FVerseJsonInterfaceGenModule::StartupModule()
{
	Injection.Emplace();
}

void FVerseJsonInterfaceGenModule::ShutdownModule()
{
	Injection.Reset();
}

IMPLEMENT_MODULE(FVerseJsonInterfaceGenModule, VerseJsonInterfaceGen)
