// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#define UE_API LOCALIZATION_API

/** Performs fuzzy path matching against a set of include and exclude paths */
class FFuzzyPathMatcher
{
public:
	enum class EPathMatch
	{
		Included,
		Excluded,
		NoMatch,
	};

public:
	UE_API FFuzzyPathMatcher(const TArray<FString>& InIncludePathFilters, const TArray<FString>& InExcludePathFilters);

	UE_API EPathMatch TestPath(const FString& InPathToTest) const;

	/**
	 * The algorithm used to test path matches for a fuzzy path. Defaults to FString::MatchesWildcard
	 */
	enum class EPathTestPolicy : uint8
	{
		/** Performs the path test with FString::MatchesWildcard. This is the default algorithm to use for fuzzy paths that can't be optimized with FString::StartsWith.*/
		MatchesWildcard,
		/** Uses FSTring::StartsWith to perform the path test against this fuzzy path. This is an optimization for fuzzy paths that only contain a single wildcard and the * wildcard only exists at the end of the fuzzy path. */
		StartsWith
	};

	static UE_API EPathTestPolicy CalculatePolicyForPath(const FString& InPath);

	enum class EPathType : uint8
	{
		Include,
		Exclude,
	};

	struct FFuzzyPath
	{
		FFuzzyPath(FString InPathFilter, const EPathType InPathType);

		FString PathFilter;
		EPathType PathType;
		EPathTestPolicy PathTestPolicy;
	};

	/**
	 * Get the path filters in the order TestPath tests them, where the first matching filter decides the result.
	 * Note: filters using EPathTestPolicy::StartsWith have had their trailing * wildcard removed.
	 */
	[[nodiscard]] const TArray<FFuzzyPath>& GetSortedPathFilters() const
	{
		return FuzzyPaths;
	}

private:
	TArray<FFuzzyPath> FuzzyPaths;
};

/** Performs path matching against an ordered list of include and exclude filters, where the last matching filter decides the result */
class FOrderedPathMatcher
{
public:
	enum class EPathMatch : uint8
	{
		Included,
		Excluded,
		NoMatch,
	};

	enum class EPathFilterType : uint8
	{
		Include,
		Exclude,
	};

	/**
	 * The algorithm used to test path matches for a path filter. Defaults to FString::MatchesWildcard
	 */
	enum class EPathTestPolicy : uint8
	{
		/** Performs the path test with FString::MatchesWildcard. This is the default algorithm to use for filters that can't be optimized with FString::StartsWith. */
		MatchesWildcard,
		/** Uses FString::StartsWith to perform the path test against this filter. This is an optimization for filters that only contain a single wildcard and the * wildcard only exists at the end of the filter. */
		StartsWith,
	};

	static UE_API EPathTestPolicy CalculatePolicyForPath(const FString& InPath);

	/** One authored filter rule. Later entries take precedence over earlier ones. */
	struct FPathFilter
	{
		UE_API FPathFilter(FString InPattern, const EPathFilterType InFilterType);

		/**
		 * Parse filters from entries of the form "+Pattern" to include or "-Pattern" to exclude.
		 * Entries carrying no sigil or no pattern are skipped and returned in OutInvalidEntries.
		 * Note: patterns come back exactly as authored, so a caller holding path tokens must expand
		 * them itself. The sigil is stripped first, which a caller resolving beforehand cannot do.
		 */
		static UE_API void ParsePathFilters(TConstArrayView<FString> InEntries, TArray<FPathFilter>& OutPathFilters, TArray<FString>& OutInvalidEntries);

		FString Pattern;
		EPathFilterType FilterType;
		EPathTestPolicy TestPolicy;
	};

	UE_API explicit FOrderedPathMatcher(TArray<FPathFilter> InPathFilters);

	[[nodiscard]] UE_API EPathMatch TestPath(const FString& InPathToTest) const;

private:
	TArray<FPathFilter> PathFilters;
};

#undef UE_API
