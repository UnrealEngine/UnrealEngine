// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContentBrowser/SemanticSearchCB.h"

#include "ContentBrowser/SearchResultScoreStore.h"
#include "AnalyticsEventAttribute.h"
#include "AssetProcessorManager.h"
#include "AssetTextFilter.h"
#include "AssetViewTypes.h"
#include "Algo/StableSort.h"
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/HashTable.h"
#include "Containers/Ticker.h"
#include "Delegates/Delegate.h"
#include "ContentBrowserMenuContexts.h"
#include "ContentBrowserModule.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "EngineAnalytics.h"
#include "HAL/IConsoleManager.h"
#include "IContentBrowserSingleton.h"
#include "Experimental/ContentBrowserSearchOverride.h"
#include "HybridSearchIndex.h"
#include "Interfaces/IAnalyticsProvider.h"
#include "ISemanticSearchModule.h"
#include "Settings/SemanticSearchSettings.h"
#include "Input/Reply.h"
#include "Interfaces/IEmbeddingProvider.h"
#include "Interfaces/IVectorIndex.h"
#include "Misc/DelayedAutoRegister.h"
#include "Modules/ModuleManager.h"
#include "Settings/ContentBrowserSettings.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "ToolMenus.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "AssetRegistry/IAssetRegistry.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogSemanticSearchCB, Log, All);

// Navigation-bar indexing callbacks must stay invalid after disabling and re-enabling.
static uint32 GIndexRequestRevision = 0;
static FDelegateHandle GIndexEnabledChangedHandle;

namespace UE::SemanticSearch::ContentBrowser
{
	using namespace UE::Editor::ContentBrowser::Extension;
	using namespace UE::SemanticSearch;

	static bool bIsAIActive = false;

namespace Private
{

	static TAutoConsoleVariable<int32> CVarForceSequentialContentBrowserSearch(
		TEXT("SemanticSearch.ForceSequentialContentBrowserSearch"),
		0,
		TEXT("Profiling aid. When non-zero, the AsyncTask background dispatches inside the content-browser semantic-search path run inline on the calling thread instead of being scheduled. ")
		TEXT("Combine with SemanticSearch.ForceSequentialSemanticSearchIndexWorker=1 (and optionally SemanticSearch.KeepParallelFor=0) for an end-to-end flat trace. Default: 0."),
		ECVF_Default);

	static bool ShouldForceSequentialContentBrowserSearch()
	{
		return CVarForceSequentialContentBrowserSearch.GetValueOnAnyThread() != 0;
	}

	template <typename FuncType>
	static void DispatchBackgroundOrInline(FuncType&& Func)
	{
		if (ShouldForceSequentialContentBrowserSearch())
		{
			Func();
		}
		else
		{
			AsyncTask(ENamedThreads::AnyBackgroundHiPriTask, Forward<FuncType>(Func));
		}
	}

	// Rank (lower = more specific) of where Query matches Name, used as the lexical source's
	// rank in RRF. Splits tokens on separators and camelCase, so "tree" is a token prefix in
	// "TreeSomething" but only a mid-word substring in "Street_Sign".
	static int32 ClassifyLexicalSpecificity(const FString& Name, const FString& Query)
	{
		if (Query.IsEmpty())
		{
			return 5;
		}
		if (Name.Equals(Query, ESearchCase::IgnoreCase))
		{
			return 0; // exact name
		}
		if (Name.StartsWith(Query, ESearchCase::IgnoreCase))
		{
			return 1; // name prefix
		}

		const int32 NameLen = Name.Len();
		const int32 QueryLen = Query.Len();
		int32 Best = 5; // not found in the name (matched via path/class instead)

		// NOTE: FString::Find clamps a FromStart StartPosition to Len-1, so once From passes
		// the last possible match it would re-find the final occurrence forever. Bound the
		// loop by the last position a match can start at, and break if Find fails to advance.
		for (int32 From = 0; From + QueryLen <= NameLen; )
		{
			const int32 Idx = Name.Find(Query, ESearchCase::IgnoreCase, ESearchDir::FromStart, From);
			if (Idx == INDEX_NONE || Idx < From)
			{
				break;
			}

			// Is the match at the start of a token? (idx 0 handled by the prefix case above.)
			const TCHAR Prev = Name[Idx - 1];
			const TCHAR Cur = Name[Idx];
			const bool bAtTokenStart =
				!FChar::IsAlnum(Prev)                                  // separator boundary (_ - . space /)
				|| (FChar::IsUpper(Cur) && FChar::IsLower(Prev))        // camelCase boundary
				|| (FChar::IsDigit(Cur) != FChar::IsDigit(Prev));       // letter<->digit boundary

			if (bAtTokenStart)
			{
				const int32 EndIdx = Idx + QueryLen;
				bool bAtTokenEnd = EndIdx >= NameLen;
				if (!bAtTokenEnd)
				{
					const TCHAR Next = Name[EndIdx];
					const TCHAR Last = Name[EndIdx - 1];
					bAtTokenEnd = !FChar::IsAlnum(Next)
						|| (FChar::IsUpper(Next) && FChar::IsLower(Last))
						|| (FChar::IsDigit(Next) != FChar::IsDigit(Last));
				}
				Best = FMath::Min(Best, bAtTokenEnd ? 2 : 3); // whole token vs token prefix
			}
			else
			{
				Best = FMath::Min(Best, 4); // mid-word substring
			}

			if (Best <= 2)
			{
				break; // nothing more specific to find among later occurrences
			}
			From = Idx + 1;
		}

		return Best;
	}

	// ---------------------------------------------------------------------------

	class FSemanticSearchAssetViewOverride : public ICBSearchOverrideInstance, public TSharedFromThis<FSemanticSearchAssetViewOverride>
	{
	public:
		virtual TSharedRef<SWidget> GetOverrideModeToggleWidget() override;

		void OnFeatureEnabledChanged()
		{
			if (!ISemanticSearchModule::IsEnabled())
			{
				ActiveQuery = FText::GetEmpty();
				OnFilteringResetImplementation();
				bIsAIActive = false;
				if (IsOverrideActive())
				{
					ToggleOverride();
				}
			}
		}

		virtual bool HasPendingResults() const override { return bHasInFlightRequest; }

		// Live search: lexical re-runs every keystroke; the embedding call is debounced.
		virtual void OnSearchTextChanged(const FText& NewText) override
		{
			if (NewText.EqualTo(ActiveQuery))
			{
				return;
			}

			bDebounceNextSemantic = true;
			ActiveQuery = NewText;
			RequestQuickFrontendListRefresh();
		}

		virtual void OnSearchTextCommitted(const FText& NewText, ETextCommit::Type) override
		{
			// Enter fires the semantic query immediately (bypasses the debounce).
			bDebounceNextSemantic = false;

			if (!NewText.EqualTo(ActiveQuery))
			{
				ActiveQuery = NewText;
				RequestQuickFrontendListRefresh();
				return;
			}

			// Text unchanged: flush any pending debounced embedding so Enter is immediate.
			if (DebounceHandle.IsValid())
			{
				CancelDebounce();
				SubmitQueryAsync(ActiveQuery.ToString());
			}
		}

