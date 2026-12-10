// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVerseRestrictedModule.h"
#include "Modules/ModuleManager.h"

class FVerseRestrictedModule : public IVerseRestrictedModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FVerseRestrictedModule::StartupModule()
{
}

void FVerseRestrictedModule::ShutdownModule()
{
}

IVerseRestrictedModule& IVerseRestrictedModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseRestrictedModule>(TEXT("VerseRestricted"));
}
	
IMPLEMENT_MODULE(FVerseRestrictedModule, VerseRestricted)
