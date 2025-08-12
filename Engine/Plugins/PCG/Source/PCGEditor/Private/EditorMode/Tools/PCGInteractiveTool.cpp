// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/PCGInteractiveTool.h"

#include "PCGComponent.h"
#include "PCGEditorModule.h"
#include "EditorMode/PCGEdModeHelpers.h"
#include "EditorMode/PCGEdModeSettings.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGInteractiveTool)

void UPCGInteractiveTool::Setup()
{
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