		virtual void OnItemsAvailable(TArrayView<const TSharedPtr<FAssetViewItem>> Items) override
		{
			CurrentItems.Append(Items);

			// Finalize path for a re-armed phase-2 injection (see DispatchHybridSearch).
			// The asset view only runs its end-of-work terminal SortList when bWasWorking is
			// true, which requires the working state to span at least two ticks. So when phase 2
			// re-arms bHasInFlightRequest to fold in newly-arrived semantic results, we keep it
			// set for one extra tick (PendingFinalizeTicks) before clearing — otherwise the
			// working state would collapse on the same tick the items are drained, bWasWorking
			// would be false, and the new results would sit unsorted at the end until the 8s
			// SortDelaySeconds elapsed. Clearing the flag here is synchronous inside the amortize
			// loop, so the amortization counter still resets cleanly (no stuck "Applying filter…").
			if (bHasActiveResults && bHasInFlightRequest)
			{
				if (PendingFinalizeTicks > 0)
				{
					--PendingFinalizeTicks;
					return; // stay "working" one more tick so the terminal sort sees bWasWorking
				}
				bHasInFlightRequest = false;
				UE_LOGF(LogSemanticSearchCB, Verbose, "OnItemsAvailable: finalizing in-flight request (Epoch=%u, Query='%ls', IncomingItems=%d, CurrentItems=%d, LastMatched=%d)",
					ActiveEpoch, *ActiveQuery.ToString(), Items.Num(), CurrentItems.Num(), LastMatchedItems.Num());
				PublishMatchingItems();
				return;
			}

			if (Items.IsEmpty())
			{
				return;
			}

			if (ActiveQuery.IsEmpty())
			{
				UE_LOGF(LogSemanticSearchCB, Verbose, "OnItemsAvailable: empty query passing items through unfiltered (Epoch=%u, IncomingItems=%d, CurrentItems=%d)",
					ActiveEpoch, Items.Num(), CurrentItems.Num());
				// In AI mode with no query, surface all asset-view items (including unindexed ones)
				// so the user can navigate folders normally instead of seeing only indexed assets.
				TArray<TSharedPtr<FAssetViewItem>> Passthrough(Items.GetData(), Items.Num());
				PublishResults(Passthrough);
			}
			else if (bHasActiveResults)
			{
				UE_LOGF(LogSemanticSearchCB, Verbose, "OnItemsAvailable: re-publishing matching items for late-arriving batch (Epoch=%u, Query='%ls', IncomingItems=%d, LastMatched=%d)",
					ActiveEpoch, *ActiveQuery.ToString(), Items.Num(), LastMatchedItems.Num());
				PublishMatchingItems();
			}
		}

		virtual bool IsSortOverridden() const override { return !ActiveQuery.IsEmpty(); }

		// Order accumulated results by fused RRF score. Needed because PublishResults only
		// appends, so the override owns display order.
		virtual void SortItemList(TArrayView<TSharedPtr<FAssetViewItem>> Items) override
		{
			if (ItemScoreByID.IsEmpty() || Items.Num() < 2)
			{
				return;
			}

			// Cache each item's score so the comparator is a cheap lookup.
			TMap<const FAssetViewItem*, float> ScoreCache;
			ScoreCache.Reserve(Items.Num());
			for (const TSharedPtr<FAssetViewItem>& Item : Items)
			{
				float Score = 0.0f;
				if (Item.IsValid())
				{
					FString Path;
					if (Item->GetItem().AppendItemObjectPath(Path))
					{
						Score = ItemScoreByID.FindRef(GetAssetIndexID(Path));
					}
				}
				ScoreCache.Add(Item.Get(), Score);
			}

			Algo::StableSort(Items, [&ScoreCache](const TSharedPtr<FAssetViewItem>& A, const TSharedPtr<FAssetViewItem>& B)
			{
				return ScoreCache.FindRef(A.Get()) > ScoreCache.FindRef(B.Get());
			});
		}

		// Gate hybrid SearchAsync on receiving the full item set: running the
		// vector/BM25 query before OnItemsAvailable has delivered everything would
		// filter against a partial IDFilter and permanently drop the unseen assets
		// from the ranking.  We flip the flag here and drain any embedding that
		// raced ahead of it.
		virtual void OnAllKnownItemsAvailableImplementation() override
		{
			UE_LOGF(LogSemanticSearchCB, Verbose, "OnAllKnownItemsAvailable (Epoch=%u, Query='%ls', CurrentItems=%d, PendingEmbedding=%ls)",
				ActiveEpoch, *ActiveQuery.ToString(), CurrentItems.Num(), PendingQueryEmbedding.IsSet() ? TEXT("yes") : TEXT("no"));
			bAllKnownItemsAvailable = true;

			// Phase 1: publish lexical name/path matches immediately (covers unindexed assets);
			// the debounced semantic pass folds in later. PublishItemsOnce dedups against the
			// phase-2 publish so nothing reaches the view twice.
			{
				const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
				const bool bCoverage = Settings && Settings->bUnifiedLexicalCoverage
					&& !bIsSimilaritySearch && !ActiveQuery.IsEmpty();
				if (bCoverage)
				{
					ComputeLexicalMatches();
					LastMatchedItems = LexicalMatchedItems;
					LastMatchedIDs = LexicalMatchedIDs;
					UE_LOGF(LogSemanticSearchCB, Verbose, "OnAllKnownItemsAvailable: phase-1 lexical publish (%d items)", LastMatchedItems.Num());
					PublishMatchingItems();
				}
			}

			// Finalize the pass on the phase-1 (lexical) results instead of holding the asset
			// view in its "working" state for the whole semantic round-trip. Previously we left
			// bHasInFlightRequest=true until the embedding came back (~0.5s), which pinned the
			// view's amortize/progress state the entire time and forced a progress-bar collapse
			// (+ terminal repaint) at phase 2 on *every* search — the flicker, present even when
			// the semantic pass changed nothing. The view now completes right after phase 1;
			// phase 2 briefly re-engages it (and re-sorts to fold in the semantic ranking) only
			// when it actually has new items to inject (see DispatchHybridSearch). The embedding
			// request keeps running on its own async path regardless of this flag.
			bHasActiveResults = true;
			bHasInFlightRequest = false;

			if (!PendingQueryEmbedding.IsSet())
			{
				return;
			}

			TArray<float> Embedding = MoveTemp(*PendingQueryEmbedding);
			const uint32 Epoch = PendingQueryEmbeddingEpoch;
			PendingQueryEmbedding.Reset();
			DispatchHybridSearch(MoveTemp(Embedding), Epoch);
		}

	protected:

		// Incrementing the epoch silently invalidates all in-flight callbacks:
		// every async job captures the epoch at launch and bails if it has changed.
		// All epoch reads/writes happen inside AsyncTask(GameThread), so the game
		// thread is the sole synchronization point — no atomics required.
		virtual void OnFilteringResetImplementation() override
		{
			UE_LOGF(LogSemanticSearchCB, Verbose, "Filtering reset — invalidating in-flight async work (OldEpoch=%u, NewEpoch=%u, Query='%ls', CurrentItems=%d, LastMatched=%d, HadInFlight=%ls, HadActiveResults=%ls)",
				ActiveEpoch, ActiveEpoch + 1, *ActiveQuery.ToString(), CurrentItems.Num(), LastMatchedItems.Num(),
				bHasInFlightRequest ? TEXT("yes") : TEXT("no"), bHasActiveResults ? TEXT("yes") : TEXT("no"));
			++ActiveEpoch;
			bHasInFlightRequest = false;
			CurrentItems.Reset();
			LastMatchedItems.Reset();
			bHasActiveResults = false;
			bAllKnownItemsAvailable = false;
			PendingQueryEmbedding.Reset();
			LastMatchedIDs.Reset();
			PublishedIDs.Reset();
			LexicalMatchedItems.Reset();
			LexicalMatchedIDs.Reset();
			ItemScoreByID.Reset();
			PendingFinalizeTicks = 0;
			CancelDebounce();
			FSearchResultScoreStore::Get().Clear();

			if (ActiveQuery.IsEmpty())
			{
				SetUserSearching(false);
				return;
			}

			SetUserSearching(true);
			// Keep the view ticking until the search finishes (HasPendingResults reads this).
			bHasInFlightRequest = true;

			if (bDebounceNextSemantic)
			{
				ScheduleDebouncedSemantic();
			}
			else
			{
				SubmitQueryAsync(ActiveQuery.ToString());
			}
		}

	private:

