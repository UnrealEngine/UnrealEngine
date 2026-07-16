// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "InterchangeManager.h"

#include "Logging/LogMacros.h"

#include "EntityPrefabExportHooks.h"
#include "EntityPrefabExportLog.h"
#include "FBX/EntityPrefabFbxWriter.h"

DEFINE_LOG_CATEGORY(LogInterchangePrefabExport);

/**
 * InterchangeSceneGraphExport module.
 *
 * This is the export side of the Verse Scene Graph <-> Interchange integration: it registers an
 * Interchange writer with the manager and routes UEntityPrefab export through a
 * UInterchangeBaseNodeContainer, while exposing a classic UExporter so the standard editor export menus
 * (Asset Actions > Export..., File > Export All / Export Selected) can discover it.
 *
 * The sibling InterchangeSceneGraphImport module (factories, factory nodes, pipeline) will host the
 * import side so the two halves converge into a single Scene Graph Interchange integration.
 */
class FInterchangeSceneGraphExportModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// The Interchange manager needs the engine to exist before it can be queried.
		if (GEngine != nullptr)
		{
			RegisterWriter();
		}
		else
		{
			PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(
				this, &FInterchangeSceneGraphExportModule::RegisterWriter);
		}

		// The UExporter subclass is auto-discovered via the exporter registry (no wiring needed),
		// which covers "Asset Actions > Export...". The level-editor menus need explicit hooks.
		UE::Interchange::Exporter::RegisterExportHooks();
	}

	virtual void ShutdownModule() override
	{
		UE::Interchange::Exporter::UnregisterExportHooks();

		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}
	}

private:
	void RegisterWriter()
	{
		// Registering with the manager is the idiomatic Interchange touch. Our UExporter invokes the
		// writer directly (UInterchangeManager::ExportAsset is an unimplemented stub in this build),
		// but registration keeps the writer discoverable for a future manager-driven export path.
		UInterchangeManager::GetInterchangeManager().RegisterWriter(UEntityPrefabFbxWriter::StaticClass());
	}

	FDelegateHandle PostEngineInitHandle;
};

IMPLEMENT_MODULE(FInterchangeSceneGraphExportModule, InterchangeSceneGraphExport)
