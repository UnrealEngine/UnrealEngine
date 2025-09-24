// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/PCGInteractiveTool.h"

#include "PCGComponent.h"
#include "PCGEditorModule.h"
#include "EditorMode/PCGEdModeHelpers.h"
#include "EditorMode/PCGEdModeSettings.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGInteractiveTool)

#define LOCTEXT_NAMESPACE "PCGInteractiveTool"

void UPCGInteractiveTool::Setup()
{
	using namespace PCG::EditorMode;
	// `GetSettingsClass` must be overridden with a valid settings class for this tool.
	if (const UClass* SettingsClass = GetSettingsClass())
	{
		ToolSettings = NewObject<UPCGInteractiveToolSettings>(this, SettingsClass, SettingsClass->GetDefaultObjectName());
	}

	// Validate the classes were generated.
	check(ToolSettings)

	ToolSettings->RestoreProperties(this);
	AddToolPropertySource(ToolSettings);

	// Do some housecleaning checks. Must be defined prior. Can define in the `PostBuildTool` override.
	check(!GetToolInfo().ToolDisplayName.IsEmpty())
	check(!GetToolInfo().ToolDisplayMessage.IsEmpty())
	check(GetToolInfo().ToolIcon)

	WorkingActor = Actor::SpawnWorking(GetContextualWorld());
	check(WorkingActor.IsValid());
	
	WorkingComponent = PCGComponent::CreateWorking(WorkingActor.Get());

	// @todo_pcg: Maybe a helper to validate the graph?
	if (!ToolSettings->TargetGraph)
	{
		NotifyError(LOCTEXT("InvalidGraph", "Invalid or non-existent graph. Shutting down."));
		GetToolManager()->ShutdownAfterError();
		return;
	}

	check(WorkingComponent.IsValid());
	WorkingComponent->SetGraph(ToolSettings->TargetGraph);
	
	// We set the graph instance of the tool settings so that we can display its parameters
	ToolSettings->GraphInstance = WorkingComponent->GetGraphInstance();
	
	Super::Setup();
}

void UPCGInteractiveTool::Shutdown(const EToolShutdownType ShutdownType)
{
	Super::Shutdown(ShutdownType);

	// Save the updates to the tool settings
	ToolSettings->SaveProperties(this);

	RemoveToolPropertySource(ToolSettings);
}

void UPCGInteractiveTool::OnTick(const float DeltaTime)
{
	GraphRefreshTimer -= DeltaTime;
	if (GraphRefreshTimer < 0.f)
	{
		OnRefresh();
	}
}

void UPCGInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if(PropertySet->IsA<UPCGInteractiveToolSettings>() && Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGInteractiveToolSettings, TargetGraph))
	{
		UPCGInteractiveToolSettings* Settings = Cast<UPCGInteractiveToolSettings>(PropertySet);
		WorkingComponent->SetGraph(Settings->TargetGraph);
	}
}

void UPCGInteractiveTool::OnRefresh()
{
	if (WorkingComponent.IsValid() && !WorkingComponent->IsCleaningUp() && !WorkingComponent->IsGenerating())
	{
		WorkingComponent->GenerateLocal(true);
	}

	// Reset the refresh timer
	GraphRefreshTimer = GetDefault<UPCGEditorModeSettings>()->GraphRefreshRate;
}

void UPCGInteractiveTool::SetTargetActor(AActor* InTargetActor)
{
	if (ToolSettings)
	{
		ToolSettings->TargetActor = InTargetActor;
	}
}

TWeakObjectPtr<AActor> UPCGInteractiveTool::GetTargetActor() const
{
	return ToolSettings ? ToolSettings->TargetActor : nullptr;
}

UWorld* UPCGInteractiveTool::GetContextualWorld() const
{
	return GetToolManager()->GetContextQueriesAPI()->GetCurrentEditingWorld();
}

UWorld* UPCGInteractiveTool::GetContextualWorldChecked() const
{
	UWorld* World = GetContextualWorld();
	check(World);
	return World;
}

void UPCGInteractiveTool::ApplyTool() const
{
	ApplyToolInternal();
}

void UPCGInteractiveTool::SetWarning(const FText& Warning) const
{
	WarningMessage = Warning;
	OnToolWarningChanged.Broadcast(WarningMessage);
}

void UPCGInteractiveTool::ClearWarning() const
{
	WarningMessage = FText::GetEmpty();
	OnToolWarningChanged.Broadcast(WarningMessage);
}

void UPCGInteractiveTool::NotifyError(const FText& ErrorMessage) const
{
	SetWarning(ErrorMessage);

	if (GetDefault<UPCGEditorModeSettings>()->bShowEditorToastOnToolErrors)
	{
		PCG::EditorMode::DispatchEditorNotification(ErrorMessage);
	}

	UE_LOG(LogPCGEditor, Error, TEXT("[%sTool]: %s"), *GetToolInfo().ToolDisplayName.ToString(), *ErrorMessage.ToString());
}

#undef LOCTEXT_NAMESPACE
