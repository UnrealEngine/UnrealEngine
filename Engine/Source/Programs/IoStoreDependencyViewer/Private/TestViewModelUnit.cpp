// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreDependencyViewer.h"
#include "ViewerPresentation.h"

DEFINE_LOG_CATEGORY_STATIC(LogViewModelTest, Log, All);

/**
 * Unit tests for the viewer's presentation decisions, invoked via -TestViewModelUnit.
 *
 * These ran only inside Slate until ViewerPresentation was split out, so nothing exercised them.
 * Each case below states the behaviour the header's @return clauses promise, so a drift between
 * doc and code fails here rather than in review.
 */
namespace ViewModelTest
{
	using namespace IoStoreViewer;

	struct FTestResult
	{
		int32 NumPassed = 0;
		int32 NumFailed = 0;

		void Report(const FString& TestName, bool bPassed, const FString& Detail = FString())
		{
			if (bPassed)
			{
				UE_LOGF(LogViewModelTest, Display, "  [PASS] %ls", *TestName);
				++NumPassed;
			}
			else
			{
				UE_LOGF(LogViewModelTest, Error, "  [FAIL] %ls: %ls", *TestName, *Detail);
				++NumFailed;
			}
		}
	};

	TSharedPtr<FIoStoreAssetInfo> MakeAsset(const FString& FileName, uint64 PackageId, bool bOnDemand = false)
	{
		TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
		Asset->FileName = FileName;
		Asset->PackageId = PackageId != 0 ? FPackageId::FromValue(PackageId) : FPackageId();
		Asset->ContainerName = bOnDemand ? TEXT("pakchunk0-WindowsClient.uondemandtoc") : TEXT("pakchunk0-WindowsClient.utoc");
		return Asset;
	}

	void RunDisplayNameTests(FTestResult& Result)
	{
		UE_LOGF(LogViewModelTest, Display, "GetDisplayFileName");

		Result.Report(TEXT("Invalid asset gives an empty name"),
			GetDisplayFileName(nullptr, nullptr).IsEmpty());

		// Resolve-able map built first so the cases below can be made to fail if a guard is
		// removed, rather than passing because the lookup misses anyway.
		TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>> Map;
		Map.Add(FPackageId::FromValue(1234), MakeAsset(TEXT("/Game/Real/Name"), 1234));

		// Deliberately passed the populated map: this asset shares id 1234, so if the placeholder
		// check stopped working the canonical name would be returned instead of its own. Passing
		// a null map here would make the case pass either way.
		TSharedPtr<FIoStoreAssetInfo> Named = MakeAsset(TEXT("/Game/Foo/Bar"), 1234);
		Result.Report(TEXT("A real name wins over the canonical entry"),
			GetDisplayFileName(Named, &Map) == TEXT("/Game/Foo/Bar"),
			GetDisplayFileName(Named, &Map));

		// Placeholder with no map to consult: returns its own placeholder rather than empty.
		TSharedPtr<FIoStoreAssetInfo> Placeholder = MakeAsset(TEXT("Chunk_1234"), 1234);
		Result.Report(TEXT("Placeholder with a null map returns its own name"),
			GetDisplayFileName(Placeholder, nullptr) == TEXT("Chunk_1234"));

		// Placeholder resolved through the canonical variant -- the documented main case.
		Result.Report(TEXT("Placeholder resolves to the canonical variant's name"),
			GetDisplayFileName(Placeholder, &Map) == TEXT("/Game/Real/Name"),
			GetDisplayFileName(Placeholder, &Map));

		// Canonical is itself a placeholder: fall back, do not return an empty or a "Chunk_" from
		// the wrong entry.
		TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>> PlaceholderMap;
		PlaceholderMap.Add(FPackageId::FromValue(1234), MakeAsset(TEXT("Chunk_9999"), 1234));
		Result.Report(TEXT("Placeholder canonical falls back to the asset's own name"),
			GetDisplayFileName(Placeholder, &PlaceholderMap) == TEXT("Chunk_1234"),
			GetDisplayFileName(Placeholder, &PlaceholderMap));

		// An empty name is a placeholder too, per the load paths' fallback.
		TSharedPtr<FIoStoreAssetInfo> Empty = MakeAsset(FString(), 1234);
		Result.Report(TEXT("An empty name counts as a placeholder and resolves"),
			GetDisplayFileName(Empty, &Map) == TEXT("/Game/Real/Name"));

		// No canonical entry for this package id at all.
		TSharedPtr<FIoStoreAssetInfo> Missing = MakeAsset(TEXT("Chunk_5555"), 5555);
		Result.Report(TEXT("Placeholder with no canonical entry keeps its own name"),
			GetDisplayFileName(Missing, &Map) == TEXT("Chunk_5555"));

		// Invalid package id. The map is keyed by the INVALID id on purpose: with a map that only
		// holds valid ids, Find() misses regardless and the case would pass whether or not the
		// PackageId.IsValid() guard exists. Here, dropping that guard makes Find() succeed and
		// return the wrong name, so this case actually covers the guard.
		TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>> InvalidIdMap;
		InvalidIdMap.Add(FPackageId(), MakeAsset(TEXT("/Game/Must/NotBeUsed"), 0));
		TSharedPtr<FIoStoreAssetInfo> NoId = MakeAsset(TEXT("Chunk_0"), 0);
		Result.Report(TEXT("Placeholder with an invalid package id keeps its own name"),
			GetDisplayFileName(NoId, &InvalidIdMap) == TEXT("Chunk_0"),
			GetDisplayFileName(NoId, &InvalidIdMap));
	}

