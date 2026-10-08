// Copyright Epic Games, Inc. All Rights Reserved.

#include "MountInspectorModule.h"

#include "Modules/ModuleManager.h"
#include "MountInspectorCommands.h"
#include "MountInspectorLog.h"
#include "MountInspectorModel.h"

DEFINE_LOG_CATEGORY(LogMountInspector);

FMountInspectorModule& FMountInspectorModule::Get()
{
	return FModuleManager::LoadModuleChecked<FMountInspectorModule>("MountInspector");
}

FMountInspectorModule::~FMountInspectorModule() = default;

void FMountInspectorModule::StartupModule()
{
#if UE_WITH_IODISPATCHER_DEBUG_INFO
	Model = MakeUnique<FMountInspectorModel>();
	UE::MountInspector::Private::RegisterConsoleCommands();
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
}

void FMountInspectorModule::ShutdownModule()
{
#if UE_WITH_IODISPATCHER_DEBUG_INFO
	UE::MountInspector::Private::UnregisterConsoleCommands();
	Model.Reset();
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
}

IMPLEMENT_MODULE(FMountInspectorModule, MountInspector)
