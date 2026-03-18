// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorSubsystem.h"

#include "Editor.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "SlateInspectorToolset.h"
#include "Subsystems/SubsystemCollection.h"

static bool bEnableSlateInspector = true;

static void OnEnableSlateInspectorChanged(IConsoleVariable* Variable)
{
	if (GEditor == nullptr)
	{
		return;
	}
	
	if (USlateInspectorSubsystem* Subsystem = GEditor->GetEditorSubsystem<USlateInspectorSubsystem>())
	{
		Subsystem->SetToolsetEnabled(Variable->GetBool());
	}
}

static FAutoConsoleVariableRef CVarEnableSlateInspector(
	TEXT("SlateInspectorToolset.Enable"),
	bEnableSlateInspector,
	TEXT("Enable or disable the SlateInspector toolset registration. When disabled, SlateInspector tools will not appear in the MCP tool list."),
	FConsoleVariableDelegate::CreateStatic(&OnEnableSlateInspectorChanged),
	ECVF_Default);

void USlateInspectorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	SetToolsetEnabled(bEnableSlateInspector);
}

void USlateInspectorSubsystem::Deinitialize()
{
	SetToolsetEnabled(false);
	Super::Deinitialize();
}

void USlateInspectorSubsystem::SetToolsetEnabled(bool bEnabled)
{
	if (bEnabled && !bToolsetRegistered)
	{
		UToolsetRegistry::RegisterToolsetClass(USlateInspectorToolset::StaticClass());
		bToolsetRegistered = true;
	}
	else if (!bEnabled && bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(USlateInspectorToolset::StaticClass());
		bToolsetRegistered = false;
	}
}
