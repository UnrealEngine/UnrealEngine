// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/HashTable.h"

class SWidget;
struct FAssetData;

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

/**
 * Game-thread-only score store backing tooltip / badge display for the search
 * results of one asset view. No synchronization is needed — Slate and the search
 * override callbacks both run on the game thread.
 *
 * Storage is a parallel-array + FHashTable layout instead of TMap so the search
 * pipeline can build the payload on a worker thread (parallel ID writes +
 * FHashTable Add_Concurrent) and hand it off via a single move-assign on GT.
 */
class FSearchResultScoreStore
{
public:
	void Set(TArray<int64>&& InEntryIDs, TArray<FAssetScores>&& InEntryScores, FHashTable&& InIDHashTable);
	void Clear();

	/**
	 * Update the cached caption / keywords for an indexed asset. No-op if the
	 * ID is absent (e.g. the store was cleared by a newer search mid-fetch).
	 *
	 * @param AssetID   Asset identifier to update.
	 * @param Caption   New caption text. Moved into the store.
	 * @param Keywords  New keyword list. Moved into the store.
	 */
	void UpdateMetadata(int64 AssetID, FString&& Caption, TArray<FString>&& Keywords);

	const FAssetScores* Find(int64 AssetID) const;
	int32 Num() const { return EntryIDs.Num(); }

private:
	TArray<int64> EntryIDs;
	TArray<FAssetScores> EntryScores;
	FHashTable IDHashTable;
};

/** Badge showing the asset's similarity and keyword match in Store, collapsed while Store has no score for it. */
TSharedRef<SWidget> MakeScoreBadgeWidget(const TSharedRef<const FSearchResultScoreStore>& Store, const FAssetData& AssetData);

/** Tooltip rows with the asset's scores, caption and keywords in Store, plus its user tags. */
TSharedRef<SWidget> MakeScoreToolTipWidget(const TSharedRef<const FSearchResultScoreStore>& Store, const FAssetData& AssetData);

}
