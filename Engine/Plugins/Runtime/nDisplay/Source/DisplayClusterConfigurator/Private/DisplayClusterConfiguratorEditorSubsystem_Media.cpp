// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterConfiguratorEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

#include "Blueprints/DisplayClusterBlueprint.h"
#include "Components/DisplayClusterICVFXCameraComponent.h"
#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfiguratorLog.h"
#include "DisplayClusterConfiguratorUtils.h"
#include "DisplayClusterRootActor.h"
#include "Views/Details/Media/DisplayClusterConfiguratorMediaTileUtils.h"

#include "Engine/World.h"
#include "CoreGlobals.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "DisplayClusterConfiguratorEditorSubsystem_Media"

namespace UE::DisplayClusterConfigurator::MediaTiles::Private
{
	/**
	 * Re-runs the construction scripts of every stage of the asset placed in a loaded, non-PIE world, inside the open
	 * transaction. Construction force-copies the asset's media settings onto the stage (DisplayClusterRootActorEditor.cpp,
	 * PropagateMediaSettingsFromDefault_Editor), so the stage objects it changes are recorded and replicated.
	 */
	void PropagateMediaToStages(UDisplayClusterBlueprint& Blueprint)
	{
		UClass* GeneratedClass = Blueprint.GeneratedClass;
		UObject* ClassDefaultObject = GeneratedClass ? GeneratedClass->GetDefaultObject(false) : nullptr;
		if (!ClassDefaultObject)
		{
			return;
		}

		TArray<UObject*> Instances;
		ClassDefaultObject->GetArchetypeInstances(Instances);

		for (UObject* Instance : Instances)
		{
			ADisplayClusterRootActor* Stage = Cast<ADisplayClusterRootActor>(Instance);
			if (!IsValid(Stage) || Stage->IsTemplate())
			{
				continue;
			}

			const UWorld* World = Stage->GetWorld();
			if (!World || World->IsPlayInEditor())
			{
				continue;
			}

			// The copy doesn't call Modify(); record the stage's objects it overwrites
			Stage->Modify();
			if (UDisplayClusterConfigurationData* StageConfig = Stage->GetConfigData())
			{
				if (StageConfig->Cluster)
				{
					for (const TPair<FString, TObjectPtr<UDisplayClusterConfigurationClusterNode>>& NodeIt : StageConfig->Cluster->Nodes)
					{
						if (NodeIt.Value)
						{
							NodeIt.Value->Modify();
							for (const TPair<FString, TObjectPtr<UDisplayClusterConfigurationViewport>>& ViewportIt : NodeIt.Value->Viewports)
							{
								if (ViewportIt.Value)
								{
									ViewportIt.Value->Modify();
								}
							}
						}
					}
				}
			}

			TArray<UDisplayClusterICVFXCameraComponent*> StageCameras;
			Stage->GetComponents(StageCameras);
			for (UDisplayClusterICVFXCameraComponent* StageCamera : StageCameras)
			{
				if (StageCamera)
				{
					StageCamera->Modify();
				}
			}

			// ADisplayClusterRootActor's override is protected; call it through AActor's public declaration
			AActor* StageActor = Stage;
			StageActor->RerunConstructionScripts();
		}
	}
}

void UDisplayClusterConfiguratorEditorSubsystem::ConfigureMediaTiles(UDisplayClusterBlueprint* Blueprint, const FDisplayClusterMediaTileSetup& Setup)
{
	using namespace UE::DisplayClusterConfigurator;

	// Validate everything before changing anything
	MediaTiles::FTileLayoutPlan Plan;
	FString Error;
	if (!MediaTiles::PlanTileLayout(Blueprint, Setup, Plan, Error))
	{
		UE::DisplayCluster::Script::RaiseError(FString::Printf(TEXT("ConfigureMediaTiles: %s"), *Error));
		return;
	}

	if (!Blueprint || !Plan.Owner)
	{
		UE::DisplayCluster::Script::RaiseError(TEXT("ConfigureMediaTiles: the target has no media settings"));
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("ConfigureMediaTiles", "Configure Media Tiles"), !GIsTransacting);

	Plan.Owner->Modify();
	MediaTiles::ApplyTileLayout(Plan);

	// Initializes stream addresses/ports, as the dialog's re-initialization request does
	const int32 NumInitialized = MediaTiles::InitializeMediaObjects(Blueprint, Plan.Owner, true);
	UE_LOGF(DisplayClusterConfiguratorLog, Log, "ConfigureMediaTiles: %ls %ls laid out as %dx%d tiles, %d media objects initialized",
		*Blueprint->GetName(), *Setup.TargetName, Plan.Layout.X, Plan.Layout.Y, NumInitialized);

	FDisplayClusterConfiguratorUtils::MarkDisplayClusterBlueprintAsModified(Blueprint, false);
	MediaTiles::Private::PropagateMediaToStages(*Blueprint);
}

int32 UDisplayClusterConfiguratorEditorSubsystem::InitializeMediaObjects(UDisplayClusterBlueprint* Blueprint)
{
	using namespace UE::DisplayClusterConfigurator;

	if (!Blueprint)
	{
		UE::DisplayCluster::Script::RaiseError(TEXT("InitializeMediaObjects: Blueprint is null"));
		return 0;
	}

	if (!MediaTiles::IsMediaAutoInitializationEnabled())
	{
		UE_LOGF(DisplayClusterConfiguratorLog, Log, "InitializeMediaObjects: nDisplay.Media.MediaAutoInitialization is 0, nothing initialized");
		return 0;
	}

	FScopedTransaction Transaction(LOCTEXT("InitializeMediaObjects", "Initialize Media Objects"), !GIsTransacting);

	const int32 NumInitialized = MediaTiles::InitializeMediaObjects(Blueprint);
	if (NumInitialized > 0)
	{
		FDisplayClusterConfiguratorUtils::MarkDisplayClusterBlueprintAsModified(Blueprint, false);
		MediaTiles::Private::PropagateMediaToStages(*Blueprint);
	}

	return NumInitialized;
}

#undef LOCTEXT_NAMESPACE
