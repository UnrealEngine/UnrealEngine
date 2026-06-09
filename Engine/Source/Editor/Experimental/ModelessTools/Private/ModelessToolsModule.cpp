// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelessToolsModule.h"

#include "ModelessToolsStyle.h"
#include "Modules/ModuleManager.h"

void FModelessToolsModule::StartupModule()
{
	FModelessToolsStyle::Initialize();
}

void FModelessToolsModule::ShutdownModule()
{
	FModelessToolsStyle::Shutdown();
}

IMPLEMENT_MODULE(FModelessToolsModule, ModelessTools)
