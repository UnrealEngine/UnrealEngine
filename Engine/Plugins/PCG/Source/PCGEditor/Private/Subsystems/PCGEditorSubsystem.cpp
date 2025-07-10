// Copyright Epic Games, Inc. All Rights Reserved.

#include "Subsystems/PCGEditorSubsystem.h"

#include "Editor/IPCGEditorModule.h"
#include "Editor/PCGEditorDefaultExecutionSource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEditorSubsystem)

#if WITH_EDITOR

void UPCGEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	IPCGBaseSubsystem::InitializeBaseSubsystem();
}

void UPCGEditorSubsystem::Deinitialize()
{
	IPCGBaseSubsystem::DeinitializeBaseSubsystem();
	Super::Deinitialize();
}

UPCGEditorDefaultExecutionSource* UPCGEditorSubsystem::CreateEditorExecutionSource(const FPCGEditorDefaultExecutionSourceParams& InParams)
{
	if (!InParams.Graph)
	{
		return nullptr;
	}

	UPCGEditorDefaultExecutionSource* NewSource = NewObject<UPCGEditorDefaultExecutionSource>(this);
	NewSource->Initialize(InParams);
	return NewSource;
}

void UPCGEditorSubsystem::Tick(float DeltaTime)
{
	IPCGBaseSubsystem::Tick();
}

ETickableTickType UPCGEditorSubsystem::GetTickableTickType() const
{ 
	return ETickableTickType::Always; 
}

TStatId UPCGEditorSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FPCGEditorSubsystemTickFunction, STATGROUP_Tickables);
}

void UPCGEditorSubsystem::NotifyGraphChanged(UPCGGraph* InGraph, EPCGChangeType ChangeType)
{
	if (IPCGEditorModule* PCGEditorModule = IPCGEditorModule::Get())
	{
		PCGEditorModule->NotifyGraphChanged(InGraph, ChangeType);
	}

	IPCGBaseSubsystem::NotifyGraphChanged(InGraph, ChangeType);
}

#endif // WITH_EDITOR
