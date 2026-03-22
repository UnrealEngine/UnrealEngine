// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorSubsystem.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "SlateInspectorObserverManager.h"
#include "SlateInspectorToolset.h"
#include "Subsystems/SubsystemCollection.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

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

	if (FSlateApplication::IsInitialized())
	{
		PostTickDelegateHandle = FSlateApplication::Get().OnPostTick().AddUObject(this, &USlateInspectorSubsystem::OnSlatePostTick);
	}

	// Create a shallow default root observer (depth 0: window names only).
	// Use Observe() on specific windows or panels to drill deeper.
	RootObserverIdentifier = FSlateInspectorObserverManager::Get().AddObserver(nullptr, 0);
}

void USlateInspectorSubsystem::Deinitialize()
{
	if (!RootObserverIdentifier.IsEmpty())
	{
		FSlateInspectorObserverManager::Get().RemoveObserver(RootObserverIdentifier);
		RootObserverIdentifier.Empty();
	}

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPostTick().Remove(PostTickDelegateHandle);
	}

	SetToolsetEnabled(false);
	Super::Deinitialize();
}

void USlateInspectorSubsystem::OnSlatePostTick(float DeltaTime)
{
	FSlateInspectorObserverManager::Get().Tick(DeltaTime);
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
