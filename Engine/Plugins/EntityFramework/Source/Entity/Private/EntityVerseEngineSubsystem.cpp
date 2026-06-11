// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityVerseEngineSubsystem.h"
#include "Engine/Engine.h"
#include "Utils/ContentScopeRepository.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityVerseEngineSubsystem)

void UEntityVerseEngineSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	ContentScopeRepository = NewObject<UContentScopeRepository>(this);
	ContentScopeRepository->Init();
}

void UEntityVerseEngineSubsystem::Deinitialize()
{
	ContentScopeRepository->Shutdown();
	ContentScopeRepository = nullptr;

	Super::Deinitialize();
}

TNotNull<UEntityVerseEngineSubsystem*> UEntityVerseEngineSubsystem::Get()
{
	return GEngine->GetEngineSubsystem<UEntityVerseEngineSubsystem>();
}

void UEntityVerseEngineSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UEntityVerseEngineSubsystem* Instance = (UEntityVerseEngineSubsystem*)InThis;

	Collector.AddReferencedObject(Instance->ContentScopeRepository);
}