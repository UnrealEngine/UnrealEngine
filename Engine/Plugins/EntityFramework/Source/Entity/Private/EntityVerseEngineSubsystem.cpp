// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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