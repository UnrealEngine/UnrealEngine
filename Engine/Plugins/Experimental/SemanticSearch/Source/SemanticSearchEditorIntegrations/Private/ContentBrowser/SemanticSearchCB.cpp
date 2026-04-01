// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContentBrowser/SemanticSearchCB.h"

#include "AssetProcessorManager.h"
#include "AssetViewTypes.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "ContentBrowserModule.h"
#include "Experimental/ContentBrowserSearchOverride.h"
#include "ISemanticSearchModule.h"
#include "Input/Reply.h"
#include "Interfaces/IEmbeddingProvider.h"
#include "Math/UnrealMathUtility.h"
#include "Math/VectorRegister.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogSemanticSearchCB, Log, All);

namespace UE::SemanticSearch::ContentBrowser
{
namespace Private
{
	using namespace UE::Editor::ContentBrowser::Extension;
	using namespace UE::SemanticSearch;

	static float CosineSimilarity(const TArray<float>& A, const TArray<float>& B)
	{
		if (A.Num() != B.Num() || A.IsEmpty())
		{
			return 0.f;
		}

		const int32 Num = A.Num();
		const float* __restrict DataA = A.GetData();
		const float* __restrict DataB = B.GetData();

		// Process 4 floats per iteration using SIMD fused multiply-add.
		VectorRegister4Float VecDot  = VectorZeroFloat();
		VectorRegister4Float VecNormA = VectorZeroFloat();
		VectorRegister4Float VecNormB = VectorZeroFloat();

		const int32 NumVec = Num & ~3;
		for (int32 i = 0; i < NumVec; i += 4)
		{
			const VectorRegister4Float VA = VectorLoad(DataA + i);
			const VectorRegister4Float VB = VectorLoad(DataB + i);
			VecDot   = VectorMultiplyAdd(VA, VB, VecDot);
			VecNormA = VectorMultiplyAdd(VA, VA, VecNormA);
			VecNormB = VectorMultiplyAdd(VB, VB, VecNormB);
		}

		// Horizontal sum: add pairs, then add the two pair results.
		auto HSum = [](VectorRegister4Float V) -> float
		{
			VectorRegister4Float Shuf = VectorSwizzle(V, 2, 3, 0, 1);
			VectorRegister4Float Sum  = VectorAdd(V, Shuf);
			Shuf = VectorSwizzle(Sum, 1, 0, 3, 2);
			Sum  = VectorAdd(Sum, Shuf);
			return VectorGetComponent(Sum, 0);
		};

		float Dot  = HSum(VecDot);
		float NormA = HSum(VecNormA);
		float NormB = HSum(VecNormB);

		// Scalar tail for dimensions not divisible by 4.
		for (int32 i = NumVec; i < Num; ++i)
		{
			Dot   += DataA[i] * DataB[i];
			NormA += DataA[i] * DataA[i];
			NormB += DataB[i] * DataB[i];
		}

		const float Denom = FMath::Sqrt(NormA) * FMath::Sqrt(NormB);
		return Denom > UE_SMALL_NUMBER ? Dot / Denom : 0.f;
	}

	// ---------------------------------------------------------------------------

	class FSemanticSearchAssetViewOverride : public ICBSearchOverrideInstance, public TSharedFromThis<FSemanticSearchAssetViewOverride>
	{
	public:
		virtual TSharedRef<SWidget> GetOverrideModeToggleWidget() override;

		virtual bool HasPendingResults() const override { return bHasInFlightRequest; }

		virtual void OnSearchTextChanged(const FText& NewText) override {}

		virtual void OnSearchTextCommitted(const FText& NewText, ETextCommit::Type) override
		{
			if (NewText.EqualTo(ActiveQuery))
			{
				return;
			}

			RequestQuickFrontendListRefresh();
			ActiveQuery = NewText;
		}

		virtual void OnItemsAvailable(TArrayView<const TSharedPtr<FAssetViewItem>> Items) override
		{
			CurrentItems.Append(Items);

			if (Items.IsEmpty())
			{
				return;
			}

			if (ActiveQuery.IsEmpty())
			{
				PublishPassThrough();
			}
			else if (bHasActiveResults)
			{
				PublishMatchingItems();
			}
		}

		virtual void SortItemList(TArrayView<TSharedPtr<FAssetViewItem>> Items) override
		{

		}

	protected:

		// Incrementing the epoch silently invalidates all in-flight callbacks:
		// every async job captures the epoch at launch and bails if it has changed.
		// All epoch reads/writes happen inside AsyncTask(GameThread), so the game
		// thread is the sole synchronization point — no atomics required.
		virtual void OnFilteringResetImplementation() override
		{
			++ActiveEpoch;
			bHasInFlightRequest = false;
			CurrentItems.Reset();
			bHasActiveResults = false;

			if (ActiveQuery.IsEmpty())
			{
				SetUserSearching(false);
				bHasActiveResults = false;
				return;
			}
			else
			{
				SetUserSearching(true);
				SubmitQueryAsync(ActiveQuery.ToString());
			}
		}

	private:

