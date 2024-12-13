// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageWorldSubsystem.h"
#include "AsyncGameplayMessageSystem.h"
#include "AsyncMessageSystemLogs.h"
#include "HAL/IConsoleManager.h"

static bool bAsyncMessageEnableWorldSubsystem = true;
FAutoConsoleVariableRef CVar_AsyncMessageEnableWorldSubsystem(
	TEXT("AsyncMessage.EnableWorldSubsystem"), bAsyncMessageEnableWorldSubsystem,
	TEXT("When set to true, create an async message world subsystem."),
	ECVF_Default);

static bool bAsyncMessageEnableWorldSubsystemForEditor = false;
FAutoConsoleVariableRef CVar_AsyncMessageEnableWorldSubsystemForEditor(
	TEXT("AsyncMessage.EnableWorldSubsystemForEditor"), bAsyncMessageEnableWorldSubsystemForEditor,
	TEXT("When set to true, create an async message world subsystem for editor worlds as well as gameplay ones."),
	ECVF_Default);

void UAsyncMessageWorldSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UAsyncMessageWorldSubsystem* ThisPtr = CastChecked<UAsyncMessageWorldSubsystem>(InThis);
	
	if (ThisPtr->MessageSystem.IsValid())
	{
		ThisPtr->MessageSystem->AddReferencedObjects(InThis, Collector);
	}
}

bool UAsyncMessageWorldSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!bAsyncMessageEnableWorldSubsystem)
	{
		return false;
	}

	UWorld* World = Cast<UWorld>(Outer);
	if (!bAsyncMessageEnableWorldSubsystemForEditor && World->WorldType == EWorldType::Editor)
	{
		return false;
	}

	// Fall back to default behavior for editor, game, and pie worlds
	return Super::ShouldCreateSubsystem(Outer);
}

void UAsyncMessageWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	InitMessageSystem();
}

void UAsyncMessageWorldSubsystem::Deinitialize()
{
	Super::Deinitialize();

	ShutdownMessageSystem();
}

void UAsyncMessageWorldSubsystem::InitMessageSystem()
{
	check(!MessageSystem.IsValid());
	
	UE_LOG(LogAsyncMessageSystem, Verbose, TEXT("[%hs] Init world message system for world '%s'"), __func__, *GetNameSafe(GetWorld()));

	MessageSystem = FAsyncMessageSystemBase::CreateMessageSystem<FAsyncGameplayMessageSystem>(GetWorld());
}

void UAsyncMessageWorldSubsystem::ShutdownMessageSystem()
{
	if (ensure(MessageSystem.IsValid()))
	{
		UE_LOG(LogAsyncMessageSystem, Verbose, TEXT("[%hs] Shutdown world message system for world '%s'"), __func__, *GetNameSafe(GetWorld()));
		
		MessageSystem->Shutdown();
		
		MessageSystem.Reset();		
	}
	
	OnShutdownMessageSystem.Broadcast();
}
