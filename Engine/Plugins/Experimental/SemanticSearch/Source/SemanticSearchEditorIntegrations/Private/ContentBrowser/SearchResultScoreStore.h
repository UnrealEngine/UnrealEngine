// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Map.h"

namespace UE::SemanticSearch::ContentBrowser
{

struct FAssetScores
{
	float RRFScore = 0.0f;
	float VectorDistance = -1.0f;
	float BM25Score = -1.0f;
	FString Caption;
	TArray<FString> Keywords;
};

// Game-thread-only. No synchronization needed — Slate and the search override
// callbacks both run on GT.
class FSearchResultScoreStore
{
public:
	static FSearchResultScoreStore& Get();

	void Set(TMap<int64, FAssetScores>&& InScores);
	void Clear();
	// No-ops if the ID is absent (e.g. cleared by a newer search mid-fetch).
	void UpdateMetadata(int64 AssetID, FString&& Caption, TArray<FString>&& Keywords);

	const FAssetScores* Find(int64 AssetID) const;
	int32 Num() const { return Scores.Num(); }

private:
	TMap<int64, FAssetScores> Scores;
};

void RegisterScoreBadgeGenerator();
void UnregisterScoreBadgeGenerator();

}
