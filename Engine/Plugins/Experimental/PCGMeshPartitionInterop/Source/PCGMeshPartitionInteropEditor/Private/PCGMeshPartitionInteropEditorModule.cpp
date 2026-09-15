// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMeshPartitionInteropEditorModule.h"

#include "PCGMeshPartitionInteropEditorSettings.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Visualizations/PCGMeshTerrainSectionDataVisualization.h"

#include "PCGDataVisualizationRegistry.h"
#include "PCGEditorModule.h"
#include "PCGModule.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "ChangeTracking/PCGEditorToolTracker.h"

#include "MeshTerrainMode.h"
#include "ModelingToolsEditorMode.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FPCGMegaMeshInteropEditorModule, PCGMeshPartitionInteropEditor);

DEFINE_LOG_CATEGORY(LogPCGMegaMeshInteropEditor);

void FPCGMegaMeshInteropEditorModule::StartupModule()
{
	RegisterPinColors();
	RegisterDataVisualizations();
	RegisterEditorToolTracking();
}

void FPCGMegaMeshInteropEditorModule::ShutdownModule()
{
	UnregisterEditorToolTracking();
	UnregisterDataVisualizations();
	UnregisterPinColors();
}

void FPCGMegaMeshInteropEditorModule::RegisterPinColors()
{
	FPCGDataTypeRegistry& Registry = FPCGModule::GetMutableDataTypeRegistry();
	Registry.RegisterPinColorFunction(UE::MeshPartition::FPCGDataTypeInfoMeshTerrainSection::AsId(), [](const FPCGDataTypeIdentifier&)
	{
		return GetDefault<UPCGMeshPartitionInteropEditorSettings>()->MeshTerrainSectionDataPinColor;
	});
}

void FPCGMegaMeshInteropEditorModule::UnregisterPinColors()
{
	FPCGDataTypeRegistry& Registry = FPCGModule::GetMutableDataTypeRegistry();
	Registry.UnregisterPinColorFunction(UE::MeshPartition::FPCGDataTypeInfoMeshTerrainSection::AsId());
}

void FPCGMegaMeshInteropEditorModule::RegisterDataVisualizations()
{
	FPCGDataVisualizationRegistry& DataVisRegistry = FPCGModule::GetMutablePCGDataVisualizationRegistry();
	DataVisRegistry.RegisterPCGDataVisualization(UE::MeshPartition::UPCGMeshTerrainSectionData::StaticClass(), MakeUnique<const FPCGMeshTerrainSectionDataVisualization>());
}

void FPCGMegaMeshInteropEditorModule::UnregisterDataVisualizations()
{
	// UnregisterPCGDataVisualization takes a TSubclassOf, which has no operator==, so TMap::Remove compares
	// keys through the implicit operator UClass*() -> operator*() -> Class->IsChildOf(). At
	// UnloadModulesAtShutdown the UObject graph has already been purged, so that dereferences freed
	// memory. Skip the unregistration entirely in that case; the map is about to go away anyway.
	if (FPCGModule::IsPCGModuleLoaded() && UObjectInitialized() && !IsEngineExitRequested())
	{
		FPCGDataVisualizationRegistry& DataVisRegistry = FPCGModule::GetMutablePCGDataVisualizationRegistry();
		DataVisRegistry.UnregisterPCGDataVisualization(UE::MeshPartition::UPCGMeshTerrainSectionData::StaticClass());
	}
}

void FPCGMegaMeshInteropEditorModule::RegisterEditorToolTracking()
{
	FPCGEditorToolTracker& ToolTracker = FPCGEditorModule::GetMutableEditorToolTracker();

	ToolTracker.RegisterMode(UE::MeshTerrain::UMeshTerrainMode::EM_MeshTerrainEditorModeId);
	ToolTracker.RegisterMode(UModelingToolsEditorMode::EM_ModelingToolsEditorModeId);
}

void FPCGMegaMeshInteropEditorModule::UnregisterEditorToolTracking()
{
	FPCGEditorToolTracker& ToolTracker = FPCGEditorModule::GetMutableEditorToolTracker();

	ToolTracker.UnregisterMode(UE::MeshTerrain::UMeshTerrainMode::EM_MeshTerrainEditorModeId);
	ToolTracker.UnregisterMode(UModelingToolsEditorMode::EM_ModelingToolsEditorModeId);
}
