// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"

namespace UE::ArtifactDownloadManager
{
/** Longest version or range text a request may carry. */
inline constexpr int32 MaxSemverLength = 64;

/** A semver 2.0.0 version: MAJOR.MINOR.PATCH, optional -pre.release and +build. */
struct FSemver
{
	int32 Major = 0;
	int32 Minor = 0;
	int32 Patch = 0;

	/** Dot-separated pre-release identifiers. Empty for a release. */
	TArray<FString> PreRelease;

	/** Build metadata. Ignored when ordering. */
	FString Build;

	/** Parses a full version. Returns false for anything else, such as "1.2" or over MaxSemverLength. */
	static bool Parse(FStringView Text, FSemver& OutVersion);

	/** Below 0 if this orders before Other, 0 if equal, above 0 if after. */
	int32 Compare(const FSemver& Other) const;

	bool IsPreRelease() const
	{
		return !PreRelease.IsEmpty();
	}

	bool operator<(const FSemver& Other) const
	{
		return Compare(Other) < 0;
	}

	bool operator==(const FSemver& Other) const
	{
		return Compare(Other) == 0;
	}

	FString ToString() const;
};

/** A semver range such as "^1.2.3", "~1.2.3" or ">=1.0.0 <2.0.0 || 3.0.0". Versions must be full. */
class FSemverRange
{
public:
	/** Parses a range. Returns false for anything not valid or over MaxSemverLength. */
	static bool Parse(FStringView Text, FSemverRange& OutRange);

	/** True if Version is in the range. A pre-release needs a pre-release bound on the same release. */
	bool IsSatisfiedBy(const FSemver& Version) const;

private:
	enum class EOperator : uint8
	{
		Equal,
		Greater,
		GreaterOrEqual,
		Less,
		LessOrEqual
	};

	struct FComparator
	{
		EOperator Operator = EOperator::Equal;
		FSemver Version;
	};

	static bool ParseComparatorSet(FStringView Text, TArray<FComparator>& OutSet);
	static bool ParseComparator(FStringView Text, TArray<FComparator>& OutSet);
	static bool Matches(const FComparator& Comparator, const FSemver& Version);

	TArray<TArray<FComparator>> ComparatorSets;
};

/** Text without the spaces at either end. Tabs and new lines stay. */
FStringView TrimVersionSpaces(FStringView Text);

/** True if Text, without its end spaces, is a full version or a valid range within MaxSemverLength. */
bool IsValidVersionOrRange(FStringView Text);
} // namespace UE::ArtifactDownloadManager
