// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetCollection.h"
#include "IoStoreDependencyViewer.h"
#include "IoStoreLoader.h"

#include "Containers/StringConv.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"

/**
 * Unit tests for FAssetCollection covering the two invariants from CL 55220889:
 *
 *   1. Canonicalize: when two containers list the same packageId (e.g. .o.utoc
 *      and .utoc both list a package's ExportBundleData chunk), the
 *      lexicographically-last container's asset becomes the canonical entry
 *      in PackageIdToAsset. For "pakchunk0-WindowsClient.o.utoc" vs
 *      "pakchunk0-WindowsClient.utoc" the first differing character (after the
 *      shared "pakchunk0-WindowsClient." prefix) is 'o' vs 'u', and 'o' < 'u'
 *      — so ".o.utoc" sorts first. Canonicalize uses ascending sort with
 *      last-wins, which makes the .utoc variant canonical.
 *
 *   2. ComputeInclusiveSizes: when a root asset's HardDependencies target a
 *      package that exists in two containers with different Sizes, the
 *      inclusive walk resolves the dep via Root's own container first (via
 *      ContainerChunkMaps) and falls back to the canonical PackageIdToAsset
 *      only when the dep doesn't live in Root's container.
 *
 * Invoked via -TestAssetCollectionUnit on the CLI. RunTestAssetCollectionUnit
 * returns bool (true on PASS, false on FAIL); the caller maps that to the
 * process exit code. Diagnostics go to LogAssetCollectionTest.
 */

DEFINE_LOG_CATEGORY_STATIC(LogAssetCollectionTest, Log, All);

namespace AssetCollectionTest
{
	// Synth a packageId from a small integer for deterministic test inputs.
	static FPackageId MakePackageId(uint64 Value)
	{
		// FPackageId is a uint64 wrapper. Production code derives the id by
		// hashing a package path; for tests we use FromValue to inject the raw
		// uint64 directly, which keeps the ids stable across runs/platforms.
		return FPackageId::FromValue(Value);
	}

	// Build a chunkId for the package's ExportBundleData chunk — same recipe
	// the loader uses (CreatePackageDataChunkId).
	static FIoChunkId MakeChunkId(uint64 PackageIdValue)
	{
		return CreatePackageDataChunkId(MakePackageId(PackageIdValue));
	}

	// Build a single asset with a known packageId / container / size.
	static TSharedPtr<FIoStoreAssetInfo> MakeAsset(
		uint64 PackageIdValue,
		const FString& ContainerName,
		uint64 Size,
		uint64 CompressedSize)
	{
		TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
		Asset->ChunkId = MakeChunkId(PackageIdValue);
		Asset->PackageId = MakePackageId(PackageIdValue);
		Asset->ContainerName = ContainerName;
		Asset->Size = Size;
		Asset->CompressedSize = CompressedSize;
		Asset->FileName = FString::Printf(TEXT("synthetic_pkg_%llu"), PackageIdValue);
		Asset->PackageName = Asset->FileName;
		return Asset;
	}

