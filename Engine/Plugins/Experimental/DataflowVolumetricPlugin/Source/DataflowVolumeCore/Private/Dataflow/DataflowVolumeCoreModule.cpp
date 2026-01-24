// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowVolumeCoreModule.h"

#include "CoreMinimal.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Dataflow/OpenVDB.h"
#include "Dataflow/DataflowVolumeRenderableType.h"

#define LOCTEXT_NAMESPACE "DataflowCore"

void IDataflowVolumeCoreModule::StartupModule()
{
	// Initialize OpenVDB
	openvdb::initialize();

	// Register Volume render type
	UE::Dataflow::Private::RegisterVolumeRenderableTypes();
}


void IDataflowVolumeCoreModule::ShutdownModule()
{}

IMPLEMENT_MODULE(IDataflowVolumeCoreModule, DataflowVolumeCore)

#undef LOCTEXT_NAMESPACE