	void RunVariantColorTests(FTestResult& Result)
	{
		UE_LOGF(LogViewModelTest, Display, "GetContainerVariantColor");

		const FLinearColor Neutral = GetContainerVariantColor(nullptr);
		Result.Report(TEXT("Invalid asset is neutral grey"),
			Neutral.R == Neutral.G && Neutral.G == Neutral.B);

		const FLinearColor OnDemand = GetContainerVariantColor(MakeAsset(TEXT("a"), 1, /*bOnDemand*/ true));
		const FLinearColor Resident = GetContainerVariantColor(MakeAsset(TEXT("a"), 1, /*bOnDemand*/ false));
		Result.Report(TEXT("On-demand and resident tints differ"), !OnDemand.Equals(Resident));
		Result.Report(TEXT("Neither variant tint is the neutral grey"),
			!OnDemand.Equals(Neutral) && !Resident.Equals(Neutral));
	}

	void RunVariantRefreshTests(FTestResult& Result)
	{
		UE_LOGF(LogViewModelTest, Display, "DecideVariantRefresh");

		// With a selection, the mode does not matter: the lists resolve rows through the
		// preference and must be rebuilt.
		for (EGraphViewMode Mode : { EGraphViewMode::SelectedAssetDependencies,
									 EGraphViewMode::AllAssets,
									 EGraphViewMode::ContainerDependencies })
		{
			Result.Report(TEXT("A selection always rebuilds the selected asset"),
				DecideVariantRefresh(/*bHasSelection*/ true, Mode) == EVariantRefresh::SelectedAsset);
		}

		// This is the bug the old handler had: no selection in a selection-free mode did nothing.
		Result.Report(TEXT("No selection in AllAssets rebuilds the whole graph"),
			DecideVariantRefresh(false, EGraphViewMode::AllAssets) == EVariantRefresh::WholeGraph);
		Result.Report(TEXT("No selection in ContainerDependencies rebuilds the whole graph"),
			DecideVariantRefresh(false, EGraphViewMode::ContainerDependencies) == EVariantRefresh::WholeGraph);

		// The one genuine no-op: that mode draws nothing without a selection.
		Result.Report(TEXT("No selection in SelectedAssetDependencies does nothing"),
			DecideVariantRefresh(false, EGraphViewMode::SelectedAssetDependencies) == EVariantRefresh::None);
	}
}

bool RunTestViewModelUnit()
{
	UE_LOGF(LogViewModelTest, Display, "========================================");
	UE_LOGF(LogViewModelTest, Display, "Viewer presentation unit tests");
	UE_LOGF(LogViewModelTest, Display, "========================================");

	ViewModelTest::FTestResult Result;
	ViewModelTest::RunDisplayNameTests(Result);
	ViewModelTest::RunVariantColorTests(Result);
	ViewModelTest::RunVariantRefreshTests(Result);

	UE_LOGF(LogViewModelTest, Display, "========================================");
	UE_LOGF(LogViewModelTest, Display, "Summary: %d passed, %d failed", Result.NumPassed, Result.NumFailed);
	UE_LOGF(LogViewModelTest, Display, "========================================");
	return Result.NumFailed == 0;
}