	// Register an array of assets with the collection under the given
	// DisplayContainerName, mirroring what FContainerLoadTask::Run does.
	static void RegisterContainer(
		FAssetCollection& Collection,
		const FString& DisplayContainerName,
		TArray<TSharedPtr<FIoStoreAssetInfo>> Assets)
	{
		TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>> ChunkMap;
		ChunkMap.Reserve(Assets.Num());
		for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets)
		{
			ChunkMap.Add(Asset->ChunkId, Asset);
		}
		Collection.RegisterContainerAssets(DisplayContainerName, MoveTemp(Assets), ChunkMap);
	}

	// Find the asset for a packageId via the collection's canonical map.
	static TSharedPtr<FIoStoreAssetInfo> FindCanonicalAsset(
		const FAssetCollection& Collection,
		uint64 PackageIdValue)
	{
		const FPackageId Id = MakePackageId(PackageIdValue);
		if (const TSharedPtr<FIoStoreAssetInfo>* Found = Collection.GetPackageIdToAsset().Find(Id))
		{
			return *Found;
		}
		return nullptr;
	}

	struct FTestResult
	{
		int32 NumPassed = 0;
		int32 NumFailed = 0;

		void Report(const FString& TestName, bool bPassed, const FString& Detail = FString())
		{
			if (bPassed)
			{
				UE_LOGF(LogAssetCollectionTest, Display, "  [PASS] %ls", *TestName);
				++NumPassed;
			}
			else
			{
				UE_LOGF(LogAssetCollectionTest, Error, "  [FAIL] %ls: %ls", *TestName, *Detail);
				++NumFailed;
			}
		}
	};

	// --------------------------------------------------------------------
	// Test 1: Canonicalize picks lexicographically-last container's asset
	//
	// "pakchunk0-WindowsClient.o.utoc" sorts before "pakchunk0-WindowsClient.utoc"
	// because at the first differing character ('o' vs 'u' after the shared
	// "pakchunk0-WindowsClient." prefix) 'o' < 'u'. Ascending sort + last-wins
	// therefore makes the .utoc variant the canonical one — matching the design
	// intent of "primary container beats optional".
	// --------------------------------------------------------------------
	static void RunCanonicalizeTest(FTestResult& Result)
	{
		UE_LOGF(LogAssetCollectionTest, Display, "Test 1: Canonicalize lex-last container wins for shared packageId");

		FAssetCollection Collection;

		constexpr uint64 SharedPackageIdValue = 0xCAFEF00D'BAADBEEFULL;

		// Optional variant — sorts first alphabetically.
		TArray<TSharedPtr<FIoStoreAssetInfo>> OAssets;
		OAssets.Add(MakeAsset(SharedPackageIdValue, TEXT("pakchunk0-WindowsClient.o.utoc"), /*Size=*/100, /*CompressedSize=*/50));
		RegisterContainer(Collection, TEXT("pakchunk0-WindowsClient.o.utoc"), MoveTemp(OAssets));

		// Primary variant — sorts after .o.utoc.
		TArray<TSharedPtr<FIoStoreAssetInfo>> Assets;
		Assets.Add(MakeAsset(SharedPackageIdValue, TEXT("pakchunk0-WindowsClient.utoc"), /*Size=*/200, /*CompressedSize=*/120));
		RegisterContainer(Collection, TEXT("pakchunk0-WindowsClient.utoc"), MoveTemp(Assets));

		Collection.Canonicalize();

		TSharedPtr<FIoStoreAssetInfo> Canonical = FindCanonicalAsset(Collection, SharedPackageIdValue);
		const bool bFound = Canonical.IsValid();
		Result.Report(TEXT("Canonical entry exists"), bFound, TEXT("PackageIdToAsset.Find returned null"));
		if (!bFound) return;

		const bool bRightContainer = Canonical->ContainerName == TEXT("pakchunk0-WindowsClient.utoc");
		Result.Report(TEXT("Canonical container is the primary .utoc, not .o.utoc"),
			bRightContainer,
			FString::Printf(TEXT("got ContainerName='%s'"), *Canonical->ContainerName));

		const bool bRightSize = Canonical->Size == 200;
		Result.Report(TEXT("Canonical asset's Size matches the primary variant (200)"),
			bRightSize,
			FString::Printf(TEXT("got Size=%llu, expected 200"), Canonical->Size));
	}

	// --------------------------------------------------------------------
	// Test 2: ComputeInclusiveSizes prefers same-container variant for deps
	//
	// Root asset in container A has a HardDependency on package D. D has two
	// variants: one in A (Size 100) and one in B (Size 200). Inclusive walk
	// should pick A's variant (same container as Root) and yield
	// RootSize + 100, not RootSize + 200.
	// --------------------------------------------------------------------
	static void RunSameContainerInclusiveSizeTest(FTestResult& Result)
	{
		UE_LOGF(LogAssetCollectionTest, Display, "Test 2: ComputeInclusiveSizes prefers same-container variant of a dep");

		FAssetCollection Collection;

		constexpr uint64 RootPkg = 0x1111ULL;
		constexpr uint64 DepPkg  = 0x2222ULL;
		constexpr uint64 ASize = 1000;
		constexpr uint64 DepSizeInA = 100;
		constexpr uint64 DepSizeInB = 200;

		// Container A: holds Root (with a hard dep on DepPkg) AND a variant of DepPkg.
		TArray<TSharedPtr<FIoStoreAssetInfo>> AAssets;
		{
			TSharedPtr<FIoStoreAssetInfo> Root = MakeAsset(RootPkg, TEXT("ContainerA.utoc"), ASize, ASize);
			Root->HardDependencies.Add(FAssetDependency(MakePackageId(DepPkg), false));
			AAssets.Add(MoveTemp(Root));
			AAssets.Add(MakeAsset(DepPkg, TEXT("ContainerA.utoc"), DepSizeInA, DepSizeInA));
		}
		RegisterContainer(Collection, TEXT("ContainerA.utoc"), MoveTemp(AAssets));

		// Container B: holds another variant of DepPkg with a different Size.
		TArray<TSharedPtr<FIoStoreAssetInfo>> BAssets;
		BAssets.Add(MakeAsset(DepPkg, TEXT("ContainerB.utoc"), DepSizeInB, DepSizeInB));
		RegisterContainer(Collection, TEXT("ContainerB.utoc"), MoveTemp(BAssets));

		// Canonicalize picks B's variant for the global PackageIdToAsset (B > A
		// lexicographically). Without the same-container preference,
		// ComputeInclusiveSizes would resolve Root's dep on DepPkg via the
		// canonical entry (B's Size=200) and produce ASize + 200. With the
		// same-container preference, it picks A's Size=100 first.
		Collection.Canonicalize();
		Collection.ComputeInclusiveSizes();

		// Find Root by chunkId.
		const FIoChunkId RootChunkId = MakeChunkId(RootPkg);
		TSharedPtr<FIoStoreAssetInfo> Root;
		if (const TSharedPtr<FIoStoreAssetInfo>* Found = Collection.GetChunkIdToAsset().Find(RootChunkId))
		{
			Root = *Found;
		}
		const bool bFoundRoot = Root.IsValid();
		Result.Report(TEXT("Root asset registered"), bFoundRoot, TEXT("ChunkIdToAsset.Find returned null"));
		if (!bFoundRoot) return;

		const uint64 Expected = ASize + DepSizeInA;
		const bool bRightInclusive = Root->InclusiveSize == Expected;
		Result.Report(
			FString::Printf(TEXT("Root->InclusiveSize == %llu (same-container variant chosen)"), Expected),
			bRightInclusive,
			FString::Printf(TEXT("got InclusiveSize=%llu, expected %llu"), Root->InclusiveSize, Expected));
	}

	// --------------------------------------------------------------------
	// Test 3: ComputeInclusiveSizes falls back to canonical when the dep's
	// not in Root's container.
	// --------------------------------------------------------------------
	static void RunCrossContainerFallbackTest(FTestResult& Result)
	{
		UE_LOGF(LogAssetCollectionTest, Display, "Test 3: ComputeInclusiveSizes falls back to canonical map for cross-container deps");

		FAssetCollection Collection;

		constexpr uint64 RootPkg = 0x3333ULL;
		constexpr uint64 DepPkg  = 0x4444ULL;
		constexpr uint64 RootSize = 500;
		constexpr uint64 DepSizeInB = 80;

		// Container A: holds Root only, with a hard dep on DepPkg (which is NOT in A).
		TArray<TSharedPtr<FIoStoreAssetInfo>> AAssets;
		{
			TSharedPtr<FIoStoreAssetInfo> Root = MakeAsset(RootPkg, TEXT("ContainerA.utoc"), RootSize, RootSize);
			Root->HardDependencies.Add(FAssetDependency(MakePackageId(DepPkg), false));
			AAssets.Add(MoveTemp(Root));
		}
		RegisterContainer(Collection, TEXT("ContainerA.utoc"), MoveTemp(AAssets));

		// Container B: holds DepPkg.
		TArray<TSharedPtr<FIoStoreAssetInfo>> BAssets;
		BAssets.Add(MakeAsset(DepPkg, TEXT("ContainerB.utoc"), DepSizeInB, DepSizeInB));
		RegisterContainer(Collection, TEXT("ContainerB.utoc"), MoveTemp(BAssets));

		Collection.Canonicalize();
		Collection.ComputeInclusiveSizes();

		const FIoChunkId RootChunkId = MakeChunkId(RootPkg);
		TSharedPtr<FIoStoreAssetInfo> Root;
		if (const TSharedPtr<FIoStoreAssetInfo>* Found = Collection.GetChunkIdToAsset().Find(RootChunkId))
		{
			Root = *Found;
		}
		Result.Report(TEXT("Root asset registered"), Root.IsValid(), TEXT("ChunkIdToAsset.Find returned null"));
		if (!Root.IsValid()) return;

		const uint64 Expected = RootSize + DepSizeInB;
		const bool bRightInclusive = Root->InclusiveSize == Expected;
		Result.Report(
			FString::Printf(TEXT("Root->InclusiveSize == %llu (fell back to canonical for cross-container dep)"), Expected),
			bRightInclusive,
			FString::Printf(TEXT("got InclusiveSize=%llu, expected %llu"), Root->InclusiveSize, Expected));
	}
} // namespace AssetCollectionTest

bool RunTestAssetCollectionUnit()
{
	UE_LOGF(LogAssetCollectionTest, Display, "========================================");
	UE_LOGF(LogAssetCollectionTest, Display, "FAssetCollection unit tests");
	UE_LOGF(LogAssetCollectionTest, Display, "========================================");

	AssetCollectionTest::FTestResult Result;

	AssetCollectionTest::RunCanonicalizeTest(Result);
	AssetCollectionTest::RunSameContainerInclusiveSizeTest(Result);
	AssetCollectionTest::RunCrossContainerFallbackTest(Result);

	UE_LOGF(LogAssetCollectionTest, Display, "========================================");
	UE_LOGF(LogAssetCollectionTest, Display, "Summary: %d passed, %d failed", Result.NumPassed, Result.NumFailed);
	UE_LOGF(LogAssetCollectionTest, Display, "========================================");
	return Result.NumFailed == 0;
}
