// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GatherTextPathMatcher.h"

#include "Misc/AssertionMacros.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"

FFuzzyPathMatcher::FFuzzyPath::FFuzzyPath(FString InPathFilter, const EPathType InPathType)
	: PathFilter(MoveTemp(InPathFilter))
	, PathType(InPathType)
	, PathTestPolicy(FFuzzyPathMatcher::CalculatePolicyForPath(PathFilter))
{
}

FFuzzyPathMatcher::FFuzzyPathMatcher(const TArray<FString>& InIncludePathFilters, const TArray<FString>& InExcludePathFilters)
{
	FuzzyPaths.Reserve(InIncludePathFilters.Num() + InExcludePathFilters.Num());

	for (const FString& IncludePath : InIncludePathFilters)
	{
		FuzzyPaths.Add(FFuzzyPath(FPaths::ConvertRelativePathToFull(IncludePath), EPathType::Include));
	}

	for (const FString& ExcludePath : InExcludePathFilters)
	{
		FuzzyPaths.Add(FFuzzyPath(FPaths::ConvertRelativePathToFull(ExcludePath), EPathType::Exclude));
	}

	// Sort the paths so that deeper paths with fewer wildcards appear first in the list
	FuzzyPaths.Sort([](const FFuzzyPath& PathOne, const FFuzzyPath& PathTwo) -> bool
	{
		auto GetFuzzRating = [](const FFuzzyPath& InFuzzyPath) -> int32
		{
			int32 PathDepth = 0;
			int32 PathFuzz = 0;
			for (const TCHAR Char : InFuzzyPath.PathFilter)
			{
				if (Char == TEXT('/') || Char == TEXT('\\'))
				{
					++PathDepth;
				}
				else if (Char == TEXT('*') || Char == TEXT('?'))
				{
					++PathFuzz;
				}
			}

			return (100 - PathDepth) + (PathFuzz * 1000);
		};

		const int32 PathOneFuzzRating = GetFuzzRating(PathOne);
		const int32 PathTwoFuzzRating = GetFuzzRating(PathTwo);
		if (PathOneFuzzRating == PathTwoFuzzRating)
		{
			// In the case of a tie, allow an exclusion to take priority
			return (uint8)PathOne.PathType > (uint8)PathTwo.PathType;
		}
		return PathOneFuzzRating < PathTwoFuzzRating;
	});

	// Now we pre-process and alter the path filter for paths that will be compared with EPathTestPolicy::StartsWith
	// We only do that here because we need the paths that end with the * wildcard to be intact for the above sorting
	for (FFuzzyPath& FuzzyPath : FuzzyPaths)
	{
		if (FuzzyPath.PathTestPolicy == EPathTestPolicy::StartsWith)
		{
			FuzzyPath.PathFilter.LeftChopInline(1);
		}
	}
}

FFuzzyPathMatcher::EPathMatch FFuzzyPathMatcher::TestPath(const FString& InPathToTest) const
{
	for (const FFuzzyPath& FuzzyPath : FuzzyPaths)
	{
		if (FuzzyPath.PathTestPolicy == EPathTestPolicy::StartsWith)
		{
			// The wildcard at the end should already be be removed as part of a preprocessing step.
			check(FuzzyPath.PathFilter[FuzzyPath.PathFilter.Len() - 1] != TEXT('*'));
			if (InPathToTest.StartsWith(FuzzyPath.PathFilter))
			{
				return (FuzzyPath.PathType == EPathType::Include) ? EPathMatch::Included : EPathMatch::Excluded;
			}
		}
		else if (FuzzyPath.PathTestPolicy == EPathTestPolicy::MatchesWildcard)
		{
			if (InPathToTest.MatchesWildcard(FuzzyPath.PathFilter))
			{
				return (FuzzyPath.PathType == EPathType::Include) ? EPathMatch::Included : EPathMatch::Excluded;
			}
		}
	}

	return EPathMatch::NoMatch;
}

