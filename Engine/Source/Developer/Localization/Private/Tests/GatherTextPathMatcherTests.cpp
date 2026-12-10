// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "GatherTextPathMatcher.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::GatherText::Tests
{
	/**
	 * Root shared by every filter and tested path in this file.
	 * The matcher resolves filters to absolute paths but does not touch the path passed to TestPath,
	 * so building both from one root keeps results independent of the working directory.
	 */
	static const FString& GetTestRoot()
	{
		static const FString TestRoot = FPaths::ConvertRelativePathToFull(TEXT("PathMatcherTest"));
		return TestRoot;
	}

	/** One path and the verdict the matcher is required to return for it. */
	struct FFuzzyPathMatchExpectation
	{
		FString PathToTest;
		FFuzzyPathMatcher::EPathMatch ExpectedMatch;
		const TCHAR* CaseDescription;
	};

	static const TCHAR* LexToString(const FFuzzyPathMatcher::EPathMatch Match)
	{
		switch (Match)
		{
		case FFuzzyPathMatcher::EPathMatch::Included:
			return TEXT("Included");
		case FFuzzyPathMatcher::EPathMatch::Excluded:
			return TEXT("Excluded");
		default:
			return TEXT("NoMatch");
		}
	}

	static void CheckExpectations(const FFuzzyPathMatcher& Matcher, const TConstArrayView<FFuzzyPathMatchExpectation> Expectations)
	{
		for (const FFuzzyPathMatchExpectation& Expectation : Expectations)
		{
			const FFuzzyPathMatcher::EPathMatch ActualMatch = Matcher.TestPath(Expectation.PathToTest);
			CHECK_MESSAGE(
				FString::Printf(TEXT("%s: expected %s but got %s for '%s'"),
					Expectation.CaseDescription,
					LexToString(Expectation.ExpectedMatch),
					LexToString(ActualMatch),
					*Expectation.PathToTest),
				ActualMatch == Expectation.ExpectedMatch);
		}
	}

	/** One path and the verdict the matcher is required to return for it. */
	struct FOrderedPathMatchExpectation
	{
		FString PathToTest;
		FOrderedPathMatcher::EPathMatch ExpectedMatch;
		const TCHAR* CaseDescription;
	};

	static const TCHAR* LexToString(const FOrderedPathMatcher::EPathMatch Match)
	{
		switch (Match)
		{
		case FOrderedPathMatcher::EPathMatch::Included:
			return TEXT("Included");
		case FOrderedPathMatcher::EPathMatch::Excluded:
			return TEXT("Excluded");
		default:
			return TEXT("NoMatch");
		}
	}

	static void CheckExpectations(const FOrderedPathMatcher& Matcher, const TConstArrayView<FOrderedPathMatchExpectation> Expectations)
	{
		for (const FOrderedPathMatchExpectation& Expectation : Expectations)
		{
			const FOrderedPathMatcher::EPathMatch ActualMatch = Matcher.TestPath(Expectation.PathToTest);
			CHECK_MESSAGE(
				FString::Printf(TEXT("%s: expected %s but got %s for '%s'"),
					Expectation.CaseDescription,
					LexToString(Expectation.ExpectedMatch),
					LexToString(ActualMatch),
					*Expectation.PathToTest),
				ActualMatch == Expectation.ExpectedMatch);
		}
	}

	/** One filter ParsePathFilters is required to produce, in the order it is required to appear. */
	struct FParsedFilterExpectation
	{
		FString ExpectedPattern;
		FOrderedPathMatcher::EPathFilterType ExpectedFilterType;
	};

	static const TCHAR* LexToString(const FOrderedPathMatcher::EPathFilterType FilterType)
	{
		return FilterType == FOrderedPathMatcher::EPathFilterType::Include ? TEXT("Include") : TEXT("Exclude");
	}

	static void CheckParsedFilters(
		const TConstArrayView<FString> Entries,
		const TConstArrayView<FParsedFilterExpectation> ExpectedFilters,
		const TConstArrayView<FString> ExpectedInvalidEntries = {})
	{
		TArray<FOrderedPathMatcher::FPathFilter> PathFilters;
		TArray<FString> InvalidEntries;
		FOrderedPathMatcher::FPathFilter::ParsePathFilters(Entries, PathFilters, InvalidEntries);

		REQUIRE(PathFilters.Num() == ExpectedFilters.Num());
		for (int32 FilterIndex = 0; FilterIndex < ExpectedFilters.Num(); ++FilterIndex)
		{
			const FOrderedPathMatcher::FPathFilter& PathFilter = PathFilters[FilterIndex];
			const FParsedFilterExpectation& ExpectedFilter = ExpectedFilters[FilterIndex];

			CHECK_MESSAGE(
				FString::Printf(TEXT("Filter %d: expected pattern '%s' but got '%s'"),
					FilterIndex,
					*ExpectedFilter.ExpectedPattern,
					*PathFilter.Pattern),
				PathFilter.Pattern == ExpectedFilter.ExpectedPattern);
			CHECK_MESSAGE(
				FString::Printf(TEXT("Filter %d: expected %s but got %s"),
					FilterIndex,
					LexToString(ExpectedFilter.ExpectedFilterType),
					LexToString(PathFilter.FilterType)),
				PathFilter.FilterType == ExpectedFilter.ExpectedFilterType);
		}

		REQUIRE(InvalidEntries.Num() == ExpectedInvalidEntries.Num());
		for (int32 EntryIndex = 0; EntryIndex < ExpectedInvalidEntries.Num(); ++EntryIndex)
		{
			CHECK_MESSAGE(
				FString::Printf(TEXT("Invalid entry %d: expected '%s' but got '%s'"),
					EntryIndex,
					*ExpectedInvalidEntries[EntryIndex],
					*InvalidEntries[EntryIndex]),
				InvalidEntries[EntryIndex] == ExpectedInvalidEntries[EntryIndex]);
		}
	}
}

