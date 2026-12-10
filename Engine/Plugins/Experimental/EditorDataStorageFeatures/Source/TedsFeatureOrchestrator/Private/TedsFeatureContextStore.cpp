// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsFeatureContextStore.h"

#include "Engine/World.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsFeatureContextStore)

void UTedsFeatureContextStore::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		FCoreUObjectDelegates::GetPostGarbageCollect().AddUObject(this, &UTedsFeatureContextStore::OnPostGarbageCollect);
		FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &UTedsFeatureContextStore::OnObjectsReplaced);
		FWorldDelegates::OnWorldCleanup.AddUObject(this, &UTedsFeatureContextStore::OnWorldCleanup);
	}
}

void UTedsFeatureContextStore::BeginDestroy()
{
	FCoreUObjectDelegates::GetPostGarbageCollect().RemoveAll(this);
	FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
	FWorldDelegates::OnWorldCleanup.RemoveAll(this);

	Super::BeginDestroy();
}

bool UTedsFeatureContextStore::AddContextObject(UObject* InObject)
{
	if (!IsValid(InObject) || ContextObjects.Contains(InObject))
	{
		return false;
	}

	ContextObjects.Add(InObject);
	NotifyContextChanged();
	return true;
}

bool UTedsFeatureContextStore::RemoveContextObject(UObject* InObject)
{
	if (ContextObjects.Remove(InObject) == 0)
	{
		return false;
	}

	NotifyContextChanged();
	return true;
}

TSharedPtr<UE::Editor::DataStorage::FeatureOrchestrator::IContextSignal> UTedsFeatureContextStore::FindContextSignal(UClass* TypeKey) const
{
	if (const TSharedPtr<UE::Editor::DataStorage::FeatureOrchestrator::IContextSignal>* Signal = ContextSignals.Find(TypeKey))
	{
		return *Signal;
	}

	return nullptr;
}

void UTedsFeatureContextStore::AddContextSignal(UClass* TypeKey, const TSharedRef<UE::Editor::DataStorage::FeatureOrchestrator::IContextSignal>& Signal)
{
	// Seed the new signal so it reflects objects that were added before it was requested.
	Signal->OnContextChanged(ContextObjects);
	ContextSignals.Add(TypeKey, Signal);
}

void UTedsFeatureContextStore::NotifyContextChanged()
{
	for (const TPair<UClass*, TSharedPtr<UE::Editor::DataStorage::FeatureOrchestrator::IContextSignal>>& Pair : ContextSignals)
	{
		Pair.Value->OnContextChanged(ContextObjects);
	}
}

void UTedsFeatureContextStore::OnPostGarbageCollect()
{
	// Strong references to explicitly destroyed objects are nulled by GC, or left pointing at garbage if elimination is disabled.
	const int32 NumRemoved = ContextObjects.RemoveAll([](const TObjectPtr<UObject>& Object)
	{
		return !IsValid(Object);
	});

	if (NumRemoved > 0)
	{
		NotifyContextChanged();
	}
}

void UTedsFeatureContextStore::OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap)
{
	bool bChanged = false;
	for (TObjectPtr<UObject>& Object : ContextObjects)
	{
		if (UObject* const* Replacement = ReplacementMap.Find(Object))
		{
			Object = *Replacement;
			bChanged = true;
		}
	}

	if (bChanged)
	{
		ContextObjects.RemoveAll([](const TObjectPtr<UObject>& Object)
		{
			return !IsValid(Object);
		});
		NotifyContextChanged();
	}
}

void UTedsFeatureContextStore::OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	// Holding objects from a world that is being torn down would leak it.
	const int32 NumRemoved = ContextObjects.RemoveAll([World](const TObjectPtr<UObject>& Object)
	{
		return Object == World || (Object && Object->IsIn(World));
	});

	if (NumRemoved > 0)
	{
		NotifyContextChanged();
	}
}
