// Copyright Epic Games, Inc. All Rights Reserved.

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
