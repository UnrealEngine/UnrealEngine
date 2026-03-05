// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVBaseInteractiveTool.h"

#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"

#include "Contexts/PVToolContext.h"

#include "Engine/World.h"

#include "Tools/EdModeInteractiveToolsContext.h"

class UContextObjectStore;

void UPVBaseInteractiveTool::Setup()
{
	Super::Setup();

	InteractiveToolsContext = Cast<UEditorInteractiveToolsContext>(GetToolManager()->GetOuter());

	if (ensureMsgf(TargetWorld, TEXT("Target World should be set before calling tool setup")))
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		Params.bHideFromSceneOutliner = false;
		PreviewActor = TargetWorld->SpawnActor<AActor>(Params);

		USceneComponent* Root = NewObject<USceneComponent>(PreviewActor, TEXT("PVToolPreviewRoot"), RF_Transient);
		Root->RegisterComponent();
		PreviewActor->SetRootComponent(Root);
	}

	NodeSettings->OnSettingsChangedDelegate.AddUObject(this, &UPVBaseInteractiveTool::OnLinkedNodeSettingsChanged);
}

void UPVBaseInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	NodeSettings->OnSettingsChangedDelegate.RemoveAll(this);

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

void UPVBaseInteractiveTool::SetTargetWorld(TObjectPtr<UWorld> InWorld)
{
	check(InWorld);
	TargetWorld = InWorld;
}

TObjectPtr<UWorld> UPVBaseInteractiveTool::GetTargetWorld()
{
	return TargetWorld;
}

void UPVBaseInteractiveTool::SetCollection(const FManagedArrayCollection& InCollection)
{
	Collection = MakeUnique<FManagedArrayCollection>(InCollection);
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

bool UPVToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return ToolClass != nullptr;
}

UInteractiveTool* UPVToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	checkf(ToolClass, TEXT("Tool class should be set for PV Tool Builder"));
	UPVBaseInteractiveTool* const Tool = NewObject<UPVBaseInteractiveTool>(SceneState.ToolManager, ToolClass);

	Tool->SetTargetWorld(SceneState.World);
	if (const TObjectPtr<UContextObjectStore> Store = SceneState.ToolManager->GetContextObjectStore())
	{
		if (const UPVToolContextObject* const ToolContext = Store->FindContext<UPVToolContextObject>())
		{
			Tool->NodeSettings = ToolContext->NodeSettings;
			if (ToolContext->NodeInputData)
			{
				Tool->SetCollection(ToolContext->NodeInputData->GetCollection());
			}
		}
	}

	return Tool;
}
