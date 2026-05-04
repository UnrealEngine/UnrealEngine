// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVBaseInteractiveTool.h"

#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"

#include "AssetEditorMode/Tools/PCGAssetEditorInteractiveTool.h"
#include "Contexts/PVToolContext.h"
#include "DataTypes/PVData.h"
#include "Nodes/PVBaseSettings.h"

#include "Engine/World.h"

#include "Tools/EdModeInteractiveToolsContext.h"

void UPVBaseInteractiveTool::Setup()
{
	Super::Setup();

	InteractiveToolsContext = Cast<UEditorInteractiveToolsContext>(GetToolManager()->GetOuter());
	TargetWorld = GetToolManager()->GetWorld();

	// Retrieve NodeSettings from PCG's generic context object
	if (const UPCGNodeToolContext* PcgContext = GetToolManager()->GetContextObjectStore()->FindContext<UPCGNodeToolContext>())
	{
		NodeSettings = Cast<UPVBaseSettings>(PcgContext->NodeSettings);
	}

	// Retrieve vegetation collection from PVE-specific context object
	if (const UPVToolContextObject* PveContext = GetToolManager()->GetContextObjectStore()->FindContext<UPVToolContextObject>())
	{
		if (PveContext->NodeInputData)
		{
			Collection = MakeUnique<FManagedArrayCollection>(PveContext->NodeInputData->GetCollection());
		}
	}

	if (ensureMsgf(TargetWorld, TEXT("Target World should be valid when setting up a PV tool")))
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		Params.bHideFromSceneOutliner = false;
		PreviewActor = TargetWorld->SpawnActor<AActor>(Params);

		USceneComponent* Root = NewObject<USceneComponent>(PreviewActor, TEXT("PVToolPreviewRoot"), RF_Transient);
		Root->RegisterComponent();
		PreviewActor->SetRootComponent(Root);
	}

	if (NodeSettings)
	{
		NodeSettings->OnSettingsChangedDelegate.AddUObject(this, &UPVBaseInteractiveTool::OnLinkedNodeSettingsChanged);
	}
}

void UPVBaseInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (NodeSettings)
	{
		NodeSettings->OnSettingsChangedDelegate.RemoveAll(this);
	}

	if (PreviewActor)
	{
		if (USceneComponent* const RootComponent = PreviewActor->GetRootComponent())
		{
			RootComponent->DestroyComponent();
		}
		PreviewActor->Destroy();
		PreviewActor = nullptr;
	}

	Super::Shutdown(ShutdownType);
}

TObjectPtr<UWorld> UPVBaseInteractiveTool::GetTargetWorld()
{
	return TargetWorld;
}

bool UPVBaseInteractiveTool::HasCollection() const
{
	return Collection.IsValid();
}

const FManagedArrayCollection& UPVBaseInteractiveTool::GetCollection()
{
	check(HasCollection());
	return *Collection.Get();
}

void UPVBaseInteractiveTool::OnLinkedNodeSettingsChanged(UPCGSettings* InPCGSettings, EPCGChangeType InChangeType)
{
	if (InPCGSettings == NodeSettings && InChangeType == EPCGChangeType::Settings)
	{
		OnNodeSettingsUpdated();
	}
}
