// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "VerseReflectionTypesAttribHandler.h"

class FVerseReflectionTypesModule : public IModuleInterface
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** Lives for the module lifetime; ICustomAttributeHandler unregisters itself in its destructor. */
	FVerseReflectionTypesAttribHandler AttribHandler;
};

void FVerseReflectionTypesModule::StartupModule()
{
	AttribHandler.RegisterHandlerForAttributes();
}

void FVerseReflectionTypesModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FVerseReflectionTypesModule, VerseReflectionTypes)