TEST_CASE_NAMED(FFuzzyPathMatcherContentExclusionsTest, "System::Editor::Localization::FuzzyPathMatcher::ContentExclusions", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters =
	{
		TestRoot / TEXT("Content/*")
	};
	const TArray<FString> ExcludeFilters =
	{
		TestRoot / TEXT("Content/Developers/*"),
		TestRoot / TEXT("Content/L10N/*")
	};

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/UI/Menu.uasset"),                     FFuzzyPathMatcher::EPathMatch::Included, TEXT("Asset inside the included folder") },
		{ TestRoot / TEXT("Content/UI/Frontend/Widgets/Button.uasset"),  FFuzzyPathMatcher::EPathMatch::Included, TEXT("Deeply nested asset inside the included folder") },
		{ TestRoot / TEXT("Content/Root.uasset"),                        FFuzzyPathMatcher::EPathMatch::Included, TEXT("Asset directly at the root of the included folder") },
		{ TestRoot / TEXT("Content/Developers/Alice/Scratch.uasset"),    FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Asset inside the first excluded folder") },
		{ TestRoot / TEXT("Content/L10N/fr/Menu.uasset"),                FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Asset inside the second excluded folder") },
		{ TestRoot / TEXT("Content/UI/Developers/Note.uasset"),          FFuzzyPathMatcher::EPathMatch::Included, TEXT("Folder name matching an exclusion but at a different depth, so the anchored pattern misses it") },
		{ TestRoot / TEXT("ContentExtra/Menu.uasset"),                   FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Sibling folder sharing a name prefix with the included folder") },
		{ TestRoot / TEXT("Source/Runtime/Core/Foo.cpp"),                FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Path outside every filter") },
		{ TestRoot / TEXT("content/ui/menu.uasset"),                     FFuzzyPathMatcher::EPathMatch::Included, TEXT("Matching ignores case on every platform") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FFuzzyPathMatcherMultipleContentRootsTest, "System::Editor::Localization::FuzzyPathMatcher::MultipleContentRoots", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters =
	{
		TestRoot / TEXT("Content/*"),
		TestRoot / TEXT("Plugins/UILibrary/Content/*")
	};
	const TArray<FString> ExcludeFilters;

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Menu.uasset"),                       FFuzzyPathMatcher::EPathMatch::Included, TEXT("Asset under the first include") },
		{ TestRoot / TEXT("Plugins/UILibrary/Content/Button.uasset"),   FFuzzyPathMatcher::EPathMatch::Included, TEXT("Asset under the second include") },
		{ TestRoot / TEXT("Plugins/Other/Content/Button.uasset"),       FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Asset in a plugin that was never included") },
		{ TestRoot / TEXT("Plugins/Readme.md"),                         FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("File at the plugins root, above either include") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FFuzzyPathMatcherCarveOutThenReincludeTest, "System::Editor::Localization::FuzzyPathMatcher::CarveOutThenReinclude", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters =
	{
		TestRoot / TEXT("Content/*"),
		TestRoot / TEXT("Content/Restricted/Public/*")
	};
	const TArray<FString> ExcludeFilters =
	{
		TestRoot / TEXT("Content/Restricted/*")
	};

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Ambient.uasset"),                       FFuzzyPathMatcher::EPathMatch::Included, TEXT("Ordinary asset under the broad include") },
		{ TestRoot / TEXT("Content/Restricted/Secret.uasset"),             FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Asset inside the carved out folder") },
		{ TestRoot / TEXT("Content/Restricted/Public/Approved.uasset"),    FFuzzyPathMatcher::EPathMatch::Included, TEXT("Asset inside the folder carved back in beneath the exclusion") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FFuzzyPathMatcherWildcardSpansFoldersTest, "System::Editor::Localization::FuzzyPathMatcher::WildcardSpansFolders", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters;
	const TArray<FString> ExcludeFilters =
	{
		TestRoot / TEXT("Plugins/*Editor*/*")
	};

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Plugins/FX/Niagara/Source/NiagaraEditor/Private/EdGraphSchema_Niagara.cpp"), FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("A single wildcard spans several folders to reach a nested editor module") },
		{ TestRoot / TEXT("Plugins/FX/Niagara/Source/NiagaraCore/Private/Foo.cpp"),                     FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Sibling module that does not carry the matched substring") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FFuzzyPathMatcherWildcardCharactersTest, "System::Editor::Localization::FuzzyPathMatcher::WildcardCharacters", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters =
	{
		TestRoot / TEXT("Content/File?.uasset"),
		TestRoot / TEXT("Content/Exact.uasset")
	};
	const TArray<FString> ExcludeFilters;

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/File1.uasset"),      FFuzzyPathMatcher::EPathMatch::Included, TEXT("'?' standing in for a single character") },
		{ TestRoot / TEXT("Content/File.uasset"),       FFuzzyPathMatcher::EPathMatch::Included, TEXT("'?' is also allowed to stand in for nothing at all") },
		{ TestRoot / TEXT("Content/File12.uasset"),     FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("'?' never covers more than one character") },
		{ TestRoot / TEXT("Content/Exact.uasset"),      FFuzzyPathMatcher::EPathMatch::Included, TEXT("Filter without a wildcard matches the identical path") },
		{ TestRoot / TEXT("Content/Exact.uasset.bak"),  FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Filter without a wildcard is an exact match, not a prefix") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FFuzzyPathMatcherEmptyConfigurationTest, "System::Editor::Localization::FuzzyPathMatcher::EmptyConfiguration", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();
	const TArray<FString> NoFilters;

	SECTION("No filters at all")
	{
		const FFuzzyPathMatcher EmptyMatcher(NoFilters, NoFilters);

		const TArray<FFuzzyPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"), FFuzzyPathMatcher::EPathMatch::NoMatch, TEXT("Nothing is gathered when nothing is configured") }
		};

		CheckExpectations(EmptyMatcher, Expectations);
	}

	SECTION("Includes only")
	{
		const TArray<FString> IncludeFilters = { TestRoot / TEXT("Content/*") };
		const FFuzzyPathMatcher IncludeOnlyMatcher(IncludeFilters, NoFilters);

		const TArray<FFuzzyPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"),    FFuzzyPathMatcher::EPathMatch::Included, TEXT("Asset covered by the only include") },
			{ TestRoot / TEXT("Elsewhere/Menu.uasset"),  FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Unmatched asset reports NoMatch rather than Excluded") }
		};

		CheckExpectations(IncludeOnlyMatcher, Expectations);
	}

	SECTION("Excludes only")
	{
		const TArray<FString> ExcludeFilters = { TestRoot / TEXT("Content/Skip/*") };
		const FFuzzyPathMatcher ExcludeOnlyMatcher(NoFilters, ExcludeFilters);

		const TArray<FFuzzyPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Skip/Menu.uasset"),  FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Asset covered by the only exclude") },
			{ TestRoot / TEXT("Content/Keep/Menu.uasset"),  FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Asset outside the only exclude is still not gathered") },
			{ TEXT(""),                                     FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Empty path is handled without matching anything") }
		};

		CheckExpectations(ExcludeOnlyMatcher, Expectations);
	}
}

TEST_CASE_NAMED(FFuzzyPathMatcherAbsolutePathRequirementTest, "System::Editor::Localization::FuzzyPathMatcher::AbsolutePathRequirement", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();
	const TArray<FString> NoFilters;

	SECTION("Tested paths are compared verbatim")
	{
		const TArray<FString> AbsoluteIncludeFilters = { TestRoot / TEXT("Content/*") };
		const FFuzzyPathMatcher AbsoluteFilterMatcher(AbsoluteIncludeFilters, NoFilters);

		const TArray<FFuzzyPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"),  FFuzzyPathMatcher::EPathMatch::Included, TEXT("Absolute path matches the resolved filter") },
			{ TEXT("Content/Menu.uasset"),             FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Relative path is never resolved, so it cannot match an absolute filter") }
		};

		CheckExpectations(AbsoluteFilterMatcher, Expectations);
	}

	SECTION("Relative filters resolve against the working directory")
	{
		const TArray<FString> RelativeIncludeFilters = { TEXT("PathMatcherTest/Content/*") };
		const FFuzzyPathMatcher RelativeFilterMatcher(RelativeIncludeFilters, NoFilters);

		const TArray<FFuzzyPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"),               FFuzzyPathMatcher::EPathMatch::Included, TEXT("Relative filter resolves to the same root the probe was built from") },
			{ TEXT("PathMatcherTest/Content/Menu.uasset"),     FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Identical relative text does not match once the filter has been resolved") }
		};

		CheckExpectations(RelativeFilterMatcher, Expectations);
	}
}

TEST_CASE_NAMED(FFuzzyPathMatcherBareWildcardMatchesEverythingTest, "System::Editor::Localization::FuzzyPathMatcher::BareWildcardMatchesEverything", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters = { TEXT("*") };
	const TArray<FString> ExcludeFilters;

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Menu.uasset"),         FFuzzyPathMatcher::EPathMatch::Included, TEXT("A bare wildcard filter matches every path") },
		{ TestRoot / TEXT("Source/Runtime/Core/Foo.cpp"), FFuzzyPathMatcher::EPathMatch::Included, TEXT("A bare wildcard filter still matches without indexing past the chopped pattern") }
	};

	CheckExpectations(Matcher, Expectations);
}

// The tests below pin behaviour that is known to be wrong. The matcher merges includes and
// exclusions into one list ordered by wildcard count then depth, so the more specific pattern wins
// regardless of which kind it is and regardless of the order the author wrote them in. Locking the
// current verdicts in means the replacement matcher's behaviour change shows up as a test diff.

TEST_CASE_NAMED(FFuzzyPathMatcherNestedIncludeDefeatsParentExclusionTest, "System::Editor::Localization::FuzzyPathMatcher::NestedIncludeDefeatsParentExclusion", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters =
	{
		TestRoot / TEXT("Plugins/GameFeatures/MyFolder/MyPlugin/*")
	};
	const TArray<FString> ExcludeFilters =
	{
		TestRoot / TEXT("Plugins/GameFeatures/MyFolder/*")
	};

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Plugins/GameFeatures/MyFolder/MyPlugin/Widget.uasset"),     FFuzzyPathMatcher::EPathMatch::Included, TEXT("Nested include defeats the exclusion covering its parent folder") },
		{ TestRoot / TEXT("Plugins/GameFeatures/MyFolder/OtherPlugin/Widget.uasset"),  FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Sibling with no nested include is excluded as the author intended") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FFuzzyPathMatcherWildcardCountDefeatsSpecificityTest, "System::Editor::Localization::FuzzyPathMatcher::WildcardCountDefeatsSpecificity", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters =
	{
		TestRoot / TEXT("Plugins/*")
	};
	const TArray<FString> ExcludeFilters =
	{
		TestRoot / TEXT("Plugins/*Editor*/*")
	};

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Plugins/FX/Niagara/Source/NiagaraEditor/Private/Foo.cpp"),  FFuzzyPathMatcher::EPathMatch::Included, TEXT("Deeper exclusion loses because each extra wildcard outweighs any depth difference") },
		{ TestRoot / TEXT("Content/Foo.cpp"),                                          FFuzzyPathMatcher::EPathMatch::NoMatch,  TEXT("Path outside both filters") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FFuzzyPathMatcherExactPathBeatsSubtreeFilterTest, "System::Editor::Localization::FuzzyPathMatcher::ExactPathBeatsSubtreeFilter", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	SECTION("Wildcard-free include defeats a subtree exclusion")
	{
		const TArray<FString> IncludeFilters = { TestRoot / TEXT("Content/Special/Deep/Exact.uasset") };
		const TArray<FString> ExcludeFilters = { TestRoot / TEXT("Content/*") };

		const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

		const TArray<FFuzzyPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Special/Deep/Exact.uasset"),  FFuzzyPathMatcher::EPathMatch::Included, TEXT("One hardcoded file path punches through a whole-subtree exclusion") },
			{ TestRoot / TEXT("Content/Other.uasset"),               FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Everything else in the subtree is still excluded") }
		};

		CheckExpectations(Matcher, Expectations);
	}

	SECTION("Wildcard-free exclusion defeats a subtree include")
	{
		const TArray<FString> IncludeFilters = { TestRoot / TEXT("Content/*") };
		const TArray<FString> ExcludeFilters = { TestRoot / TEXT("Content/Special/Deep/Exact.uasset") };

		const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

		const TArray<FFuzzyPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Special/Deep/Exact.uasset"),  FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Mirror case: the wildcard-free filter wins whichever kind it is") },
			{ TestRoot / TEXT("Content/Other.uasset"),               FFuzzyPathMatcher::EPathMatch::Included, TEXT("Rest of the subtree is unaffected") }
		};

		CheckExpectations(Matcher, Expectations);
	}
}

TEST_CASE_NAMED(FFuzzyPathMatcherAuthoringOrderIsIgnoredTest, "System::Editor::Localization::FuzzyPathMatcher::AuthoringOrderIsIgnored", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> ExcludeFilters =
	{
		TestRoot / TEXT("Content/Middle/*")
	};

	const TArray<FString> IncludeFiltersAsWritten =
	{
		TestRoot / TEXT("Content/*"),
		TestRoot / TEXT("Content/Middle/Inner/*")
	};
	const TArray<FString> IncludeFiltersReversed =
	{
		TestRoot / TEXT("Content/Middle/Inner/*"),
		TestRoot / TEXT("Content/*")
	};

	const FFuzzyPathMatcher MatcherAsWritten(IncludeFiltersAsWritten, ExcludeFilters);
	const FFuzzyPathMatcher MatcherReversed(IncludeFiltersReversed, ExcludeFilters);

	const TArray<FFuzzyPathMatchExpectation> ExpectationsAsWritten =
	{
		{ TestRoot / TEXT("Content/Outer.uasset"),               FFuzzyPathMatcher::EPathMatch::Included, TEXT("As written: outer content is included") },
		{ TestRoot / TEXT("Content/Middle/Blocked.uasset"),      FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("As written: middle folder is excluded") },
		{ TestRoot / TEXT("Content/Middle/Inner/Kept.uasset"),   FFuzzyPathMatcher::EPathMatch::Included, TEXT("As written: inner folder is re-included") }
	};
	const TArray<FFuzzyPathMatchExpectation> ExpectationsReversed =
	{
		{ TestRoot / TEXT("Content/Outer.uasset"),               FFuzzyPathMatcher::EPathMatch::Included, TEXT("Reversed: same verdict, so the written order carried no meaning") },
		{ TestRoot / TEXT("Content/Middle/Blocked.uasset"),      FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Reversed: same verdict, so the written order carried no meaning") },
		{ TestRoot / TEXT("Content/Middle/Inner/Kept.uasset"),   FFuzzyPathMatcher::EPathMatch::Included, TEXT("Reversed: same verdict, so the written order carried no meaning") }
	};

	CheckExpectations(MatcherAsWritten, ExpectationsAsWritten);
	CheckExpectations(MatcherReversed, ExpectationsReversed);
}

TEST_CASE_NAMED(FFuzzyPathMatcherIdenticalPatternsFavourExclusionTest, "System::Editor::Localization::FuzzyPathMatcher::IdenticalPatternsFavourExclusion", "[EditorContext][Localization][FuzzyPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> IncludeFilters = { TestRoot / TEXT("Content/*") };
	const TArray<FString> ExcludeFilters = { TestRoot / TEXT("Content/*") };

	const FFuzzyPathMatcher Matcher(IncludeFilters, ExcludeFilters);

	// The two-array constructor admits no authoring order, so this scenario has only one input to test.
	const TArray<FFuzzyPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Menu.uasset"), FFuzzyPathMatcher::EPathMatch::Excluded, TEXT("Identical patterns resolve to the exclusion") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherContentExclusionsTest, "System::Editor::Localization::OrderedPathMatcher::ContentExclusions", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Content/Developers/*"), FOrderedPathMatcher::EPathFilterType::Exclude },
		{ TestRoot / TEXT("Content/L10N/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/UI/Menu.uasset"),                     FOrderedPathMatcher::EPathMatch::Included, TEXT("Asset inside the included folder") },
		{ TestRoot / TEXT("Content/UI/Frontend/Widgets/Button.uasset"),  FOrderedPathMatcher::EPathMatch::Included, TEXT("Deeply nested asset inside the included folder") },
		{ TestRoot / TEXT("Content/Root.uasset"),                        FOrderedPathMatcher::EPathMatch::Included, TEXT("Asset directly at the root of the included folder") },
		{ TestRoot / TEXT("Content/Developers/Alice/Scratch.uasset"),    FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Asset inside the first excluded folder") },
		{ TestRoot / TEXT("Content/L10N/fr/Menu.uasset"),                FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Asset inside the second excluded folder") },
		{ TestRoot / TEXT("Content/UI/Developers/Note.uasset"),          FOrderedPathMatcher::EPathMatch::Included, TEXT("Folder name matching an exclusion but at a different depth, so the anchored pattern misses it") },
		{ TestRoot / TEXT("ContentExtra/Menu.uasset"),                   FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Sibling folder sharing a name prefix with the included folder") },
		{ TestRoot / TEXT("Source/Runtime/Core/Foo.cpp"),                FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Path outside every filter") },
		{ TestRoot / TEXT("content/ui/menu.uasset"),                     FOrderedPathMatcher::EPathMatch::Included, TEXT("Matching ignores case on every platform") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherMultipleContentRootsTest, "System::Editor::Localization::OrderedPathMatcher::MultipleContentRoots", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Plugins/UILibrary/Content/*"), FOrderedPathMatcher::EPathFilterType::Include }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Menu.uasset"),                       FOrderedPathMatcher::EPathMatch::Included, TEXT("Asset under the first include") },
		{ TestRoot / TEXT("Plugins/UILibrary/Content/Button.uasset"),   FOrderedPathMatcher::EPathMatch::Included, TEXT("Asset under the second include") },
		{ TestRoot / TEXT("Plugins/Other/Content/Button.uasset"),       FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Asset in a plugin that was never included") },
		{ TestRoot / TEXT("Plugins/Readme.md"),                         FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("File at the plugins root, above either include") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherCarveOutThenReincludeTest, "System::Editor::Localization::OrderedPathMatcher::CarveOutThenReinclude", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Content/Restricted/*"), FOrderedPathMatcher::EPathFilterType::Exclude },
		{ TestRoot / TEXT("Content/Restricted/Public/*"), FOrderedPathMatcher::EPathFilterType::Include }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Ambient.uasset"),                       FOrderedPathMatcher::EPathMatch::Included, TEXT("Ordinary asset under the broad include") },
		{ TestRoot / TEXT("Content/Restricted/Secret.uasset"),             FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Asset inside the carved out folder") },
		{ TestRoot / TEXT("Content/Restricted/Public/Approved.uasset"),    FOrderedPathMatcher::EPathMatch::Included, TEXT("Asset inside the folder carved back in beneath the exclusion") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherWildcardSpansFoldersTest, "System::Editor::Localization::OrderedPathMatcher::WildcardSpansFolders", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TestRoot / TEXT("Plugins/*Editor*/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Plugins/FX/Niagara/Source/NiagaraEditor/Private/EdGraphSchema_Niagara.cpp"), FOrderedPathMatcher::EPathMatch::Excluded, TEXT("A single wildcard spans several folders to reach a nested editor module") },
		{ TestRoot / TEXT("Plugins/FX/Niagara/Source/NiagaraCore/Private/Foo.cpp"),                     FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Sibling module that does not carry the matched substring") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherWildcardCharactersTest, "System::Editor::Localization::OrderedPathMatcher::WildcardCharacters", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TestRoot / TEXT("Content/File?.uasset"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Content/Exact.uasset"), FOrderedPathMatcher::EPathFilterType::Include }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/File1.uasset"),      FOrderedPathMatcher::EPathMatch::Included, TEXT("'?' standing in for a single character") },
		{ TestRoot / TEXT("Content/File.uasset"),       FOrderedPathMatcher::EPathMatch::Included, TEXT("'?' is also allowed to stand in for nothing at all") },
		{ TestRoot / TEXT("Content/File12.uasset"),     FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("'?' never covers more than one character") },
		{ TestRoot / TEXT("Content/Exact.uasset"),      FOrderedPathMatcher::EPathMatch::Included, TEXT("Filter without a wildcard matches the identical path") },
		{ TestRoot / TEXT("Content/Exact.uasset.bak"),  FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Filter without a wildcard is an exact match, not a prefix") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherEmptyConfigurationTest, "System::Editor::Localization::OrderedPathMatcher::EmptyConfiguration", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	SECTION("No filters at all")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> NoFilters;
		const FOrderedPathMatcher EmptyMatcher(NoFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"), FOrderedPathMatcher::EPathMatch::NoMatch, TEXT("Nothing is gathered when nothing is configured") }
		};

		CheckExpectations(EmptyMatcher, Expectations);
	}

	SECTION("Includes only")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include }
		};
		const FOrderedPathMatcher IncludeOnlyMatcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"),    FOrderedPathMatcher::EPathMatch::Included, TEXT("Asset covered by the only include") },
			{ TestRoot / TEXT("Elsewhere/Menu.uasset"),  FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Unmatched asset reports NoMatch rather than Excluded") }
		};

		CheckExpectations(IncludeOnlyMatcher, Expectations);
	}

	SECTION("Excludes only")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TestRoot / TEXT("Content/Skip/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
		};
		const FOrderedPathMatcher ExcludeOnlyMatcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Skip/Menu.uasset"),  FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Asset covered by the only exclude") },
			{ TestRoot / TEXT("Content/Keep/Menu.uasset"),  FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Asset outside the only exclude is still not gathered") },
			{ TEXT(""),                                     FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Empty path is handled without matching anything") }
		};

		CheckExpectations(ExcludeOnlyMatcher, Expectations);
	}
}

TEST_CASE_NAMED(FOrderedPathMatcherAbsolutePathRequirementTest, "System::Editor::Localization::OrderedPathMatcher::AbsolutePathRequirement", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	SECTION("Tested paths are compared verbatim")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include }
		};
		const FOrderedPathMatcher AbsoluteFilterMatcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"),  FOrderedPathMatcher::EPathMatch::Included, TEXT("Absolute path matches the resolved filter") },
			{ TEXT("Content/Menu.uasset"),             FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Relative path is never resolved, so it cannot match an absolute filter") }
		};

		CheckExpectations(AbsoluteFilterMatcher, Expectations);
	}

	SECTION("Relative filters resolve against the working directory")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TEXT("PathMatcherTest/Content/*"), FOrderedPathMatcher::EPathFilterType::Include }
		};
		const FOrderedPathMatcher RelativeFilterMatcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"),               FOrderedPathMatcher::EPathMatch::Included, TEXT("Relative filter resolves to the same root the probe was built from") },
			{ TEXT("PathMatcherTest/Content/Menu.uasset"),     FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Identical relative text does not match once the filter has been resolved") }
		};

		CheckExpectations(RelativeFilterMatcher, Expectations);
	}
}

