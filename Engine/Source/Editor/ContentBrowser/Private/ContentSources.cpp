// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContentSources.h"

#include "ICollectionContainer.h"

FContentSources::FContentSources(FName InVirtualPath)
	: VirtualPaths({ InVirtualPath })
{
}

FContentSources::FContentSources(TArray<FName> InVirtualPaths)
	: VirtualPaths(MoveTemp(InVirtualPaths))
{
}

FContentSources::FContentSources(FCollectionRef InCollection)
	: Collections({ InCollection })
{
	SanitizeCollections();
}

FContentSources::FContentSources(TArray<FCollectionRef> InCollections)
	: Collections(MoveTemp(InCollections))
{
	SanitizeCollections();
}

FContentSources::FContentSources(TArray<FName> InVirtualPaths, TArray<FCollectionRef> InCollections)
	: VirtualPaths(MoveTemp(InVirtualPaths))
	, Collections(MoveTemp(InCollections))
{
	// Only one of VirtualPaths or Collections should be set.
	check(VirtualPaths.IsEmpty() || Collections.IsEmpty());

	SanitizeCollections();
}

void FContentSources::SetVirtualPath(FName InVirtualPath)
{
	Reset();

	VirtualPaths.Add(InVirtualPath);
}

void FContentSources::SetVirtualPaths(const TArray<FName>& InVirtualPaths)
{
	VirtualPaths = InVirtualPaths;

	Collections.Reset();
}

void FContentSources::SetCollection(const FCollectionRef& InCollection)
{
	Reset();

	Collections.Add(InCollection);

	SanitizeCollections();
}

void FContentSources::SetCollections(const TArray<FCollectionRef>& InCollections)
{
	VirtualPaths.Reset();

	Collections = InCollections;

	SanitizeCollections();
}

bool FContentSources::IsDynamicCollection() const
{
	if (Collections.Num() == 1)
	{
		const FCollectionRef& Collection = Collections[0];
		ECollectionStorageMode::Type StorageMode = ECollectionStorageMode::Static;
		return (Collection.Container->GetCollectionStorageMode(Collection.Name, Collection.Type, StorageMode) && StorageMode == ECollectionStorageMode::Dynamic);
	}

	return false;
}

void FContentSources::Reset()
{
	VirtualPaths.Reset();

	Collections.Reset();
}

void FContentSources::SanitizeCollections()
{
	verify(Collections.RemoveAll([](const FCollectionRef& Collection) { return !Collection.Container.IsValid(); }) == 0);
}