FFuzzyPathMatcher::EPathTestPolicy FFuzzyPathMatcher::CalculatePolicyForPath(const FString& InPath)
{
	// We can perform a StartsWith policy if there's a single * at the end of the string
	// FindChar looks from the start of the string, so if we find the match at the last character then we know there's a single *
	int32 FirstAsteriskIndex = INDEX_NONE;
	InPath.FindChar(TEXT('*'), FirstAsteriskIndex);

	bool bHasSingleWildcardAtEnd = FirstAsteriskIndex == InPath.Len() - 1;
	return bHasSingleWildcardAtEnd
		? EPathTestPolicy::StartsWith
		: EPathTestPolicy::MatchesWildcard;
}

FOrderedPathMatcher::FPathFilter::FPathFilter(FString InPattern, const EPathFilterType InFilterType)
	: Pattern(MoveTemp(InPattern))
	, FilterType(InFilterType)
	, TestPolicy(FOrderedPathMatcher::CalculatePolicyForPath(Pattern))
{
	checkf(!Pattern.IsEmpty(), TEXT("FOrderedPathMatcher::FPathFilter given an empty pattern"));
}

void FOrderedPathMatcher::FPathFilter::ParsePathFilters(TConstArrayView<FString> InEntries, TArray<FPathFilter>& OutPathFilters, TArray<FString>& OutInvalidEntries)
{
	OutPathFilters.Reset();
	OutPathFilters.Reserve(InEntries.Num());
	OutInvalidEntries.Reset();

	for (const FString& Entry : InEntries)
	{
		EPathFilterType FilterType;
		if (Entry.IsEmpty())
		{
			OutInvalidEntries.Add(Entry);
			continue;
		}
		else if (Entry[0] == TEXT('+'))
		{
			FilterType = EPathFilterType::Include;
		}
		else if (Entry[0] == TEXT('-'))
		{
			FilterType = EPathFilterType::Exclude;
		}
		else
		{
			OutInvalidEntries.Add(Entry);
			continue;
		}

		// Only the sigil is removed, so a pattern is free to contain a drive letter, a root token or further signs.
		FString Pattern = Entry.RightChop(1);
		if (Pattern.IsEmpty())
		{
			OutInvalidEntries.Add(Entry);
			continue;
		}

		OutPathFilters.Emplace(MoveTemp(Pattern), FilterType);
	}
}

FOrderedPathMatcher::FOrderedPathMatcher(TArray<FPathFilter> InPathFilters)
	: PathFilters(MoveTemp(InPathFilters))
{
	for (FPathFilter& PathFilter : PathFilters)
	{
		PathFilter.Pattern = FPaths::ConvertRelativePathToFull(PathFilter.Pattern);
		PathFilter.TestPolicy = FOrderedPathMatcher::CalculatePolicyForPath(PathFilter.Pattern);

		if (PathFilter.TestPolicy == EPathTestPolicy::StartsWith)
		{
			PathFilter.Pattern.LeftChopInline(1);
		}
	}
}

FOrderedPathMatcher::EPathMatch FOrderedPathMatcher::TestPath(const FString& InPathToTest) const
{
	for (int32 FilterIndex = PathFilters.Num() - 1; FilterIndex >= 0; --FilterIndex)
	{
		const FPathFilter& PathFilter = PathFilters[FilterIndex];

		if (PathFilter.TestPolicy == EPathTestPolicy::StartsWith)
		{
			if (InPathToTest.StartsWith(PathFilter.Pattern))
			{
				return (PathFilter.FilterType == EPathFilterType::Include) ? EPathMatch::Included : EPathMatch::Excluded;
			}
		}
		else if (PathFilter.TestPolicy == EPathTestPolicy::MatchesWildcard)
		{
			if (InPathToTest.MatchesWildcard(PathFilter.Pattern))
			{
				return (PathFilter.FilterType == EPathFilterType::Include) ? EPathMatch::Included : EPathMatch::Excluded;
			}
		}
	}

	return EPathMatch::NoMatch;
}

FOrderedPathMatcher::EPathTestPolicy FOrderedPathMatcher::CalculatePolicyForPath(const FString& InPath)
{
	int32 FirstAsteriskIndex = INDEX_NONE;
	InPath.FindChar(TEXT('*'), FirstAsteriskIndex);

	bool bHasSingleWildcardAtEnd = FirstAsteriskIndex == InPath.Len() - 1;
	return bHasSingleWildcardAtEnd
		? EPathTestPolicy::StartsWith
		: EPathTestPolicy::MatchesWildcard;
}
