// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorObserverManager.h"

#include "SlateInspectorRefCache.h"
#include "SlateInspectorSnapshotRenderer.h"

FSlateInspectorObserverManager& FSlateInspectorObserverManager::Get()
{
	static FSlateInspectorObserverManager Instance;
	return Instance;
}

FString FSlateInspectorObserverManager::AddObserver(TSharedPtr<SWidget> RootWidget, int32 MaxDepth)
{
	MaxDepth = FMath::Max(MaxDepth, 0);
	bool bRoot = !RootWidget.IsValid();

	// If an observer already exists for the same root, update its depth and return its identifier.
	for (FSlateInspectorObserver& Existing : Observers)
	{
		if (bRoot && Existing.bRoot)
		{
			Existing.MaxDepth = FMath::Max(Existing.MaxDepth, MaxDepth);
			return Existing.Identifier;
		}
		if (!bRoot && !Existing.bRoot && Existing.RootWidget.Pin() == RootWidget)
		{
			Existing.MaxDepth = FMath::Max(Existing.MaxDepth, MaxDepth);
			return Existing.Identifier;
		}
	}

	FSlateInspectorObserver Observer;
	Observer.Identifier = FString::Printf(TEXT("observer_%d"), NextIdentifier++);
	Observer.bRoot = bRoot;
	Observer.RootWidget = RootWidget;
	Observer.MaxDepth = MaxDepth;

	Observers.Add(MoveTemp(Observer));

	return Observers.Last().Identifier;
}

bool FSlateInspectorObserverManager::RemoveObserver(const FString& Identifier)
{
	int32 Index = Observers.IndexOfByPredicate([&Identifier](const FSlateInspectorObserver& Observer)
	{
		return Observer.Identifier == Identifier;
	});

	if (Index == INDEX_NONE)
	{
		return false;
	}

	Observers.RemoveAt(Index);
	return true;
}

TArray<FSlateInspectorObserver> FSlateInspectorObserverManager::GetObservers() const
{
	return Observers;
}

FString FSlateInspectorObserverManager::GetCachedSnapshot(const FString& Identifier) const
{
	for (const FSlateInspectorObserver& Observer : Observers)
	{
		if (Observer.Identifier == Identifier)
		{
			return Observer.CachedSnapshotText;
		}
	}

	return FString();
}

FString FSlateInspectorObserverManager::FindMatchingObserverSnapshot(TSharedPtr<SWidget> RootWidget, int32 MaxDepth) const
{
	const FSlateInspectorObserver* BestMatch = nullptr;

	for (const FSlateInspectorObserver& Observer : Observers)
	{
		if (Observer.MaxDepth < MaxDepth)
		{
			continue;
		}

		if (!RootWidget.IsValid() && Observer.bRoot)
		{
			if (!BestMatch || Observer.MaxDepth > BestMatch->MaxDepth)
			{
				BestMatch = &Observer;
			}
		}
		else if (RootWidget.IsValid() && !Observer.bRoot)
		{
			TSharedPtr<SWidget> ObserverRoot = Observer.RootWidget.Pin();
			if (ObserverRoot == RootWidget)
			{
				if (!BestMatch || Observer.MaxDepth > BestMatch->MaxDepth)
				{
					BestMatch = &Observer;
				}
			}
		}
	}

	return BestMatch ? BestMatch->CachedSnapshotText : FString();
}

void FSlateInspectorObserverManager::Tick(float DeltaTime)
{
	AccumulatedTime += DeltaTime;

	if (AccumulatedTime < TickIntervalSeconds)
	{
		return;
	}
	AccumulatedTime = 0.0f;

	if (Observers.IsEmpty())
	{
		return;
	}

	// Remove non-root observers whose root widget has been destroyed.
	Observers.RemoveAll([](const FSlateInspectorObserver& Observer)
	{
		return !Observer.bRoot && !Observer.RootWidget.IsValid();
	});

	// Walk each observer's subtree and cache the snapshot text.
	for (FSlateInspectorObserver& Observer : Observers)
	{
		TSharedPtr<SWidget> Root = Observer.bRoot ? nullptr : Observer.RootWidget.Pin();
		Observer.CachedSnapshotText = FSlateInspectorSnapshotRenderer::Render(
			Root,
			Observer.MaxDepth,
			/* bIncludeSourceLocations */ false,
			/* bResetCache */ false);
	}

	// Periodically purge expired refs.
	++TickCounter;
	if (TickCounter >= PurgeEveryNTicks)
	{
		TickCounter = 0;
		FSlateInspectorRefCache::Get().PurgeExpired();
	}
}