TEST_CASE_NAMED(FOrderedPathMatcherBareWildcardMatchesEverythingTest, "System::Editor::Localization::OrderedPathMatcher::BareWildcardMatchesEverything", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TEXT("*"), FOrderedPathMatcher::EPathFilterType::Include }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Menu.uasset"),         FOrderedPathMatcher::EPathMatch::Included, TEXT("A bare wildcard filter matches every path") },
		{ TestRoot / TEXT("Source/Runtime/Core/Foo.cpp"), FOrderedPathMatcher::EPathMatch::Included, TEXT("A bare wildcard filter still matches without indexing past the chopped pattern") }
	};

	CheckExpectations(Matcher, Expectations);
}

// The tests below assert intended behaviour. FOrderedPathMatcher resolves precedence by authored
// order rather than by wildcard count and depth, so each verdict below is the corrected one.

TEST_CASE_NAMED(FOrderedPathMatcherNestedIncludeDefeatsParentExclusionTest, "System::Editor::Localization::OrderedPathMatcher::NestedIncludeDefeatsParentExclusion", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TestRoot / TEXT("Plugins/GameFeatures/MyFolder/MyPlugin/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Plugins/GameFeatures/MyFolder/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Plugins/GameFeatures/MyFolder/MyPlugin/Widget.uasset"),     FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Exclusion authored after the nested include wins, closing the leak") },
		{ TestRoot / TEXT("Plugins/GameFeatures/MyFolder/OtherPlugin/Widget.uasset"),  FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Sibling with no nested include is excluded as the author intended") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherWildcardCountDefeatsSpecificityTest, "System::Editor::Localization::OrderedPathMatcher::WildcardCountDefeatsSpecificity", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
	{
		{ TestRoot / TEXT("Plugins/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Plugins/*Editor*/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
	};

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Plugins/FX/Niagara/Source/NiagaraEditor/Private/Foo.cpp"),  FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Exclusion authored after the broad include wins regardless of wildcard count") },
		{ TestRoot / TEXT("Content/Foo.cpp"),                                          FOrderedPathMatcher::EPathMatch::NoMatch,  TEXT("Path outside both filters") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherExactPathBeatsSubtreeFilterTest, "System::Editor::Localization::OrderedPathMatcher::ExactPathBeatsSubtreeFilter", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	SECTION("Wildcard-free include defeats a subtree exclusion")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Exclude },
			{ TestRoot / TEXT("Content/Special/Deep/Exact.uasset"), FOrderedPathMatcher::EPathFilterType::Include }
		};

		const FOrderedPathMatcher Matcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Special/Deep/Exact.uasset"),  FOrderedPathMatcher::EPathMatch::Included, TEXT("Include authored last punches through the earlier subtree exclusion") },
			{ TestRoot / TEXT("Content/Other.uasset"),               FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Everything else in the subtree is still excluded") }
		};

		CheckExpectations(Matcher, Expectations);
	}

	SECTION("Wildcard-free exclusion defeats a subtree include")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include },
			{ TestRoot / TEXT("Content/Special/Deep/Exact.uasset"), FOrderedPathMatcher::EPathFilterType::Exclude }
		};

		const FOrderedPathMatcher Matcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Special/Deep/Exact.uasset"),  FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Mirror case: whichever filter is authored last wins") },
			{ TestRoot / TEXT("Content/Other.uasset"),               FOrderedPathMatcher::EPathMatch::Included, TEXT("Rest of the subtree is unaffected") }
		};

		CheckExpectations(Matcher, Expectations);
	}
}