		// Bumps the epoch (invalidating any previous query's callbacks) and launches
		// an async embedding request for the query text.
		void SubmitQueryAsync(FString QueryText)
		{
			TSharedPtr<IEmbeddingProvider> Provider = ISemanticSearchModule::Get().GetEmbeddingProvider();
			if (!Provider)
			{
				UE_LOG(LogSemanticSearchCB, Warning, TEXT("No embedding provider registered."));
				return;
			}

			++ActiveEpoch;
			bHasInFlightRequest = true;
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
						Self->OnQueryEmbeddingReady(MoveTemp(Response.Embedding), Epoch);
					}
					else
					{
						UE_LOG(LogSemanticSearchCB, Warning, TEXT("Query embedding failed: %s"), *Response.ErrorMessage);
						Self->bHasInFlightRequest = false;
					}
				});
			}, nullptr);
		}

		void OnQueryEmbeddingReady(TArray<float> QueryEmbedding, uint32 Epoch)
		{
			if (CurrentItems.IsEmpty())
			{
				bHasInFlightRequest = false;
				return;
			}

			// Shared embedding avoids copying the query vector once per item callback.
			TSharedRef<const TArray<float>> SharedQuery = MakeShared<const TArray<float>>(MoveTemp(QueryEmbedding));

			using FScoreEntry = TPair<TSharedPtr<FAssetViewItem>, float>;
			TSharedRef<TArray<FScoreEntry>> Scores = MakeShared<TArray<FScoreEntry>>();
			TSharedRef<int32> Countdown = MakeShared<int32>(CurrentItems.Num());

			TWeakPtr<FSemanticSearchAssetViewOverride> WeakSelf = AsShared();

			for (const TSharedPtr<FAssetViewItem>& Item : CurrentItems)
			{
				FAssetData AssetData;
				if (!Item->GetItem().Legacy_TryGetAssetData(AssetData))
				{
					if (--(*Countdown) == 0)
					{
						PublishScores(MoveTemp(*Scores));
					}
					continue;
				}

				FAssetProcessorManager::Get().GetEmbeddingData(AssetData,
					[WeakSelf, Epoch, Countdown, Scores, SharedQuery, Item]
					(FAssetEmbeddingResult&& Result, FString&& Error) mutable
				{
					AsyncTask(ENamedThreads::GameThread,
						[WeakSelf, Epoch, Countdown, Scores, SharedQuery, Item,
						 Result = MoveTemp(Result), Error = MoveTemp(Error)]() mutable
					{
						TSharedPtr<FSemanticSearchAssetViewOverride> Self = WeakSelf.Pin();
						if (!Self || Self->ActiveEpoch != Epoch)
						{
							return;
						}

						if (Error.IsEmpty() && !Result.Embedding.IsEmpty())
						{
							const float Similarity = CosineSimilarity(*SharedQuery, Result.Embedding);
							Scores->Add({Item, Similarity});
						}

						if (--(*Countdown) == 0)
						{
							Self->PublishScores(MoveTemp(*Scores));
						}
					});
				});
			}
		}

		void PublishScores(TArray<TPair<TSharedPtr<FAssetViewItem>, float>>&& Scores)
		{
			Scores.Sort([](const TPair<TSharedPtr<FAssetViewItem>, float>& A,
			               const TPair<TSharedPtr<FAssetViewItem>, float>& B)
			{
				return A.Value > B.Value;
			});

			LastMatchedItems.Reset(Scores.Num());
			for (auto& [Item, Score] : Scores)
			{
				LastMatchedItems.Add(MoveTemp(Item));
			}

			bHasInFlightRequest = false;
			bHasActiveResults = true;
			PublishMatchingItems();
		}

		void PublishMatchingItems()
		{
			PublishResults(MakeArrayView(LastMatchedItems));
		}

		// When no query is active, surface every item that has asset data.
		// Folder items and other non-asset entries are excluded.
		void PublishPassThrough()
		{
			TArray<TSharedPtr<FAssetViewItem>> PassedItems;
			PassedItems.Reserve(CurrentItems.Num());
			for (const TSharedPtr<FAssetViewItem>& Item : CurrentItems)
			{
				FAssetData AssetData;
				if (Item->GetItem().Legacy_TryGetAssetData(AssetData))
				{
					PassedItems.Add(Item);
				}
			}
			PublishResults(MakeArrayView(PassedItems));
		}

		FText ActiveQuery;
		TArray<TSharedPtr<FAssetViewItem>> CurrentItems;
		TArray<TSharedPtr<FAssetViewItem>> LastMatchedItems;
		uint32 ActiveEpoch = 0;
		bool bHasInFlightRequest = false;
		bool bHasActiveResults = false;
	};

	// ---------------------------------------------------------------------------

	class FSemanticSearchCBOverride : public IAssetSearchOverride
	{
	public:
		virtual TSharedRef<ICBSearchOverrideInstance> MakePerViewOverride() const override
		{
			return MakeShared<FSemanticSearchAssetViewOverride>();
		}
	};

	// ---------------------------------------------------------------------------

	TSharedRef<SWidget> FSemanticSearchAssetViewOverride::GetOverrideModeToggleWidget()
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "HoverOnlyButton")
			.ContentPadding(FMargin(4.f, 0.f))
			.ToolTipText(NSLOCTEXT("SemanticSearch", "ToggleButtonTooltip", "Toggle semantic search"))
			.OnClicked_Lambda([this]()
			{
				ToggleOverride();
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
	FContentBrowserModule& ContentBrowserModule =
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	const bool bRegistered = ContentBrowserModule.RegisterAssetSearchOverride(MakeUnique<Private::FSemanticSearchCBOverride>());
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	ensureMsgf(bRegistered, TEXT("SemanticSearch: failed to register asset search override — another override is already active."));
}

void UnregisterContentBrowserExtension()
{
	if (FContentBrowserModule* ContentBrowserModule = FModuleManager::GetModulePtr<FContentBrowserModule>("ContentBrowser"))
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		ContentBrowserModule->UnregisterAssetSearchOverride();
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}
}

} // namespace UE::SemanticSearch::ContentBrowser