		void HandleFindSimilar(const FString& AssetPath)
		{
			FSemanticSearchIndexStats Stats = FHybridSearchIndex::Get().GetCachedIndexStats();
			if (Stats.VectorCount == 0)
			{
				UE_LOGF(LogSemanticSearchCB, Warning, "Find Similar: index is empty, nothing to compare against (%ls)", *AssetPath);
				FinalizeEmptyResults();
				return;
			}

			const int64 AssetID = GetAssetIndexID(AssetPath);

			++ActiveEpoch;
			// Don't hold the "working" state across the async embedding extraction — the view
			// finalizes at OnAllKnownItemsAvailable and phase 2 re-engages it when the similar
			// items are published (mirrors the text-search path; avoids the semantic-wait flicker).
			bIsSimilaritySearch = true;
			const uint32 Epoch = ActiveEpoch;

			TWeakPtr<FSemanticSearchAssetViewOverride> WeakSelf = AsShared();
			FHybridSearchIndex::Get().ExtractEmbeddingsAsync({ AssetID },
				[WeakSelf, Epoch, AssetPath](TArray<int64>&& IDs, TArray<float>&& Vectors, int32 Dimension) mutable
				{
					TSharedPtr<FSemanticSearchAssetViewOverride> Self = WeakSelf.Pin();
					if (!Self || Self->ActiveEpoch != Epoch)
					{
						return;
					}

					if (IDs.IsEmpty() || Vectors.IsEmpty())
					{
						UE_LOGF(LogSemanticSearchCB, Warning, "Find Similar: '%ls' is not in the semantic index — returning no results", *AssetPath);
						Self->FinalizeEmptyResults();
						return;
					}


					UE_LOGF(LogSemanticSearchCB, Verbose, "Find Similar: extracted embedding for '%ls' (Epoch=%u, Dim=%d, VectorCount=%d)",
						*AssetPath, Epoch, Dimension, IDs.Num());
					TArray<float> Embedding(Vectors.GetData(), Dimension);

					// PQ reconstruction is lossy: renormalize so the find-similar query
					// matches the text-query path (which the provider returns at ||v||=1).
					float NormSq = 0.0f;
					for (float V : Embedding) { NormSq += V * V; }
					if (NormSq > UE_SMALL_NUMBER)
					{
						const float InvNorm = FMath::InvSqrt(NormSq);
						for (float& V : Embedding) { V *= InvNorm; }
					}

					Self->DispatchHybridSearch(MoveTemp(Embedding), Epoch);
				});
		}

		// "No matches" outcome. The view is already finalized at OnAllKnownItemsAvailable, so
		// just mark results active and clear the in-flight flag — nothing is published, the view
		// stays idle showing no results, and the "Applying filter…" spinner never appears.
		void FinalizeEmptyResults()
		{
			LastMatchedItems.Reset();
			LastMatchedIDs.Reset();
			bHasActiveResults = true;
			bHasInFlightRequest = false;
			FSearchResultScoreStore::Get().Clear();
		}

		void SubmitQueryAsync(FString QueryText)
		{
			if (!ISemanticSearchModule::IsEnabled())
			{
				FinalizeEmptyResults();
				return;
			}
			// A semantic query is now actually being dispatched; subsequent filter passes
			// default back to immediate unless another keystroke re-arms the debounce.
			bDebounceNextSemantic = false;

			// Parse slash commands
			static const FString FindSimilarPrefix = TEXT("/find-similar ");
			const bool bIsFindSimilar = QueryText.StartsWith(FindSimilarPrefix);

			if (FEngineAnalytics::IsAvailable())
			{
				TArray<FAnalyticsEventAttribute> Attrs;
				Attrs.Emplace(TEXT("Type"), bIsFindSimilar ? TEXT("FindSimilar") : TEXT("Text"));
				FEngineAnalytics::GetProvider().RecordEvent(TEXT("Editor.Usage.SemanticSearch.Query"), Attrs);
			}

			if (bIsFindSimilar)
			{
				HandleFindSimilar(QueryText.RightChop(FindSimilarPrefix.Len()));
				return;
			}

			bIsSimilaritySearch = false;
			TSharedPtr<IEmbeddingProvider> Provider = ISemanticSearchModule::Get().GetEmbeddingProvider();
			if (!Provider)
			{
				UE_LOGF(LogSemanticSearchCB, Warning, "No embedding provider registered.");
				// No semantic pass will run. The pass finalizes at OnAllKnownItemsAvailable, so
				// phase-1 lexical results stand and the spinner clears on their own.
				bHasActiveResults = true;
				return;
			}

			// Note: do NOT set bHasInFlightRequest here. The embedding request runs on its own
			// async path and doesn't need the view held "working"; holding it across the round-trip
			// is exactly what produced the ~0.5s flicker. Phase 2 re-engages the view only if it has
			// new items to inject. (This path can run after the view already finalized at
			// OnAllKnownItemsAvailable — on the debounced keystroke path — so re-holding here would
			// also strand the spinner with nothing left to clear it.)
			++ActiveEpoch;
			const uint32 Epoch = ActiveEpoch;

			TWeakPtr<FSemanticSearchAssetViewOverride> WeakSelf = AsShared();
			Provider->GenerateEmbeddingAsync(QueryText, [WeakSelf, Epoch](FEmbeddingResponse&& Response) mutable
			{
				// Provider callback may arrive on any thread; marshal to GT before
				// touching any shared state.
				AsyncTask(ENamedThreads::GameThread, [WeakSelf, Epoch, Response = MoveTemp(Response)]() mutable
				{
					TSharedPtr<FSemanticSearchAssetViewOverride> Self = WeakSelf.Pin();
					if (!Self || Self->ActiveEpoch != Epoch)
					{
						return;
					}
					if (Response.ErrorMessage.IsEmpty())
					{
						UE_LOGF(LogSemanticSearchCB, Verbose, "Query embedding generated (Epoch=%u, Query='%ls', EmbeddingSize=%d)",
							Epoch, *Self->ActiveQuery.ToString(), Response.Embedding.Num());
						Self->DispatchHybridSearch(MoveTemp(Response.Embedding), Epoch);
					}
					else
					{
						UE_LOGF(LogSemanticSearchCB, Warning, "Query embedding failed: %ls", *Response.ErrorMessage);
						// Let the finalize branch end the pass; keep any phase-1 lexical results.
						Self->bHasActiveResults = true;
					}
				});
			}, nullptr);
		}

