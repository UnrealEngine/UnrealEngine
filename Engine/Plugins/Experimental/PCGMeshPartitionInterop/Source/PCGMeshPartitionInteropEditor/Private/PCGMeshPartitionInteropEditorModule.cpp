// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGMeshPartitionInteropEditorModule.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "PCGMeshPartitionInteropEditorSettings.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Data/PCGTexturePatchChannelData.h"
#include "MeshPartition.h"
#include "MeshPartitionCompiledSection.h"
#include "Modifiers/MeshPartitionPCGModifierExecutionSource.h"
#include "Visualizations/PCGMeshTerrainSectionDataVisualization.h"

#include "PCGDataVisualizationRegistry.h"
#include "PCGEditorModule.h"
#include "PCGGraphExecutionRegistry.h"
#include "PCGModule.h"
#include "ChangeTracking/PCGEditorToolTracker.h"
#include "Data/Registry/PCGDataTypeRegistry.h"

#include "EngineShowFlags.h"
#include "MeshTerrainMode.h"
#include "ModelingToolsEditorMode.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "Engine/World.h"
#include "UObject/UObjectHash.h" // GetObjectsOfClass

IMPLEMENT_MODULE(FPCGMegaMeshInteropEditorModule, PCGMeshPartitionInteropEditor);

DEFINE_LOG_CATEGORY(LogPCGMegaMeshInteropEditor);

namespace PCGMeshPartitionInteropEditorModule
{
	/** Exposes modifier execution sources to the PCG editor debug tree. */
	class FModifierExecutionSourceProvider : public IPCGGraphExecutionSourceProvider
	{
	public:
		virtual TArray<FPCGGraphExecutionSourceDescriptor> GatherExecutionSources() const override
		{
			TArray<UObject*> Objects;
			GetObjectsOfClass(UE::MeshPartition::UPCGModifierExecutionSource::StaticClass(), Objects, /*bIncludeDerivedClasses=*/true);

			TArray<FPCGGraphExecutionSourceDescriptor> ExecutionSources;
			ExecutionSources.Reserve(Objects.Num());

			for (UObject* Object : Objects)
			{
				if (!IsValid(Object) || Object->IsTemplate())
				{
					continue;
				}

				// Only show modifiers placed in editor worlds (skip PIE copies, previews, etc.).
				const UWorld* World = Object->GetWorld();
				if (!World || World->WorldType != EWorldType::Editor)
				{
					continue;
				}

				UE::MeshPartition::UPCGModifierExecutionSource* ExecutionSource = CastChecked<UE::MeshPartition::UPCGModifierExecutionSource>(Object);
				if (ExecutionSource->GetExecutionState().GetGraph())
				{
					ExecutionSources.Add({ ExecutionSource, /*bShowInDebugger=*/true });
				}
			}

			return ExecutionSources;
		}
	};
}

void FPCGMegaMeshInteropEditorModule::StartupModule()
{
	RegisterPinColors();
	RegisterDataVisualizations();
	RegisterEditorToolTracking();
	RegisterModifierExecutionSourceProvider();
	RegisterTerrainClass();

	// Register onto the PreExit, because we need the class to be still valid to remove them from the mapping
	FCoreDelegates::OnPreExit.AddRaw(this, &FPCGMegaMeshInteropEditorModule::PreExit);
}

void FPCGMegaMeshInteropEditorModule::ShutdownModule()
{
	// Make sure to do the cleanup in PreExit if the module is shutdown while the engine still runs (like in the UnitTests for example)
	if (!IsEngineExitRequested())
	{
		PreExit();
	}

	FCoreDelegates::OnPreExit.RemoveAll(this);
}

void FPCGMegaMeshInteropEditorModule::PreExit()
{
	UnregisterTerrainClass();
	UnregisterModifierExecutionSourceProvider();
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
	Registry.RegisterPinColorFunction(UE::MeshPartition::FPCGDataTypeInfoTexturePatchChannel::AsId(), [](const FPCGDataTypeIdentifier&)
	{
		return GetDefault<UPCGMeshPartitionInteropEditorSettings>()->TexturePatchChannelDataPinColor;
	});
}

void FPCGMegaMeshInteropEditorModule::UnregisterPinColors()
{
	FPCGDataTypeRegistry& Registry = FPCGModule::GetMutableDataTypeRegistry();
	Registry.UnregisterPinColorFunction(UE::MeshPartition::FPCGDataTypeInfoMeshTerrainSection::AsId());
	Registry.UnregisterPinColorFunction(UE::MeshPartition::FPCGDataTypeInfoTexturePatchChannel::AsId());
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

void FPCGMegaMeshInteropEditorModule::RegisterModifierExecutionSourceProvider()
{
	ModifierExecutionSourceProviderHandle = FPCGModule::GetGraphExecutionRegistry().RegisterExecutionSourceProvider(
		MakeShared<PCGMeshPartitionInteropEditorModule::FModifierExecutionSourceProvider>());
}

void FPCGMegaMeshInteropEditorModule::UnregisterModifierExecutionSourceProvider()
{
	if (ModifierExecutionSourceProviderHandle != INDEX_NONE && FPCGModule::IsPCGModuleLoaded())
	{
		FPCGModule::GetGraphExecutionRegistry().UnregisterExecutionSourceProvider(ModifierExecutionSourceProviderHandle);
	}

	ModifierExecutionSourceProviderHandle = INDEX_NONE;
}

void FPCGMegaMeshInteropEditorModule::RegisterTerrainClass()
{
	FPCGChangeTrackingRegistry& TrackingRegistry = FPCGModule::GetMutableChangeTrackingRegistry();

	// Mesh terrain is hidden by the Landscape show flag.
	TrackingRegistry.RegisterTerrainClass(UE::MeshPartition::AMeshPartition::StaticClass(), FPrimitiveShowFlags::IndexOf(FPrimitiveShowFlags::EIndex::Landscape));
	TrackingRegistry.RegisterTerrainClass(UE::MeshPartition::ACompiledSection::StaticClass(), FPrimitiveShowFlags::IndexOf(FPrimitiveShowFlags::EIndex::Landscape));
}

void FPCGMegaMeshInteropEditorModule::UnregisterTerrainClass()
{
	if (FPCGModule::IsPCGModuleLoaded())
	{
		FPCGChangeTrackingRegistry& TrackingRegistry = FPCGModule::GetMutableChangeTrackingRegistry();
		TrackingRegistry.UnregisterTerrainClass(UE::MeshPartition::AMeshPartition::StaticClass());
		TrackingRegistry.UnregisterTerrainClass(UE::MeshPartition::ACompiledSection::StaticClass());
	}
}

void FPCGMegaMeshInteropEditorModule::UnregisterEditorToolTracking()
{
	FPCGEditorToolTracker& ToolTracker = FPCGEditorModule::GetMutableEditorToolTracker();

	ToolTracker.UnregisterMode(UE::MeshTerrain::UMeshTerrainMode::EM_MeshTerrainEditorModeId);
	ToolTracker.UnregisterMode(UModelingToolsEditorMode::EM_ModelingToolsEditorModeId);
}
