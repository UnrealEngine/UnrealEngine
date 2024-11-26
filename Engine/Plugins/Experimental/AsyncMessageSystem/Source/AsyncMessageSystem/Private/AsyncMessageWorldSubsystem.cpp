// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageWorldSubsystem.h"

#include "AsyncGameplayMessageSystem.h"
#include "AsyncMessageSystemLogs.h"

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