		void DispatchHybridSearch(TArray<float>&& QueryEmbedding, uint32 Epoch)
		{
			if (ActiveEpoch != Epoch)
			{
				return;
			}

			// Hold the embedding until OnAllKnownItemsAvailableImplementation fires
			// — otherwise the IDFilter we build below only reflects the batches of
			// items that have arrived so far, and SearchAsync will exclude the
			// rest.  The drain happens in OnAllKnownItemsAvailableImplementation.
			if (!bAllKnownItemsAvailable)
			{
				PendingQueryEmbedding = MoveTemp(QueryEmbedding);
				PendingQueryEmbeddingEpoch = Epoch;
				return;
			}

			UE_LOGF(LogSemanticSearchCB, Verbose, "DispatchHybridSearch: running hybrid search (Epoch=%u, Query='%ls', CurrentItems=%d, Similarity=%ls)",
				Epoch, *ActiveQuery.ToString(), CurrentItems.Num(), bIsSimilaritySearch ? TEXT("yes") : TEXT("no"));
			if (CurrentItems.IsEmpty())
			{
				// Nothing to publish: let the finalize branch end the pass, else the spinner
				// sticks with bHasInFlightRequest never clearing.
				bHasActiveResults = true;
				return;
			}

			const double DispatchStartSeconds = FPlatformTime::Seconds();
			// Build ItemPaths and ItemPtrs on the game thread. 
			// Content browser data sourceaccess and CurrentItems iteration both assume GT ownership but blocking the GT while quering them is fine
			const int32 NumItems = CurrentItems.Num();
			TArray<FString> ItemPaths;
			ItemPaths.SetNum(NumItems);
			TArray<TSharedPtr<FAssetViewItem>> ItemPtrs;
			ItemPtrs.SetNum(NumItems);

			constexpr int32 MinBatchSize = 8192;
			ParallelFor(TEXT("SemanticSearchCB_BuildIDFilter"), NumItems, MinBatchSize,
				[this, &ItemPaths, &ItemPtrs](int32 Index)
				{
					const TSharedPtr<FAssetViewItem>& Item = CurrentItems[Index];
					if (!Item.IsValid())
					{
						return;
					}
					const FContentBrowserItem& CBItem = Item->GetItem();
					if (!CBItem.IsFile())
					{
						return;
					}
					FString Path;
					if (!CBItem.AppendItemObjectPath(Path))
					{
						return;
					}
					ItemPaths[Index] = MoveTemp(Path);
					ItemPtrs[Index] = Item;
				});

			// UObject and FText reads must happen on the game thread.
			// Everything downstream runs on a worker.
			FString QueryText = bIsSimilaritySearch ? FString() : ActiveQuery.ToString();
			TWeakPtr<FSemanticSearchAssetViewOverride> WeakSelf = AsShared();
			const bool bSimilarity = bIsSimilaritySearch;
			const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
			const float DistanceCutoff = bSimilarity
				? (Settings ? Settings->SimilarityDistanceCutoff : 0.8f)
				: (Settings ? Settings->VectorDistanceCutoff : 1.25f);

			DispatchBackgroundOrInline(
				[WeakSelf, Epoch, bSimilarity, DistanceCutoff, NumItems, DispatchStartSeconds,
				 QueryText = MoveTemp(QueryText),
				 QueryEmbedding = MoveTemp(QueryEmbedding),
				 ItemPaths = MoveTemp(ItemPaths),
				 ItemPtrs = MoveTemp(ItemPtrs)]() mutable
				{
					constexpr int32 BuildMinBatchSize = 8192;

					TArray<int64> EntryIDs;
					TArray<TWeakPtr<FAssetViewItem>> EntryItems;
					EntryIDs.SetNumUninitialized(NumItems);
					EntryItems.SetNum(NumItems);

					const uint32 HashSize = NumItems > 0
						? FMath::Max<uint32>(32u, FMath::RoundUpToPowerOfTwo((uint32)NumItems))
						: 32u;
					FHashTable IDHashTable(HashSize, (uint32)NumItems);

					std::atomic<int32> NextSlot{0};
					ParallelFor(TEXT("SemanticSearchCB_BuildEntries"), NumItems, BuildMinBatchSize,
						[&ItemPaths, &ItemPtrs, &EntryIDs, &EntryItems, &IDHashTable, &NextSlot](int32 i)
						{
							if (ItemPaths[i].IsEmpty())
							{
								return;
							}
							const int64 ID = GetAssetIndexID(ItemPaths[i]);
							const int32 Slot = NextSlot.fetch_add(1, std::memory_order_relaxed);
							EntryIDs[Slot] = ID;
							EntryItems[Slot] = ItemPtrs[i];
							IDHashTable.Add_Concurrent((uint32)MurmurFinalize64((uint64)ID), (uint32)Slot);
						});

					const int32 NumEntries = NextSlot.load(std::memory_order_relaxed);
					EntryIDs.SetNum(NumEntries, EAllowShrinking::No);
					EntryItems.SetNum(NumEntries, EAllowShrinking::No);

					// Empty QueryText on similarity search forces vector-only ranking (skips BM25).
					const int32 K = EntryIDs.Num();
					TConstArrayView<int64> IDFilterView(EntryIDs);
					const double SearchAsyncStartSeconds = FPlatformTime::Seconds();
					ISemanticSearchModule::Get().SearchAsync(
						QueryText, QueryEmbedding, K, IDFilterView, DistanceCutoff,
						[WeakSelf, Epoch, bSimilarity, DistanceCutoff, DispatchStartSeconds, SearchAsyncStartSeconds,
						 EntryIDs = MoveTemp(EntryIDs), EntryItems = MoveTemp(EntryItems), IDHashTable = MoveTemp(IDHashTable)](TArray<FHybridSearchResult>&& Results) mutable
						{
							const double SearchAsyncElapsedMs = (FPlatformTime::Seconds() - SearchAsyncStartSeconds) * 1000.0;
							UE_LOGF(LogSemanticSearchCB, Verbose, "SearchAsync round-trip latency %.4f ms (Epoch=%u, Results=%d)",
								SearchAsyncElapsedMs, Epoch, Results.Num());

							// Bail out if the search is cancel
							TSharedPtr<FSemanticSearchAssetViewOverride> Self = WeakSelf.Pin();
							if (!Self || Self->ActiveEpoch != Epoch)
							{
								return;
							}

							DispatchBackgroundOrInline(
								[WeakSelf, Epoch, bSimilarity, DistanceCutoff, DispatchStartSeconds,
								 EntryIDs = MoveTemp(EntryIDs),
								 EntryItems = MoveTemp(EntryItems),
								 IDHashTable = MoveTemp(IDHashTable),
								 Results = MoveTemp(Results)]() mutable
								{
									struct FScoreEntry
									{
										TSharedPtr<FAssetViewItem> Item;
										int64 ID = -1;
										FAssetScores Scores;
										// Populated on the game thread after the parallel mapping pass —
										// Legacy_TryGetAssetData is GT-only. Default-constructed entries
										FAssetData AssetData;
									};

									const int32 NumResults = Results.Num();
									TArray<FScoreEntry> Scores;
									Scores.SetNum(NumResults);

									constexpr int32 ResultsMinBatchSize = 8192;
									ParallelFor(TEXT("SemanticSearchCB_MapResults"), NumResults, ResultsMinBatchSize,
										[&Results, &EntryIDs, &EntryItems, &IDHashTable, &Scores, bSimilarity, DistanceCutoff](int32 i)
										{
											const FHybridSearchResult& Result = Results[i];
											const bool bHasKeywordMatch = !bSimilarity && Result.BM25Score > 0.0f;
											const bool bHasSemanticMatch = Result.VectorDistance >= 0.0f;

											if (!bHasKeywordMatch && !bHasSemanticMatch)
											{
												return;
											}

											const uint32 ResultHash = (uint32)MurmurFinalize64((uint64)Result.ID);
											for (uint32 idx = IDHashTable.First(ResultHash); IDHashTable.IsValid(idx); idx = IDHashTable.Next(idx))
											{
												if (EntryIDs[idx] == Result.ID)
												{
													if (TSharedPtr<FAssetViewItem> Item = EntryItems[idx].Pin())
													{
														Scores[i] = FScoreEntry{
															MoveTemp(Item),
															Result.ID,
															{ Result.RRFScore, Result.VectorDistance, Result.BM25Score }
														};
													}
													break;
												}
											}
										});

									// Perserve the order of items
									Scores.RemoveAll([](const FScoreEntry& Entry)
										{
											return !Entry.Item.IsValid();
										});

									const int32 NumScoreEntries = Scores.Num();
									TArray<int64> ScoreEntryIDs;
									TArray<FAssetScores> ScoreEntryValues;
									ScoreEntryIDs.SetNum(NumScoreEntries);
									ScoreEntryValues.SetNum(NumScoreEntries);

									const uint32 ScoreHashSize = NumScoreEntries > 0
										? FMath::Max<uint32>(32u, FMath::RoundUpToPowerOfTwo((uint32)NumScoreEntries))
										: 32u;
									FHashTable ScoreHashTable(ScoreHashSize, (uint32)NumScoreEntries);

									constexpr int32 ScoreBuildMinBatchSize = 8192;
									ParallelFor(TEXT("SemanticSearchCB_BuildScoreStore"), NumScoreEntries, ScoreBuildMinBatchSize,
										[&Scores, &ScoreEntryIDs, &ScoreEntryValues, &ScoreHashTable](int32 i)
										{
											const int64 ID = Scores[i].ID;
											ScoreEntryIDs[i] = ID;
											ScoreEntryValues[i] = MoveTemp(Scores[i].Scores);
											ScoreHashTable.Add_Concurrent((uint32)MurmurFinalize64((uint64)ID), (uint32)i);
										});

									AsyncTask(ENamedThreads::GameThread,
										[WeakSelf, Epoch, bSimilarity, DispatchStartSeconds, Scores = MoveTemp(Scores),
										 ScoreEntryIDs = MoveTemp(ScoreEntryIDs),
										 ScoreEntryValues = MoveTemp(ScoreEntryValues),
										 ScoreHashTable = MoveTemp(ScoreHashTable)]() mutable
										{
											// Bail if canceled
											TSharedPtr<FSemanticSearchAssetViewOverride> GTSelf = WeakSelf.Pin();
											if (!GTSelf || GTSelf->ActiveEpoch != Epoch)
											{
												return;
											}

											const int32 NumScores = Scores.Num();
											// Extract the hybrid (semantic + BM25) block in RRF order. Kept separate
											// from LastMatchedItems so we can fuse the lexical coverage layer below.
											TArray<TSharedPtr<FAssetViewItem>> HybridItems;
											TArray<int64> HybridIDs;
											HybridItems.SetNum(NumScores);
											HybridIDs.SetNum(NumScores);
											constexpr int32 ExtractMinBatchSize = 8192;
											ParallelFor(TEXT("SemanticSearchCB_ExtractAssetData"), NumScores, ExtractMinBatchSize,
												[&Scores, &HybridItems, &HybridIDs](int32 i)
												{
													FScoreEntry& Entry = Scores[i];
													if (Entry.Item.IsValid())
													{
														Entry.Item->GetItem().Legacy_TryGetAssetData(Entry.AssetData);
													}
													HybridIDs[i] = Entry.ID;
													HybridItems[i] = MoveTemp(Entry.Item);
												});

											// Fold the hybrid (semantic + caption-BM25) RRF score into the fused
											// per-asset score SortItemList orders by, as the third RRF input.
											for (int32 i = 0; i < ScoreEntryIDs.Num(); ++i)
											{
												GTSelf->ItemScoreByID.FindOrAdd(ScoreEntryIDs[i]) += ScoreEntryValues[i].RRFScore;
											}
											FSearchResultScoreStore::Get().Set(MoveTemp(ScoreEntryIDs), MoveTemp(ScoreEntryValues), MoveTemp(ScoreHashTable));

											// Eager-fetch captions + keywords for the tooltip. DDC hits are cheap;
											// a miss triggers a rebuild but indexed assets should be cached.
											DispatchBackgroundOrInline(
												[Scores = MoveTemp(Scores)]() mutable
												{
													FAssetProcessorManager& Manager = FAssetProcessorManager::Get();
													for (FScoreEntry& Entry : Scores)
													{
														if (!Entry.AssetData.IsValid())
														{
															continue;
														}
														const int64 AssetID = Entry.ID;
														Manager.GetCaptionData(Entry.AssetData,
															[AssetID](FAssetCaptionResult&& Result, FString&& Error, EAssetIndexFailureReason Reason)
															{
																if (!Error.IsEmpty())
																{
																	return;
																}
																AsyncTask(ENamedThreads::GameThread,
																	[AssetID, Caption = MoveTemp(Result.Caption), Keywords = MoveTemp(Result.Keywords)]() mutable
																	{
																		FSearchResultScoreStore::Get().UpdateMetadata(AssetID, MoveTemp(Caption), MoveTemp(Keywords));
																	});
															});
													}
												});

											// Phase 2: inject the semantic/keyword hits phase 1 didn't already show.
											// The pass was already finalized at phase 1 (view idle), so we only
											// disturb the view when there is something new to add. Re-arming the
											// "working" state (bHasInFlightRequest + PendingFinalizeTicks) makes the
											// asset view run one short work cycle whose terminal SortList re-folds the
											// semantic RRF ranking into the *whole* list — so new hits interleave by
											// score rather than appending behind the lexical block, and already-shown
											// items get re-ranked. When the semantic pass surfaces nothing new,
											// PublishItemsOnce returns 0, we leave the view idle, and there is no
											// re-sort, no progress-bar cycle, and no flicker.
											GTSelf->bHasActiveResults = true;
											const int32 NumNewlyPublished = GTSelf->PublishItemsOnce(HybridItems, HybridIDs);
											if (NumNewlyPublished > 0)
											{
												GTSelf->bHasInFlightRequest = true;
												GTSelf->PendingFinalizeTicks = 1;
											}

											const double ElapsedMs = (FPlatformTime::Seconds() - DispatchStartSeconds) * 1000.0;
											UE_LOGF(LogSemanticSearchCB, Verbose, "DispatchHybridSearch: phase-2 %d hybrid items, end-to-end %.4f ms (Epoch=%u, Query='%ls', Similarity=%ls)",
												HybridItems.Num(), ElapsedMs, Epoch, *GTSelf->ActiveQuery.ToString(), bSimilarity ? TEXT("yes") : TEXT("no"));
										});
								});
					});
			});
		}

