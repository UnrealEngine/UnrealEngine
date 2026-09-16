// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/ConfigCacheIni.h"
#include "Models/SCFile.h"

class FString;

class FSubmitToolCoreUtils
{
public:
	static FString GetLocalAppDataPath();

	static void CopyDiagnosticFilesToClipboard(TConstArrayView<FString> Files);

	static bool IsFileInHierarchy(const FString& InWildcard, const FString& InPath);

	/**
	 * Substitutes $(StreamRoot) in InRegexPath with InStreamRoot, then tests the pattern against each file's depot path.
	 * Takes the whole array so the pattern is compiled once rather than per file.
	 */
	static bool AnyFileMatchesRegexPath(const FString& InRegexPath, const FString& InStreamRoot, const TArray<FSCFileRef>& InFiles);

	static bool TryHashShelfDigests(TConstArrayView<FSCFileRef> InShelvedFiles, uint64& OutFingerprint);

	/** Converts a FConfigSection into the parenthesized property string that UScriptStruct::ImportText expects. */
	static FString SectionToText(const FConfigSection& InSection);

	template <int32 BufferSize = 256, typename RangeType>
	static FString StringBuilderJoin(const RangeType& InRange, const FString&& Delimiter)
	{
		TStringBuilder<BufferSize> Builder;
		Builder.Join(InRange, Delimiter);
		return Builder.ToString();
	}

private:
	static TMap<FString, TMap<bool, TSet<FString>>> HierarchyWildcardsCache;
};
