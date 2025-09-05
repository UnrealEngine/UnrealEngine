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
	if (!InParams.GraphInterface)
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

void UPCGEditorSubsystem::OnPCGSourceGenerationDone(IPCGGraphExecutionSource* InExecutionSource, EPCGGenerationStatus InStatus)
{
	IPCGBaseSubsystem::OnPCGSourceGenerationDone(InExecutionSource, InStatus);

	UPCGEditorDefaultExecutionSource* EditorExecutionSource = Cast<UPCGEditorDefaultExecutionSource>(InExecutionSource);
	if (EditorExecutionSource && ExecutionSources.Remove(EditorExecutionSource) != 0)
	{
		if (IPCGEditorModule* PCGEditorModule = IPCGEditorModule::Get())
		{
			PCGEditorModule->ClearExecutionMetadata(EditorExecutionSource);
		}

		// Make sure our execution sources get GCed
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
}

void UPCGEditorSubsystem::GenerateGraph(const FPCGEditorDefaultExecutionSourceParams& InParams)
{
	TStrongObjectPtr<UPCGEditorDefaultExecutionSource> ExecutionSource(CreateEditorExecutionSource(InParams));
	if (ExecutionSource.IsValid())
	{
		ExecutionSources.Add(ExecutionSource.Get());
		ExecutionSource->Generate();
	}
}

#endif // WITH_EDITOR