		void PublishMatchingItems()
		{
			PublishItemsOnce(LastMatchedItems, LastMatchedIDs);
		}

		// Publish only assets not already shown this pass. The asset view accumulates published
		// items and its dedup only skips assets with an aliased path, which unindexed assets
		// lack, so republishing one would duplicate it and assert in ValidateWidgetGeneration.
		// Returns the number of genuinely-new items published (0 == nothing changed).
		int32 PublishItemsOnce(TConstArrayView<TSharedPtr<FAssetViewItem>> Items, TConstArrayView<int64> IDs)
		{
			const int32 Count = FMath::Min(Items.Num(), IDs.Num());
			TArray<TSharedPtr<FAssetViewItem>> NewItems;
			NewItems.Reserve(Count);
			for (int32 i = 0; i < Count; ++i)
			{
				bool bAlreadyPublished = false;
				PublishedIDs.Add(IDs[i], &bAlreadyPublished);
				if (!bAlreadyPublished && Items[i].IsValid())
				{
					NewItems.Add(Items[i]);
				}
			}
			if (!NewItems.IsEmpty())
			{
				PublishResults(NewItems);
			}
			return NewItems.Num();
		}

		// Lexical coverage pass: reuse the Content Browser's own matcher (FAssetTextFilter) over
		// all current items so unindexed assets still match by name. Parallelized with one
		// FCompiledAssetTextFilter clone per worker, mirroring SAssetView.
		void ComputeLexicalMatches()
		{
			LexicalMatchedItems.Reset();
			LexicalMatchedIDs.Reset();

			const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
			if (!Settings || !Settings->bUnifiedLexicalCoverage)
			{
				return;
			}
			if (bIsSimilaritySearch || ActiveQuery.IsEmpty() || CurrentItems.IsEmpty())
			{
				return;
			}

			// Inherit the search box's own field options (Search Asset Path / Class) so coverage
			// matches the user's search exactly, instead of always searching paths (which would
			// match incidental substrings like "tree" inside ".../Kit_StreetSign/...").
			const UContentBrowserSettings* CBSettings = GetDefault<UContentBrowserSettings>();
			const bool bIncludePath = CBSettings && CBSettings->GetIncludeAssetPaths();
			const bool bIncludeClass = CBSettings && CBSettings->GetIncludeClassNames();

			TSharedRef<FAssetTextFilter> TextFilter = MakeShared<FAssetTextFilter>();
			TextFilter->SetIncludeAssetPath(bIncludePath);
			TextFilter->SetIncludeClassName(bIncludeClass);
			TextFilter->SetIncludeCollectionNames(false);
			TextFilter->SetRawFilterText(ActiveQuery);
			if (TextFilter->IsEmpty())
			{
				return;
			}

			TSharedPtr<FCompiledAssetTextFilter> Compiled = TextFilter->Compile();
			if (!Compiled)
			{
				return;
			}

			const int32 NumItems = CurrentItems.Num();
			// One byte per item (not a bit-packed TBitArray) so parallel writes don't race.
			TArray<uint8> Passed;
			Passed.Init(0, NumItems);

			constexpr int32 LexicalMinBatchSize = 1024;
			TArray<FCompiledAssetTextFilter> Contexts;
			auto CreateContext = [&Compiled](int32 /*ContextIndex*/, int32 /*NumContexts*/)
			{
				return Compiled->CloneForThreading();
			};
			auto DoWork = [this, &Passed](FCompiledAssetTextFilter& Filter, int32 Index)
			{
				const TSharedPtr<FAssetViewItem>& Item = CurrentItems[Index];
				if (Item.IsValid() && Item->GetItem().IsFile() && Filter.PassesFilter(Item->GetItem()))
				{
					Passed[Index] = 1;
				}
			};
			ParallelForWithTaskContext(TEXT("SemanticSearchCB_LexicalMatch"), Contexts, NumItems,
				LexicalMinBatchSize, CreateContext, DoWork, EParallelForFlags::None);

			// Rank matches by name specificity (ClassifyLexicalSpecificity); this is the lexical
			// source's rank fed to RRF below, not a hardcoded cross-source ordering.
			const FString QueryStr = ActiveQuery.ToString().TrimStartAndEnd();
			struct FLexEntry
			{
				TSharedPtr<FAssetViewItem> Item;
				int64 ID = -1;
				int32 Tier = 5;
				int32 NameLen = 0;
				FString Name;
			};
			TArray<FLexEntry> Entries;
			TSet<int64> SeenIDs;
			for (int32 i = 0; i < NumItems; ++i)
			{
				if (!Passed[i])
				{
					continue;
				}
				const TSharedPtr<FAssetViewItem>& Item = CurrentItems[i];
				FString Path;
				if (!Item->GetItem().AppendItemObjectPath(Path))
				{
					continue;
				}
				// Dedup by asset ID: a duplicate in the published list asserts in the tile view.
				const int64 ID = GetAssetIndexID(Path);
				bool bAlreadySeen = false;
				SeenIDs.Add(ID, &bAlreadySeen);
				if (bAlreadySeen)
				{
					continue;
				}
				FString Name = Item->GetItem().GetItemName().ToString();
				const int32 Tier = ClassifyLexicalSpecificity(Name, QueryStr);
				const int32 NameLen = Name.Len();
				Entries.Add(FLexEntry{ Item, ID, Tier, NameLen, MoveTemp(Name) });
			}

			// Most specific first, then shorter names, then alphabetical (stable).
			Entries.Sort([](const FLexEntry& A, const FLexEntry& B)
			{
				if (A.Tier != B.Tier) { return A.Tier < B.Tier; }
				if (A.NameLen != B.NameLen) { return A.NameLen < B.NameLen; }
				return A.Name < B.Name;
			});

			// Emit the lexical source's RRF contribution: LexWeight / (k + rank + 1).
			const int32 RRFk = Settings->RRFConstant;
			const float LexWeight = Settings->LexicalRRFWeight;
			LexicalMatchedItems.Reserve(Entries.Num());
			LexicalMatchedIDs.Reserve(Entries.Num());
			for (int32 Rank = 0; Rank < Entries.Num(); ++Rank)
			{
				FLexEntry& E = Entries[Rank];
				LexicalMatchedItems.Add(E.Item);
				LexicalMatchedIDs.Add(E.ID);
				ItemScoreByID.FindOrAdd(E.ID) += LexWeight / static_cast<float>(RRFk + Rank + 1);
			}
		}

