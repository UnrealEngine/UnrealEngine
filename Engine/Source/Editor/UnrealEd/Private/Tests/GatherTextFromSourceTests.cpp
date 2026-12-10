// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Commandlets/GatherTextFromSourceCommandlet.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GatherTextPathMatcher.h"
#include "Misc/Paths.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::GatherTextFromSource::Tests
{
	static TArray<FString> NormalizeFilters(TArray<FString> IncludePathFilters)
	{
		UGatherTextFromSourceCommandlet::NormalizeIncludePathFilters(IncludePathFilters);
		return IncludePathFilters;
	}
}

TEST_CASE_NAMED(FGatherTextFromSourceScanRootTrailingSlashTest, "System::Editor::Localization::GatherTextFromSource::ScanRootTrailingSlash", "[EditorContext][Localization][GatherTextFromSource]")
{
	using namespace UE::GatherTextFromSource::Tests;

	const TArray<FString> WithTrailingSlash = UGatherTextFromSourceCommandlet::DeriveScanRootsFromIncludeFilters(NormalizeFilters(TArray<FString>{ TEXT("Source/Runtime/") }));
	const TArray<FString> WithoutTrailingSlash = UGatherTextFromSourceCommandlet::DeriveScanRootsFromIncludeFilters(NormalizeFilters(TArray<FString>{ TEXT("Source/Runtime") }));

	REQUIRE(WithTrailingSlash.Num() == 1);
	REQUIRE(WithoutTrailingSlash.Num() == 1);

	// Scan roots come back absolute, resolved against the working directory, so the expected value has
	// to go through the same conversion to stay independent of where the test runs.
	CHECK(WithTrailingSlash[0] == FPaths::ConvertRelativePathToFull(TEXT("Source/Runtime")));
	CHECK_MESSAGE(
		TEXT("A search directory has to reach the same root whether or not it was authored with a trailing slash"),
		WithTrailingSlash[0] == WithoutTrailingSlash[0]);
}

TEST_CASE_NAMED(FGatherTextFromSourceWildcardFreeIncludeTest, "System::Editor::Localization::GatherTextFromSource::WildcardFreeInclude", "[EditorContext][Localization][GatherTextFromSource]")
{
	using namespace UE::GatherTextFromSource::Tests;

	const TArray<FString> NormalizedFilters = NormalizeFilters(TArray<FString>{ TEXT("Source/Runtime") });

	REQUIRE(NormalizedFilters.Num() == 1);
	CHECK(NormalizedFilters[0] == TEXT("Source/Runtime/*"));

	// Left without the catch-all this filter takes a whole-string policy, matching the directory and no file beneath it.
	const FOrderedPathMatcher Matcher({ FOrderedPathMatcher::FPathFilter(NormalizedFilters[0], FOrderedPathMatcher::EPathFilterType::Include) });

	CHECK(Matcher.TestPath(FPaths::ConvertRelativePathToFull(TEXT("Source/Runtime/Core/Private/Misc/Paths.cpp"))) == FOrderedPathMatcher::EPathMatch::Included);

	const FOrderedPathMatcher UnnormalizedMatcher({ FOrderedPathMatcher::FPathFilter(TEXT("Source/Runtime"), FOrderedPathMatcher::EPathFilterType::Include) });

	CHECK_MESSAGE(
		TEXT("Pins the behaviour the normalization exists to prevent, so removing it fails here rather than silently gathering nothing"),
		UnnormalizedMatcher.TestPath(FPaths::ConvertRelativePathToFull(TEXT("Source/Runtime/Core/Private/Misc/Paths.cpp"))) == FOrderedPathMatcher::EPathMatch::NoMatch);
}

TEST_CASE_NAMED(FGatherTextFromSourceExactFileFilterTest, "System::Editor::Localization::GatherTextFromSource::ExactFileFilter", "[EditorContext][Localization][GatherTextFromSource]")
{
	using namespace UE::GatherTextFromSource::Tests;

	const FString ExactFilePath = TEXT("Source/Runtime/Core/Private/Misc/Paths.cpp");

	const TArray<FString> NormalizedAsInclude = NormalizeFilters(TArray<FString>{ ExactFilePath });

	REQUIRE(NormalizedAsInclude.Num() == 1);
	CHECK_MESSAGE(
		TEXT("Normalizing an exact file path turns it into a directory filter, which is why exclude filters never pass through the normalization"),
		NormalizedAsInclude[0] == ExactFilePath + TEXT("/*"));

	const FOrderedPathMatcher Matcher({ FOrderedPathMatcher::FPathFilter(ExactFilePath, FOrderedPathMatcher::EPathFilterType::Exclude) });

	CHECK(Matcher.TestPath(FPaths::ConvertRelativePathToFull(ExactFilePath)) == FOrderedPathMatcher::EPathMatch::Excluded);
	CHECK_MESSAGE(
		TEXT("An exact file exclude covers that file alone, never its directory"),
		Matcher.TestPath(FPaths::ConvertRelativePathToFull(TEXT("Source/Runtime/Core/Private/Misc/Guid.cpp"))) == FOrderedPathMatcher::EPathMatch::NoMatch);
}

