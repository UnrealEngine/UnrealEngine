// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerIngestBlueprintModule.h"
#include "CaptureManagerIngestBlueprintLibrary.h"
#include "CaptureManagerIngestDispatcher.h"

#include "Modules/ModuleManager.h"

void FCaptureManagerIngestBlueprintModule::StartupModule()
{
	Dispatcher = MakeUnique<UE::CaptureManager::FCaptureManagerIngestDispatcher>();
	ToolsetRegistration.Emplace(UCaptureManagerIngestBlueprintLibrary::StaticClass());
}

void FCaptureManagerIngestBlueprintModule::ShutdownModule()
{
	ToolsetRegistration.Reset();

	if (Dispatcher)
	{
		Dispatcher->Shutdown();
	}
	Dispatcher.Reset();
}

UE::CaptureManager::FCaptureManagerIngestDispatcher& FCaptureManagerIngestBlueprintModule::GetDispatcher()
{
	return *Dispatcher;
}

IMPLEMENT_MODULE(FCaptureManagerIngestBlueprintModule, CaptureManagerIngestBlueprint)