		// Debounce the embedding query until typing pauses.
		void ScheduleDebouncedSemantic()
		{
			CancelDebounce();

			const USemanticSearchSettings* Settings = USemanticSearchSettings::Get();
			const int32 DelayMs = Settings ? Settings->LiveSearchDebounceMs : 250;
			const float DelaySec = FMath::Max(0, DelayMs) / 1000.0f;
			const uint32 Epoch = ActiveEpoch;

			TWeakPtr<FSemanticSearchAssetViewOverride> WeakSelf = AsShared();
			DebounceHandle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda([WeakSelf, Epoch](float) -> bool
				{
					// Ticker fires on the game thread; guard on epoch in case a reset raced in.
					if (TSharedPtr<FSemanticSearchAssetViewOverride> Self = WeakSelf.Pin())
					{
						if (Self->ActiveEpoch == Epoch)
						{
							Self->DebounceHandle.Reset();
							Self->SubmitQueryAsync(Self->ActiveQuery.ToString());
						}
					}
					return false; // one-shot
				}), DelaySec);
		}

		void CancelDebounce()
		{
			if (DebounceHandle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(DebounceHandle);
				DebounceHandle.Reset();
			}
		}

		FText ActiveQuery;
		TArray<TSharedPtr<FAssetViewItem>> CurrentItems;
		TArray<TSharedPtr<FAssetViewItem>> LastMatchedItems;
		TArray<int64> LastMatchedIDs;
		// Asset IDs already handed to the asset view this pass (dedup for PublishItemsOnce).
		TSet<int64> PublishedIDs;
		// Lexical coverage results from phase 1 (specificity rank order; IDs parallel to items).
		TArray<TSharedPtr<FAssetViewItem>> LexicalMatchedItems;
		TArray<int64> LexicalMatchedIDs;
		// Fused RRF score per asset (lexical + semantic + caption-BM25); drives SortItemList.
		TMap<int64, float> ItemScoreByID;
		FTSTicker::FDelegateHandle DebounceHandle;
		TOptional<TArray<float>> PendingQueryEmbedding;
		uint32 PendingQueryEmbeddingEpoch = 0;
		uint32 ActiveEpoch = 0;
		// When phase 2 re-arms bHasInFlightRequest to inject new results, this keeps the view
		// "working" for one extra tick so its end-of-work terminal SortList sees bWasWorking=true
		// and actually re-sorts (see the OnItemsAvailable finalize branch). 0 otherwise.
		int32 PendingFinalizeTicks = 0;
		bool bHasInFlightRequest = false;
		bool bHasActiveResults = false;
		bool bDebounceNextSemantic = false;
		bool bIsSimilaritySearch = false;
		bool bAllKnownItemsAvailable = false;
	};

	// ---------------------------------------------------------------------------

	class FSemanticSearchCBOverride : public IAssetSearchOverride
	{
	public:
		virtual TSharedRef<ICBSearchOverrideInstance> MakePerViewOverride() const override
		{
			TSharedRef<FSemanticSearchAssetViewOverride> Instance = MakeShared<FSemanticSearchAssetViewOverride>();
			ISemanticSearchModule::OnEnabledChanged().AddSP(Instance, &FSemanticSearchAssetViewOverride::OnFeatureEnabledChanged);
			return Instance;
		}
	};

	// ---------------------------------------------------------------------------

	TSharedRef<SWidget> FSemanticSearchAssetViewOverride::GetOverrideModeToggleWidget()
	{
		return SNew(SButton)
			.Visibility_Lambda([]()
			{
				return ISemanticSearchModule::IsEnabled() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.ButtonStyle(FAppStyle::Get(), "HoverOnlyButton")
			.ContentPadding(FMargin(4.f, 0.f))
			.ToolTipText(NSLOCTEXT("SemanticSearch", "ToggleButtonTooltip", "Toggle semantic search"))
			.OnClicked_Lambda([this]()
			{
				if (!ISemanticSearchModule::IsEnabled())
				{
					return FReply::Handled();
				}
				ToggleOverride();
				bIsAIActive = IsOverrideActive();
				if (bIsAIActive)
				{
					RequestQuickFrontendListRefresh();
				}
				else
				{
					// Tile badges visibility-poll the store; clearing it hides them on next paint.
					FSearchResultScoreStore::Get().Clear();
				}
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), "SmallText")
				.Text(NSLOCTEXT("SemanticSearch", "ToggleButtonLabel", "AI"))
				.ColorAndOpacity_Lambda([this]()
				{
					return IsOverrideActive()
						? FSlateColor(FLinearColor(0.f, 0.8f, 1.f))
						: FSlateColor::UseForeground();
				})
			];
	}

} // namespace Private

// ---------------------------------------------------------------------------

void RegisterContentBrowserExtension()
{
	GIndexEnabledChangedHandle = ISemanticSearchModule::OnEnabledChanged().AddLambda([]()
	{
		++GIndexRequestRevision;
	});
	FContentBrowserModule& ContentBrowserModule =
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	const bool bRegistered = ContentBrowserModule.RegisterAssetSearchOverride(MakeUnique<Private::FSemanticSearchCBOverride>());
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	ensureMsgf(bRegistered, TEXT("SemanticSearch: failed to register asset search override — another override is already active."));
}

void UnregisterContentBrowserExtension()
{
	ISemanticSearchModule::OnEnabledChanged().Remove(GIndexEnabledChangedHandle);
	++GIndexRequestRevision;
	if (FContentBrowserModule* ContentBrowserModule = FModuleManager::GetModulePtr<FContentBrowserModule>("ContentBrowser"))
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		ContentBrowserModule->UnregisterAssetSearchOverride();
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}
}

} // namespace UE::SemanticSearch::ContentBrowser