TEST_CASE_NAMED(FGatherTextFromSourceBareWildcardScanRootTest, "System::Editor::Localization::GatherTextFromSource::BareWildcardScanRoot", "[EditorContext][Localization][GatherTextFromSource]")
{
	using namespace UE::GatherTextFromSource::Tests;

	// Trimming at the wildcard leaves "Source", whose parent path is empty, so the walk starts at the
	// working directory and covers the whole project. Pinned as current behaviour, not endorsed.
	const TArray<FString> ScanRoots = UGatherTextFromSourceCommandlet::DeriveScanRootsFromIncludeFilters(TArray<FString>{ TEXT("Source*") });

	REQUIRE(ScanRoots.Num() == 1);
	CHECK(ScanRoots[0] == FPaths::ConvertRelativePathToFull(TEXT("")));
}

TEST_CASE_NAMED(FGatherTextFromSourceScanRootDeduplicationTest, "System::Editor::Localization::GatherTextFromSource::ScanRootDeduplication", "[EditorContext][Localization][GatherTextFromSource]")
{
	using namespace UE::GatherTextFromSource::Tests;

	SECTION("Two filters reaching the same root are walked once")
	{
		const TArray<FString> ScanRoots = UGatherTextFromSourceCommandlet::DeriveScanRootsFromIncludeFilters(
			NormalizeFilters(TArray<FString>{ TEXT("Source/Runtime/*"), TEXT("Source/Runtime") }));

		CHECK(ScanRoots.Num() == 1);
	}

	SECTION("A nested root survives, because deduplication compares whole strings rather than containment")
	{
		const TArray<FString> ScanRoots = UGatherTextFromSourceCommandlet::DeriveScanRootsFromIncludeFilters(
			TArray<FString>{ TEXT("Source/*"), TEXT("Source/Runtime/*") });

		REQUIRE(ScanRoots.Num() == 2);
		CHECK(ScanRoots[0] == FPaths::ConvertRelativePathToFull(TEXT("Source")));
		CHECK_MESSAGE(
			TEXT("Overlapping filters cost extra traversal but never change which files match"),
			ScanRoots[1] == FPaths::ConvertRelativePathToFull(TEXT("Source/Runtime")));
	}
}

TEST_CASE_NAMED(FGatherTextFromSourceScanRootAbsoluteConversionTest, "System::Editor::Localization::GatherTextFromSource::ScanRootAbsoluteConversion", "[EditorContext][Localization][GatherTextFromSource]")
{
	using namespace UE::GatherTextFromSource::Tests;

	const FString AbsoluteRoot = FPaths::ConvertRelativePathToFull(TEXT("Source/Runtime"));

	const TArray<FString> FromRelativeFilter = UGatherTextFromSourceCommandlet::DeriveScanRootsFromIncludeFilters(TArray<FString>{ TEXT("Source/Runtime/*") });
	const TArray<FString> FromAbsoluteFilter = UGatherTextFromSourceCommandlet::DeriveScanRootsFromIncludeFilters(TArray<FString>{ AbsoluteRoot / TEXT("*") });

	REQUIRE(FromRelativeFilter.Num() == 1);
	REQUIRE(FromAbsoluteFilter.Num() == 1);

	CHECK(FromRelativeFilter[0] == AbsoluteRoot);
	CHECK(FromAbsoluteFilter[0] == AbsoluteRoot);
}

TEST_CASE_NAMED(FGatherTextFromSourceEmptyIncludeFilterTest, "System::Editor::Localization::GatherTextFromSource::EmptyIncludeFilter", "[EditorContext][Localization][GatherTextFromSource]")
{
	using namespace UE::GatherTextFromSource::Tests;

	// Combining an empty filter with the catch-all would produce a bare wildcard matching every path,
	// so an injected empty entry is left alone and stays as harmless as it is today.
	const TArray<FString> NormalizedFilters = NormalizeFilters(TArray<FString>{ TEXT(""), TEXT("Source/Runtime") });

	REQUIRE(NormalizedFilters.Num() == 2);
	CHECK(NormalizedFilters[0].IsEmpty());
	CHECK(NormalizedFilters[1] == TEXT("Source/Runtime/*"));
}

#endif // WITH_TESTS
