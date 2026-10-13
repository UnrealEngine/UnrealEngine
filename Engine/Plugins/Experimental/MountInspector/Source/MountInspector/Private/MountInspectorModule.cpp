// Copyright Epic Games, Inc. All Rights Reserved.

#include "MountInspectorModule.h"

#include "Modules/ModuleManager.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "MountInspectorCommands.h"
#include "MountInspectorLog.h"
#include "MountInspectorModel.h"

DEFINE_LOG_CATEGORY(LogMountInspector);

FMountInspectorModule& FMountInspectorModule::Get()
{
	return FModuleManager::LoadModuleChecked<FMountInspectorModule>("MountInspector");
}

FMountInspectorModel& GetMountInspectorModel()
{
	return FMountInspectorModule::Get().GetModel();
}

FMountInspectorModule::~FMountInspectorModule() = default;

void FMountInspectorModule::StartupModule()
{
	Model = MakeUnique<FMountInspectorModel>();
	UE::MountInspector::Private::RegisterConsoleCommands();
}

void FMountInspectorModule::ShutdownModule()
{
	UE::MountInspector::Private::UnregisterConsoleCommands();
	Model.Reset();
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

IMPLEMENT_MODULE(FMountInspectorModule, MountInspector)