// ---------------------------------------------------------------------------
// Index stats widget in the NavigationBar, shown alongside "X items"
// ---------------------------------------------------------------------------

static void ShowIndexingToast(const FText& Message, SNotificationItem::ECompletionState State)
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 4.0f;
	Info.bFireAndForget = true;
	if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(State);
	}
}

static FDelayedAutoRegisterHelper SemanticSearchStatsNavBarExtension(
	EDelayedRegisterRunPhase::EndOfEngineInit,
	[]
	{
		static const FName NavigationBarName("ContentBrowser.NavigationBar");
		if (UToolMenu* NavBar = UToolMenus::Get()->ExtendMenu(NavigationBarName))
		{
			FToolMenuSection& StatsSection = NavBar->FindOrAddSection(
				"SemanticSearchStats", {},
				FToolMenuInsert("AssetViewInfo", EToolMenuInsertType::After));
			StatsSection.Alignment = EToolMenuSectionAlign::Last;

			StatsSection.AddDynamicEntry(
				"SemanticSearchStatsEntry",
				FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
				{
					const UContentBrowserToolbarMenuContext* Context =
						InSection.FindContext<UContentBrowserToolbarMenuContext>();
					if (!Context || !Context->AssetView.IsValid())
					{
						return;
					}

					auto IsNotIndexing = []() -> bool
					{
						return !UE::SemanticSearch::ISemanticSearchModule::Get().GetIndexStats().bIsIndexing;
					};

					auto IndexingVisibility = []() -> EVisibility
					{
						return UE::SemanticSearch::ISemanticSearchModule::Get().GetIndexStats().bIsIndexing
							? EVisibility::Visible
							: EVisibility::Collapsed;
					};

					auto MakeRefreshButton = [](const FSlateBrush* Icon) -> TSharedRef<SWidget>
					{
						return SNew(SImage)
							.Image(Icon)
							.DesiredSizeOverride(FVector2D(12.f, 12.f));
					};

					const FSlateBrush* RefreshIcon = FAppStyle::GetBrush("SourceControl.Actions.Refresh");

					FToolMenuEntry& Entry = InSection.AddEntry(
						FToolMenuEntry::InitWidget(
							"SemanticSearchStatsEntry",
							SNew(SBox)
							.Padding(FMargin(4.f, 0.f, 4.f, 0.f))
							.Visibility_Lambda([]()
							{
								return UE::SemanticSearch::ISemanticSearchModule::IsEnabled() && UE::SemanticSearch::ContentBrowser::bIsAIActive
									? EVisibility::Visible
									: EVisibility::Collapsed;
							})
							[
								SNew(SHorizontalBox)

								// "Semantic Search Index:"
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.TextStyle(FAppStyle::Get(), "SmallText")
									.Text(NSLOCTEXT("SemanticSearch", "IndexLabel", "Semantic Search Index:"))
								]

								// "{N} indexed"
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.f, 0.f, 0.f, 0.f)
								[
									SNew(STextBlock)
									.TextStyle(FAppStyle::Get(), "SmallText")
									.Text_Lambda([]() -> FText
									{
										const int32 Count = UE::SemanticSearch::ISemanticSearchModule::Get().GetIndexStats().VectorCount;
										return FText::Format(NSLOCTEXT("SemanticSearch", "IndexedCount", "{0} indexed"), FText::AsNumber(Count));
									})
								]

								// Index-unindexed refresh icon
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.f, 0.f, 0.f, 0.f)
								[
									SNew(SHorizontalBox)
									+ SHorizontalBox::Slot()
									.AutoWidth()
									.VAlign(VAlign_Center)
									.Padding(2.f, 0.f, 0.f, 0.f)
									[
										SNew(SButton)
										.ButtonStyle(FAppStyle::Get(), "HoverOnlyButton")
										.ContentPadding(FMargin(2.f, 0.f))
										.ToolTipText(NSLOCTEXT("SemanticSearch", "IndexUnindexedTooltip", "Index all unindexed assets"))
										.IsEnabled_Lambda(IsNotIndexing)
										.OnClicked_Lambda([]()
										{
											// Flip the button to disabled immediately — the async AR enumeration
											// + ContainsAsync/IsFailedAsync filter below would otherwise leave it
											// clickable until IndexAssets' OnBatchIndexingStarted fires later.
											UE::SemanticSearch::ISemanticSearchModule::Get().SetIndexingPending();
											IAssetRegistry& AR = IAssetRegistry::GetChecked();

											// Restrict candidates to classes that actually have a processor. Enumerating
											// every asset instead gathers types nothing can index, which are neither
											// indexed nor failed, so they look permanently unindexed.
											const FARFilter SupportedFilter =
												UE::SemanticSearch::FAssetProcessorManager::Get().MakeSupportedAssetFilter();
											if (SupportedFilter.ClassPaths.IsEmpty())
											{
												UE::SemanticSearch::ISemanticSearchModule::Get().ClearIndexingPending();
												ShowIndexingToast(
													NSLOCTEXT("SemanticSearch", "NoProcessorsToast",
														"No asset processors are registered, so nothing can be indexed."),
													SNotificationItem::CS_Fail);
												return FReply::Handled();
											}

											TArray<int64> CandidateIDs;
											TMap<int64, FAssetData> IDToAsset;
											AR.EnumerateAssets(SupportedFilter, [&](const FAssetData& Asset)
											{
												if (!Asset.IsRedirector()
													&& UE::SemanticSearch::ISemanticSearchModule::IsInIndexedFolder(Asset))
												{
													int64 ID = UE::SemanticSearch::GetAssetIndexID(Asset);
													CandidateIDs.Add(ID);
													IDToAsset.Add(ID, Asset);
												}
												return true;
											});

											// Filter to IDs that are neither already indexed nor in the failed set
											// (failed assets have their own "Retry failed" button). Otherwise the progress
											// bar total gets inflated with assets that short-circuit via DDC hits,
											// desyncing it from the CB "unindexed" counter.
											TArray<int64> CandidateIDsCopy = CandidateIDs;
											UE::SemanticSearch::FHybridSearchIndex::Get().ContainsAsync(MoveTemp(CandidateIDsCopy),
												[CandidateIDs = MoveTemp(CandidateIDs), IDToAsset = MoveTemp(IDToAsset), Revision = GIndexRequestRevision]
												(TSet<int64>&& IndexedIDs) mutable
												{
													if (!UE::SemanticSearch::ISemanticSearchModule::IsEnabled()
														|| Revision != GIndexRequestRevision)
													{
														return;
													}
													TArray<int64> RemainingIDs;
													RemainingIDs.Reserve(CandidateIDs.Num() - IndexedIDs.Num());
													for (int64 ID : CandidateIDs)
													{
														if (!IndexedIDs.Contains(ID))
														{
															RemainingIDs.Add(ID);
														}
													}

													UE::SemanticSearch::FHybridSearchIndex::Get().IsFailedAsync(RemainingIDs,
														[RemainingIDs, IDToAsset = MoveTemp(IDToAsset), Revision]
														(TSet<int64>&& FailedIDs) mutable
														{
															if (!UE::SemanticSearch::ISemanticSearchModule::IsEnabled()
																|| Revision != GIndexRequestRevision)
															{
																return;
															}
															TArray<FAssetData> AssetsToIndex;
															AssetsToIndex.Reserve(RemainingIDs.Num() - FailedIDs.Num());
															for (int64 ID : RemainingIDs)
															{
																if (FailedIDs.Contains(ID))
																{
																	continue;
																}
																if (const FAssetData* Asset = IDToAsset.Find(ID))
																{
																	AssetsToIndex.Add(*Asset);
																}
															}

															if (AssetsToIndex.IsEmpty())
															{
																UE::SemanticSearch::ISemanticSearchModule::Get().ClearIndexingPending();
																ShowIndexingToast(
																	NSLOCTEXT("SemanticSearch", "NothingToIndexToast",
																		"Semantic search index is up to date — no unindexed assets found."),
																	SNotificationItem::CS_Success);
																return;
															}

															UE::SemanticSearch::ISemanticSearchModule::Get().IndexAssets(AssetsToIndex);
														});
												});
											return FReply::Handled();
										})
										[
											MakeRefreshButton(RefreshIcon)
										]
									]
								]

								// " | {N} failed" + retry-failed refresh icon
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.f, 0.f, 0.f, 0.f)
								[
									SNew(SHorizontalBox)
									.Visibility_Lambda([]()
									{
										return UE::SemanticSearch::FHybridSearchIndex::Get().GetCachedIndexStats().FailedCount > 0
											? EVisibility::Visible
											: EVisibility::Collapsed;
									})
									+ SHorizontalBox::Slot()
									.AutoWidth()
									.VAlign(VAlign_Center)
									[
										SNew(STextBlock)
										.TextStyle(FAppStyle::Get(), "SmallText")
										.Text_Lambda([]() -> FText
										{
											const int32 Failed = UE::SemanticSearch::FHybridSearchIndex::Get().GetCachedIndexStats().FailedCount;
											return FText::Format(NSLOCTEXT("SemanticSearch", "FailedCount", "| {0} failed"), FText::AsNumber(Failed));
										})
									]
									+ SHorizontalBox::Slot()
									.AutoWidth()
									.VAlign(VAlign_Center)
									.Padding(2.f, 0.f, 0.f, 0.f)
									[
										SNew(SButton)
										.ButtonStyle(FAppStyle::Get(), "HoverOnlyButton")
										.ContentPadding(FMargin(2.f, 0.f))
										.ToolTipText(NSLOCTEXT("SemanticSearch", "RetryFailedTooltip", "Retry indexing all failed assets"))
										.IsEnabled_Lambda(IsNotIndexing)
										.OnClicked_Lambda([]()
										{
											// Flip the button to disabled immediately — IsRetryableFailedAsync
											// + IndexAssets below are async; without this the button stays
											// clickable during the spin-up window.
											UE::SemanticSearch::ISemanticSearchModule::Get().SetIndexingPending();
											IAssetRegistry& AR = IAssetRegistry::GetChecked();

											const FARFilter SupportedFilter =
												UE::SemanticSearch::FAssetProcessorManager::Get().MakeSupportedAssetFilter();
											if (SupportedFilter.ClassPaths.IsEmpty())
											{
												UE::SemanticSearch::ISemanticSearchModule::Get().ClearIndexingPending();
												ShowIndexingToast(
													NSLOCTEXT("SemanticSearch", "NoProcessorsRetryToast",
														"No asset processors are registered, so nothing can be retried."),
													SNotificationItem::CS_Fail);
												return FReply::Handled();
											}

											TArray<int64> CandidateIDs;
											TMap<int64, FAssetData> IDToAsset;
											AR.EnumerateAssets(SupportedFilter, [&](const FAssetData& Asset)
											{
												if (!Asset.IsRedirector()
													&& UE::SemanticSearch::ISemanticSearchModule::IsInIndexedFolder(Asset))
												{
													int64 ID = UE::SemanticSearch::GetAssetIndexID(Asset);
													CandidateIDs.Add(ID);
													IDToAsset.Add(ID, Asset);
												}
												return true;
											});

											// Retryable only: pre-processor failures are permanent and must not be looped back
											// into indexing (they'd just fail the same way again).
											UE::SemanticSearch::FHybridSearchIndex::Get().IsRetryableFailedAsync(MoveTemp(CandidateIDs),
												[IDToAsset = MoveTemp(IDToAsset), Revision = GIndexRequestRevision](TSet<int64>&& FailedIDs)
												{
													if (!UE::SemanticSearch::ISemanticSearchModule::IsEnabled()
														|| Revision != GIndexRequestRevision)
													{
														return;
													}
													TArray<FAssetData> AssetsToRetry;
													AssetsToRetry.Reserve(FailedIDs.Num());
													for (int64 ID : FailedIDs)
													{
														if (const FAssetData* Asset = IDToAsset.Find(ID))
														{
															AssetsToRetry.Add(*Asset);
														}
													}

													if (AssetsToRetry.IsEmpty())
													{
														UE::SemanticSearch::ISemanticSearchModule::Get().ClearIndexingPending();
														ShowIndexingToast(
															NSLOCTEXT("SemanticSearch", "NothingToRetryToast",
																"No retryable failures. The remaining failed assets are permanently ineligible (for example, they have no thumbnail)."),
															SNotificationItem::CS_Success);
														return;
													}

													UE::SemanticSearch::ISemanticSearchModule::Get().IndexAssets(AssetsToRetry);
												});
											return FReply::Handled();
										})
										[
											MakeRefreshButton(RefreshIcon)
										]
									]
								]
								// Cancel indexing button (only visible while indexing) — rightmost slot
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.f, 0.f, 0.f, 0.f)
								[
									SNew(SButton)
									.ButtonStyle(FAppStyle::Get(), "HoverOnlyButton")
									.ContentPadding(FMargin(2.f, 0.f))
									.ToolTipText(NSLOCTEXT("SemanticSearch", "CancelIndexingTooltip", "Cancel all in-flight indexing tasks and clear the queue"))
									.Visibility_Lambda(IndexingVisibility)
									.OnClicked_Lambda([]()
									{
										UE::SemanticSearch::ISemanticSearchModule::Get().CancelIndexing();
										return FReply::Handled();
									})
									[
										SNew(SImage)
										.Image(FAppStyle::GetBrush("Icons.X"))
										.DesiredSizeOverride(FVector2D(12.f, 12.f))
									]
								]
							],
							FText::GetEmpty()));
					Entry.WidgetData.StyleParams.VerticalAlignment = VAlign_Center;
				}));
		}
	});

