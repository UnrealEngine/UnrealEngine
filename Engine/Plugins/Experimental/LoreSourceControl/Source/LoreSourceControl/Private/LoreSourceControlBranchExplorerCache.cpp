// Copyright Epic Games, Inc. All Rights Reserved.

#include "LoreSourceControlBranchExplorerCache.h"

FLoreBranchExplorerBranchContext* FLoreSourceControlBranchExplorerCache::FindContext(const FString& InRepositoryRoot, const FString& InBranchId)
{
	TMap<FString, FLoreBranchExplorerBranchContext>* RepositoryContexts = Contexts.Find(InRepositoryRoot);
	return RepositoryContexts != nullptr ? RepositoryContexts->Find(InBranchId) : nullptr;
}

const FLoreBranchExplorerBranchContext* FLoreSourceControlBranchExplorerCache::FindContext(const FString& InRepositoryRoot, const FString& InBranchId) const
{
	const TMap<FString, FLoreBranchExplorerBranchContext>* RepositoryContexts = Contexts.Find(InRepositoryRoot);
	return RepositoryContexts != nullptr ? RepositoryContexts->Find(InBranchId) : nullptr;
}

FLoreBranchExplorerBranchContext& FLoreSourceControlBranchExplorerCache::FindOrAddContext(const FString& InRepositoryRoot, const FString& InBranchId)
{
	return Contexts.FindOrAdd(InRepositoryRoot).FindOrAdd(InBranchId);
}

TSharedPtr<FLoreBranchExplorerRevisionData> FLoreSourceControlBranchExplorerCache::FindRevision(const FString& InRepositoryRoot, const FString& InRevisionId) const
{
	if (const TMap<FString, FLoreBranchExplorerBranchContext>* RepositoryContexts = Contexts.Find(InRepositoryRoot))
	{
		for (const TPair<FString, FLoreBranchExplorerBranchContext>& Entry : *RepositoryContexts)
		{
			if (const TSharedPtr<FLoreBranchExplorerRevisionData>* Revision = Entry.Value.Revisions.Find(InRevisionId))
			{
				return *Revision;
			}
		}
	}
	return nullptr;
}

void FLoreSourceControlBranchExplorerCache::RemoveContext(const FString& InRepositoryRoot, const FString& InBranchId)
{
	if (TMap<FString, FLoreBranchExplorerBranchContext>* RepositoryContexts = Contexts.Find(InRepositoryRoot))
	{
		RepositoryContexts->Remove(InBranchId);
	}
}

void FLoreSourceControlBranchExplorerCache::Reset()
{
	Contexts.Empty();
}