TEST_CASE_NAMED(FOrderedPathMatcherAuthoringOrderDecidesVerdictTest, "System::Editor::Localization::OrderedPathMatcher::AuthoringOrderDecidesVerdict", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FOrderedPathMatcher::FPathFilter> PathFiltersAsWritten =
	{
		{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Content/Middle/*"), FOrderedPathMatcher::EPathFilterType::Exclude },
		{ TestRoot / TEXT("Content/Middle/Inner/*"), FOrderedPathMatcher::EPathFilterType::Include }
	};
	const TArray<FOrderedPathMatcher::FPathFilter> PathFiltersReversed =
	{
		{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Content/Middle/Inner/*"), FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Content/Middle/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
	};

	const FOrderedPathMatcher MatcherAsWritten(PathFiltersAsWritten);
	const FOrderedPathMatcher MatcherReversed(PathFiltersReversed);

	const TArray<FOrderedPathMatchExpectation> ExpectationsAsWritten =
	{
		{ TestRoot / TEXT("Content/Outer.uasset"),               FOrderedPathMatcher::EPathMatch::Included, TEXT("As written: outer content is included") },
		{ TestRoot / TEXT("Content/Middle/Blocked.uasset"),      FOrderedPathMatcher::EPathMatch::Excluded, TEXT("As written: middle folder is excluded") },
		{ TestRoot / TEXT("Content/Middle/Inner/Kept.uasset"),   FOrderedPathMatcher::EPathMatch::Included, TEXT("As written: the reinclude is authored last, so it wins") }
	};
	const TArray<FOrderedPathMatchExpectation> ExpectationsReversed =
	{
		{ TestRoot / TEXT("Content/Outer.uasset"),               FOrderedPathMatcher::EPathMatch::Included, TEXT("Reversed: outer content is unaffected") },
		{ TestRoot / TEXT("Content/Middle/Blocked.uasset"),      FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Reversed: middle folder is still excluded") },
		{ TestRoot / TEXT("Content/Middle/Inner/Kept.uasset"),   FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Reversed: the exclusion is now authored last, so the verdict flips") }
	};

	CheckExpectations(MatcherAsWritten, ExpectationsAsWritten);
	CheckExpectations(MatcherReversed, ExpectationsReversed);
}

TEST_CASE_NAMED(FOrderedPathMatcherLastAuthoredEntryWinsTest, "System::Editor::Localization::OrderedPathMatcher::LastAuthoredEntryWins", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	SECTION("Exclusion authored last")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include },
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
		};

		const FOrderedPathMatcher Matcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"), FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Identical patterns: whichever is authored last wins") }
		};

		CheckExpectations(Matcher, Expectations);
	}

	SECTION("Include authored last")
	{
		const TArray<FOrderedPathMatcher::FPathFilter> PathFilters =
		{
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Exclude },
			{ TestRoot / TEXT("Content/*"), FOrderedPathMatcher::EPathFilterType::Include }
		};

		const FOrderedPathMatcher Matcher(PathFilters);

		const TArray<FOrderedPathMatchExpectation> Expectations =
		{
			{ TestRoot / TEXT("Content/Menu.uasset"), FOrderedPathMatcher::EPathMatch::Included, TEXT("Mirror case: whichever is authored last wins") }
		};

		CheckExpectations(Matcher, Expectations);
	}
}

TEST_CASE_NAMED(FOrderedPathMatcherParsePathFiltersSigilStrippingTest, "System::Editor::Localization::OrderedPathMatcher::ParsePathFiltersSigilStripping", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	SECTION("Only the leading character is consumed, so a drive letter survives")
	{
		const TArray<FString> Entries =
		{
			TEXT("+C:/Foo/*"),
			TEXT("-C:/Foo/Bar/*")
		};
		const TArray<FParsedFilterExpectation> ExpectedFilters =
		{
			{ TEXT("C:/Foo/*"),     FOrderedPathMatcher::EPathFilterType::Include },
			{ TEXT("C:/Foo/Bar/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
		};

		CheckParsedFilters(Entries, ExpectedFilters);
	}

	SECTION("A pattern is free to carry a further sigil or an unexpanded path token")
	{
		const TArray<FString> Entries =
		{
			TEXT("+-Ambiguous/*"),
			TEXT("-+Ambiguous/*"),
			TEXT("+%LOCENGINEROOT%Source/*")
		};
		const TArray<FParsedFilterExpectation> ExpectedFilters =
		{
			{ TEXT("-Ambiguous/*"),             FOrderedPathMatcher::EPathFilterType::Include },
			{ TEXT("+Ambiguous/*"),             FOrderedPathMatcher::EPathFilterType::Exclude },
			{ TEXT("%LOCENGINEROOT%Source/*"),  FOrderedPathMatcher::EPathFilterType::Include }
		};

		CheckParsedFilters(Entries, ExpectedFilters);
	}
}

TEST_CASE_NAMED(FOrderedPathMatcherParsePathFiltersMissingSigilTest, "System::Editor::Localization::OrderedPathMatcher::ParsePathFiltersMissingSigil", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const TArray<FString> Entries =
	{
		TEXT("+Content/*"),
		TEXT("Content/Developers/*"),
		TEXT("*/NoRedist/*"),
		TEXT("-Content/L10N/*")
	};
	const TArray<FParsedFilterExpectation> ExpectedFilters =
	{
		{ TEXT("Content/*"),      FOrderedPathMatcher::EPathFilterType::Include },
		{ TEXT("Content/L10N/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
	};
	const TArray<FString> ExpectedInvalidEntries =
	{
		TEXT("Content/Developers/*"),
		TEXT("*/NoRedist/*")
	};

	CheckParsedFilters(Entries, ExpectedFilters, ExpectedInvalidEntries);
}

TEST_CASE_NAMED(FOrderedPathMatcherParsePathFiltersEmptyPatternTest, "System::Editor::Localization::OrderedPathMatcher::ParsePathFiltersEmptyPattern", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	// FPathFilter's constructor asserts on an empty pattern, so parsing has to reject these first.
	SECTION("A bare sigil carries no pattern")
	{
		const TArray<FString> Entries = { TEXT("+"), TEXT("-") };
		const TArray<FString> ExpectedInvalidEntries = { TEXT("+"), TEXT("-") };

		CheckParsedFilters(Entries, {}, ExpectedInvalidEntries);
	}

	SECTION("An empty entry is rejected before its first character is read")
	{
		const TArray<FString> Entries =
		{
			TEXT("+Content/*"),
			TEXT(""),
			TEXT("-Content/L10N/*")
		};
		const TArray<FParsedFilterExpectation> ExpectedFilters =
		{
			{ TEXT("Content/*"),      FOrderedPathMatcher::EPathFilterType::Include },
			{ TEXT("Content/L10N/*"), FOrderedPathMatcher::EPathFilterType::Exclude }
		};
		const TArray<FString> ExpectedInvalidEntries = { TEXT("") };

		CheckParsedFilters(Entries, ExpectedFilters, ExpectedInvalidEntries);
	}
}

TEST_CASE_NAMED(FOrderedPathMatcherParsePathFiltersConfigOrderTest, "System::Editor::Localization::OrderedPathMatcher::ParsePathFiltersConfigOrder", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	const FString& TestRoot = GetTestRoot();

	const TArray<FString> AuthoredEntries =
	{
		TEXT("+") + (TestRoot / TEXT("Content/*")),
		TEXT("-") + (TestRoot / TEXT("Content/Middle/*")),
		TEXT("+") + (TestRoot / TEXT("Content/Middle/Inner/*"))
	};

	FConfigFile ConfigFile;
	ConfigFile.SetArray(TEXT("GatherTextStep0"), TEXT("PathFilters"), AuthoredEntries);

	TArray<FString> ReadEntries;
	ConfigFile.GetArray(TEXT("GatherTextStep0"), TEXT("PathFilters"), ReadEntries);

	CHECK_MESSAGE(
		TEXT("A config read has to preserve authored order, because the last matching filter decides the verdict"),
		ReadEntries == AuthoredEntries);

	const TArray<FParsedFilterExpectation> ExpectedFilters =
	{
		{ TestRoot / TEXT("Content/*"),              FOrderedPathMatcher::EPathFilterType::Include },
		{ TestRoot / TEXT("Content/Middle/*"),       FOrderedPathMatcher::EPathFilterType::Exclude },
		{ TestRoot / TEXT("Content/Middle/Inner/*"), FOrderedPathMatcher::EPathFilterType::Include }
	};

	CheckParsedFilters(ReadEntries, ExpectedFilters);

	TArray<FOrderedPathMatcher::FPathFilter> PathFilters;
	TArray<FString> InvalidEntries;
	FOrderedPathMatcher::FPathFilter::ParsePathFilters(ReadEntries, PathFilters, InvalidEntries);

	const FOrderedPathMatcher Matcher(PathFilters);

	const TArray<FOrderedPathMatchExpectation> Expectations =
	{
		{ TestRoot / TEXT("Content/Outer.uasset"),              FOrderedPathMatcher::EPathMatch::Included, TEXT("Broad include authored first still covers the outer folder") },
		{ TestRoot / TEXT("Content/Middle/Blocked.uasset"),     FOrderedPathMatcher::EPathMatch::Excluded, TEXT("Exclusion authored second carves out the middle folder") },
		{ TestRoot / TEXT("Content/Middle/Inner/Kept.uasset"),  FOrderedPathMatcher::EPathMatch::Included, TEXT("Reinclude authored last wins, which only holds if the config read kept the order") }
	};

	CheckExpectations(Matcher, Expectations);
}

TEST_CASE_NAMED(FOrderedPathMatcherParsePathFiltersResetsOutputTest, "System::Editor::Localization::OrderedPathMatcher::ParsePathFiltersResetsOutput", "[EditorContext][Localization][OrderedPathMatcher]")
{
	using namespace UE::GatherText::Tests;

	TArray<FOrderedPathMatcher::FPathFilter> PathFilters;
	PathFilters.Emplace(TEXT("Stale/Include/*"), FOrderedPathMatcher::EPathFilterType::Include);

	TArray<FString> InvalidEntries = { TEXT("StaleEntry") };

	const TArray<FString> Entries =
	{
		TEXT("+Content/*"),
		TEXT("Content/NoSigil/*")
	};
	FOrderedPathMatcher::FPathFilter::ParsePathFilters(Entries, PathFilters, InvalidEntries);

	REQUIRE(PathFilters.Num() == 1);
	CHECK(PathFilters[0].Pattern == TEXT("Content/*"));

	REQUIRE(InvalidEntries.Num() == 1);
	CHECK(InvalidEntries[0] == TEXT("Content/NoSigil/*"));
}

#endif // WITH_TESTS