// ---------------------------------------------------------------------------
// "Find Similar" context menu item for assets
// ---------------------------------------------------------------------------

static FDelayedAutoRegisterHelper SemanticSearchFindSimilarContextMenu(
	EDelayedRegisterRunPhase::EndOfEngineInit,
	[]
	{
		if (UToolMenu* AssetMenu = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu"))
		{
			FToolMenuSection& Section = AssetMenu->FindOrAddSection("SemanticSearchActions");
			Section.AddDynamicEntry(
				"FindSimilarEntry",
				FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
				{
					const UContentBrowserAssetContextMenuContext* Context =
						InSection.FindContext<UContentBrowserAssetContextMenuContext>();
					if (!Context || Context->SelectedAssets.Num() != 1)
					{
						return;
					}

					if (!UE::SemanticSearch::ISemanticSearchModule::IsEnabled() || !UE::SemanticSearch::ContentBrowser::bIsAIActive)
					{
						return;
					}

					const FAssetData& SelectedAsset = Context->SelectedAssets[0];
					if (UE::SemanticSearch::FHybridSearchIndex::Get().GetCachedIndexStats().VectorCount == 0)
					{
						return;
					}

					InSection.AddMenuEntry(
						"FindSimilar",
						NSLOCTEXT("SemanticSearch", "FindSimilarLabel", "Find Similar"),
						NSLOCTEXT("SemanticSearch", "FindSimilarTooltip", "Find semantically similar assets using the embedding index"),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([SelectedAsset]()
						{
							FContentBrowserModule& CBModule = FModuleManager::GetModuleChecked<FContentBrowserModule>("ContentBrowser");
							FString Command = FString::Printf(TEXT("/find-similar %s"), *SelectedAsset.GetObjectPathString());
							CBModule.Get().SetSearchText(FText::FromString(Command));
						}))
					);
				}));
		}
	});

