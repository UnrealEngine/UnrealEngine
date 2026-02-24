// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/PCGSourceDataContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSourceDataContainer)

#define LOCTEXT_NAMESPACE "PCGSourceDataContainer"

FPCGSourceDataStorageKey::FPCGSourceDataStorageKey(const FName InLabel, const uint64 InHash) : Label(InLabel), Hash(InHash) {}

FPCGSourceDataContainer::FPCGSourceDataContainer(const FPCGSourceDataContainer& Other)
{
	bAutoDirty.Store(Other.bAutoDirty.Load());
	DirtyGeneration = Other.DirtyGeneration;
	DataStorage = Other.DataStorage;
}

FPCGSourceDataContainer::FPCGSourceDataContainer(FPCGSourceDataContainer&& Other)
{
	DataStorage = MoveTemp(Other.DataStorage);
	DirtyGeneration = Other.DirtyGeneration;
	bAutoDirty.Store(Other.bAutoDirty.Load());
	Other.DirtyGeneration = 0;
	Other.bAutoDirty.Store(false);
}

FPCGSourceDataContainer& FPCGSourceDataContainer::operator=(FPCGSourceDataContainer&& Other)
{
	if (this != &Other)
	{
		DataStorage = MoveTemp(Other.DataStorage);
		DirtyGeneration = Other.DirtyGeneration;
		bAutoDirty.Store(Other.bAutoDirty.Load());
		Other.DirtyGeneration = 0;
		Other.bAutoDirty.Store(false);
	}
	return *this;
}

FPCGSourceDataContainer& FPCGSourceDataContainer::operator=(const FPCGSourceDataContainer& Other)
{
	if (this != &Other)
	{
		bAutoDirty.Store(Other.bAutoDirty.Load());
		DirtyGeneration = Other.DirtyGeneration;
		DataStorage = Other.DataStorage;
	}

	return *this;
}

#if WITH_EDITOR
bool FPCGSourceDataContainer::Remove(const FPCGSourceDataStorageKey& DataKey)
{
	PCG::TUniqueScopeLock Lock(DataStorageLock);

	const int32 NumRemovedItems = DataStorage.Remove(DataKey);
	const bool bWasRemoved = NumRemovedItems > 0;

	if (bWasRemoved && bAutoDirty)
	{
		++DirtyGeneration;
	}

	return bWasRemoved;
}

void FPCGSourceDataContainer::MarkDirty()
{
	PCG::TUniqueScopeLock Lock(DataStorageLock);
	++DirtyGeneration;
}

void FPCGSourceDataContainer::SetShouldAutoDirty(const bool bShouldAutoDirty)
{
	PCG::TUniqueScopeLock Lock(DataStorageLock);
	bAutoDirty = bShouldAutoDirty;
}

void FPCGSourceDataContainer::Empty()
{
	DataStorage.Empty();
	DirtyGeneration = 0;
}
#endif // WITH_EDITOR

uint32 FPCGSourceDataContainer::GetDirtyGeneration() const
{
#if WITH_EDITOR
	PCG::TSharedScopeLock Lock(DataStorageLock);
#endif // WITH_EDITOR
	return DirtyGeneration;
}

int32 FPCGSourceDataContainer::Num() const
{
	return DataStorage.Num();
}

bool FPCGSourceDataContainer::IsEmpty() const
{
	return DataStorage.IsEmpty();
}

uint32 GetTypeHash(const FPCGSourceDataStorageKey& Key)
{
	return HashCombine(GetTypeHash(Key.Label), GetTypeHash(Key.Hash));
}

#undef LOCTEXT_NAMESPACE