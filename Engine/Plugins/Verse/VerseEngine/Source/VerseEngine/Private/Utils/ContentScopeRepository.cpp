// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/ContentScopeRepository.h"

#include "Engine/World.h"
#include "UObject/UObjectGlobals.h"
#include "VerseContentScope.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContentScopeRepository)

UContentScopeRepository::UContentScopeRepository() = default;

UContentScopeRepository::UContentScopeRepository(FVTableHelper& Helper)
: Super(Helper)
{

}

UContentScopeRepository::~UContentScopeRepository()
{
}

void UContentScopeRepository::Init()
{
}

void UContentScopeRepository::Shutdown()
{
	Repository.Reset();

#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectsReinstanced.RemoveAll(this);
#endif
}

void UContentScopeRepository::Unregister(const UObject* Object)
{
	if (TSharedRef<verse::FContentScope>* Found = Repository.Find(Object))
	{
		verse::FContentScopeGuard::ScheduleTerminateContentScope(*Found);
		Repository.Remove(Object);
	}
}

void UContentScopeRepository::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UContentScopeRepository* instance = (UContentScopeRepository*)InThis;

	Collector.AddReferencedObjects(instance->Repository);
}

template<>
TContentScopeGuard<UObject> MakeContentScopeGuard<UObject>(UContentScopeRepository* InRepository, const UObject* Owner)
{
	return TContentScopeGuard<UObject>(InRepository, Owner);
}
