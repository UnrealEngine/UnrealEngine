// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/ContentScopeRepository.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectGlobals.h"
#include "VerseContentScope.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContentScopeRepository)

static bool bContentScopeRepositoryUseObjectKeys = true;
static FAutoConsoleVariableRef CVarContentScopeRepositoryUseObjectKeys(
	TEXT("Verse.ContentScopeRepository.UseObjectKeys"),
	bContentScopeRepositoryUseObjectKeys,
	TEXT("When true, the repository keys its scopes by FObjectKey, so it does not keep their owners alive, and drops the scopes of collected owners after each garbage collection. ")
	TEXT("When false, it keeps every registered owner alive until it is unregistered."));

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
	if (bContentScopeRepositoryUseObjectKeys)
	{
		FCoreUObjectDelegates::GetPostGarbageCollect().AddUObject(this, &UContentScopeRepository::RemoveScopesOfGCedOwners);
	}
}

void UContentScopeRepository::Shutdown()
{
	FCoreUObjectDelegates::GetPostGarbageCollect().RemoveAll(this);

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

	if (!bContentScopeRepositoryUseObjectKeys)
	{
		for (const TPair<FObjectKey, TSharedRef<verse::FContentScope>>& Entry : CastChecked<UContentScopeRepository>(InThis)->Repository)
		{
			if (TObjectPtr<UObject> Owner = Entry.Key.ResolveObjectPtrEvenIfGarbage())
			{
				Collector.AddReferencedObject(Owner, InThis);
			}
		}
	}
}

void UContentScopeRepository::RemoveScopesOfGCedOwners()
{
	// Remove every entry before terminating any scope: termination runs cleanup handlers, which can call back into the repository.
	TArray<TSharedRef<verse::FContentScope>> OrphanedScopes;
	for (TMap<FObjectKey, TSharedRef<verse::FContentScope>>::TIterator It = Repository.CreateIterator(); It; ++It)
	{
		if (It.Key().ResolveObjectPtrEvenIfGarbage() == nullptr)
		{
			OrphanedScopes.Add(It.Value());
			It.RemoveCurrent();
		}
	}

	for (TSharedRef<verse::FContentScope>& OrphanedScope : OrphanedScopes)
	{
		verse::FContentScopeGuard::ScheduleTerminateContentScope(MoveTemp(OrphanedScope));
	}
}

template<>
TContentScopeGuard<UObject> MakeContentScopeGuard<UObject>(UContentScopeRepository* InRepository, const UObject* Owner)
{
	return TContentScopeGuard<UObject>(InRepository, Owner);
}
