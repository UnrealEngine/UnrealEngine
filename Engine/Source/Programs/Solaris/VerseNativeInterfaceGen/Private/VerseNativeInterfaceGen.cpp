// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

#include "VniToolchainInjection.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Toolchain/ModularFeatureManager.h"

class FVerseNativeInterfaceGenModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	uLang::TOptional<uLang::TModularFeatureRegHandle<FVerseNativeInterfaceGenerator>> VniGenerator;
};

void FVerseNativeInterfaceGenModule::StartupModule()
{
	VniGenerator.Emplace();
}

void FVerseNativeInterfaceGenModule::ShutdownModule()
{
	VniGenerator.Reset();
}

IMPLEMENT_MODULE(FVerseNativeInterfaceGenModule, VerseNativeInterfaceGen)
