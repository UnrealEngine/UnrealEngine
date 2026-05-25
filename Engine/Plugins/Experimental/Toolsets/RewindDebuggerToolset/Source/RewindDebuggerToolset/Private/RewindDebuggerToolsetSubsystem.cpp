// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebuggerToolsetSubsystem.h"

#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "RewindDebuggerToolset.h"
#include "Subsystems/SubsystemCollection.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

static bool bEnableRewindDebuggerToolset = true;

static void OnEnableRewindDebuggerToolsetChanged(IConsoleVariable* Variable)
{
	if (!GEditor)
	{
		return;
	}

	URewindDebuggerToolsetSubsystem* Subsystem = GEditor->GetEditorSubsystem<URewindDebuggerToolsetSubsystem>();
	if (Subsystem)
	{
		Subsystem->SetToolsetEnabled(Variable->GetBool());
	}
}

static FAutoConsoleVariableRef CVarEnableRewindDebuggerToolset(
	TEXT("RewindDebuggerToolset.Enable"),
	bEnableRewindDebuggerToolset,
	TEXT("Enable or disable the RewindDebugger toolset registration. When disabled, RewindDebugger tools will not appear in the MCP tool list."),
	FConsoleVariableDelegate::CreateStatic(&OnEnableRewindDebuggerToolsetChanged),
	ECVF_Default);

void URewindDebuggerToolsetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UToolsetRegistrySubsystem>();
	SetToolsetEnabled(bEnableRewindDebuggerToolset);
}

void URewindDebuggerToolsetSubsystem::Deinitialize()
{
	SetToolsetEnabled(false);
	Super::Deinitialize();
}

void URewindDebuggerToolsetSubsystem::SetToolsetEnabled(bool bEnabled)
{
	if (bEnabled && !bToolsetRegistered)
	{
		UToolsetRegistry::RegisterToolsetClass(URewindDebuggerToolset::StaticClass());
		bToolsetRegistered = true;
	}
	else if (!bEnabled && bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(URewindDebuggerToolset::StaticClass());
		bToolsetRegistered = false;
	}
}
