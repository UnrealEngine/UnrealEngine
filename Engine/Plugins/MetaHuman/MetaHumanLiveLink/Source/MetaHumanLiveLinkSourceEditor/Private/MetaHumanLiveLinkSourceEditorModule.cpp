// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"



class FMetaHumanLiveLinkSourceEditorModule
	: public IModuleInterface
{
public:

	//~ IModuleInterface interface
	virtual void StartupModule() override
	{
	}

	virtual void ShutdownModule() override
	{
	}
};

IMPLEMENT_MODULE(FMetaHumanLiveLinkSourceEditorModule, MetaHumanLiveLinkSourceEditor)
