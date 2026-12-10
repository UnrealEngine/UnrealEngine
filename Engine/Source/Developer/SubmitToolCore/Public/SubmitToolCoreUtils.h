// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	 * Whether a directory is the root of a Lore instance. Lives here rather than with the Lore services so
	 * the command line rules, which are evaluated before any service exists, can use the same check.
	 */
	static bool IsLoreWorkspace(const FString& InRootDir);

	/**
	 * Substitutes $(StreamRoot) in InRegexPath with InStreamRoot, then tests the pattern against each file's depot path.
	 * Takes the whole array so the pattern is compiled once rather than per file.
	 */
	static bool AnyFileMatchesRegexPath(const FString& InRegexPath, const FString& InStreamRoot, const TArray<FSCFileRef>& InFiles);

	static bool TryHashShelfDigests(TConstArrayView<FSCFileRef> InShelvedFiles, uint64& OutFingerprint, int32& OutFileCount);

	/** Version prefix of the shelf fingerprint payload. Bumped when the hash construction changes, so an older value is rejected rather than compared. */
	static const FString ShelfFingerprintVersion;

	static FString FormatShelfFingerprint(uint64 InFingerprint, int32 InFileCount);
	static bool TryParseShelfFingerprint(const FString& InPayload, uint64& OutFingerprint, int32& OutFileCount);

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
