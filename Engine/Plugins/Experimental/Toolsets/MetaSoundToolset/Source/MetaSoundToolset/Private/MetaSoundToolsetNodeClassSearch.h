// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MetasoundFrontendDocument.h"

#include "MetaSoundToolsetNodeClassSearch.generated.h"

/**
 * One node: its matching classes, which differ only in variant or name suffix. Best first.
 *
 * Class triple: Namespace, Name and a Variants entry. Where Suffixes is populated, the name is Name,
 * a space and a suffix, and Variants holds the one variant those classes share.
 */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FMetaSoundNodeClassGroup
{
	GENERATED_BODY()

	/** Empty for an asset. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Namespace;

	/** Shared prefix where Suffixes is populated. A GUID for an asset. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	/**
	 * Highest registered. A node's classes at different majors form separate groups. Informational:
	 * describing and adding resolve the highest themselves.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	int32 MajorVersion = 0;

	/** Highest registered, of the best-ranked class. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 MinorVersion = 0;

	/** Editor label, empty unless every class shares it. For an asset, its asset name. */
	UPROPERTY(meta = (PythonReadOnly))
	FString DisplayName;

	/** Of the best-ranked class. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;

	/** Palette category path of the best-ranked class, outermost first. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Category;

	/** Variant segments, best first. Never empty; an entry is empty for a class registering none. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Variants;

	/**
	 * Name suffixes, best first, e.g. "(Mono, 2)", for nodes generated per channel or input count.
	 * Usually empty.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Suffixes;

	/** The listed classes, best first, in the form AddNode and DescribeNodeClass take. One per listed suffix or variant. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FMetasoundFrontendClassName> ClassNames;

	/** Classes matched. More than listed when the list was capped. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 TotalClasses = 0;
};

/**
 * One page of matching groups, best first. Order depends only on the query and the registered
 * classes.
 */
USTRUCT(MinimalAPI, meta = (PythonType))
struct FMetaSoundNodeClassSearchResult
{
	GENERATED_BODY()

	/** Groups matched across all pages. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 TotalMatches = 0;

	/** Index of this page's first group, clamped to TotalMatches. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 FirstResult = 0;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FMetaSoundNodeClassGroup> Results;
};

/** Pending node class search. On a cold editor, completes only once the asset scan settles. */
UCLASS(MinimalAPI)
class UMetaSoundNodeClassSearchAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	// The base resolves schema and payload by this name.
	bool SetValue(FMetaSoundNodeClassSearchResult&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	UPROPERTY(meta = (PythonReadOnly))
	FMetaSoundNodeClassSearchResult Value;
};

namespace UE::MetaSoundToolset::NodeClassSearch
{
	/** Search arguments, held until the listing settles. */
	struct FSearchArgs
	{
		FString Pattern;
		TArray<FString> Inputs;
		TArray<FString> Outputs;
		bool bIncludeNonAddable = false;
		int32 MaxResults = 0;
		int32 FirstResult = 0;
		int32 MaxPerGroup = 0;
	};

	/** Completes before return if the listing is ready, else on a later tick. */
	UMetaSoundNodeClassSearchAsyncResult* StartSearch(FSearchArgs&& Args);
}
