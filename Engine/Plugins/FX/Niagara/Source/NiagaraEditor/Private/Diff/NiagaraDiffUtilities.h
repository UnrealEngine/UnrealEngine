// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Misc/Optional.h"
#include "NiagaraTypes.h"
#include "NiagaraVersionedObject.h"
#include "Templates/Tuple.h"

class UEdGraph;
class UObject;
class UStruct;
struct FNiagaraVariable;

namespace UE::Niagara::Diff
{
	/** Pairing of two ordered lists of items, matched by id and then by a fallback key. */
	struct FMatchResult
	{
		/** Old and new index of each matched pair, ordered by new index. */
		TArray<TPair<int32, int32>> Matched;
		TArray<int32> Removed;
		TArray<int32> Added;

		/** New indices of matched items whose relative order changed. */
		TSet<int32> MovedNew;
	};

	/** Invalid guids and empty fallback keys never match. */
	FMatchResult MatchItems(TConstArrayView<FGuid> OldIds, TConstArrayView<FGuid> NewIds, TConstArrayView<FString> OldFallbackKeys, TConstArrayView<FString> NewFallbackKeys);

	/** Marks matched pairs that fall outside the longest run of preserved order as moved. */
	void ComputeMoves(FMatchResult& InOutResult);

	/** Diffs the editable properties of two instances of the same struct and adds a Property entry per differing leaf to OutParent. */
	void DiffProperties(const UStruct* Struct, const void* OldData, const UObject* OldOuter, const void* NewData, const UObject* NewOuter, const TSet<FName>& IgnoredProperties, FNiagaraDiffEntry& OutParent);

	/** Diffs editable properties of two objects; a class change is reported as a single entry. */
	void DiffObjects(const UObject* OldObject, const UObject* NewObject, const TSet<FName>& IgnoredProperties, FNiagaraDiffEntry& OutParent);

	/** Package-independent description of a graph's nodes, pins and links; node layout and change ids are excluded. */
	FString BuildGraphFingerprint(const UEdGraph& Graph);

	/** Replaces object paths into PackageName with <Package>, leaving packages whose names merely start with it alone. */
	FString ReplacePackageName(const FString& Text, const FString& PackageName);

	/** "Major.Minor", e.g. "1.2". */
	FString GetAssetVersionText(const FNiagaraAssetVersion& Version);

	/** Finds a version of a script or emitter by its "Major.Minor" text. */
	TOptional<FNiagaraAssetVersion> FindAssetVersion(const FNiagaraVersionedObject& Asset, FStringView VersionText);

	/** Pairs two assets' versions by id, then by version number. */
	FMatchResult MatchAssetVersions(TConstArrayView<FNiagaraAssetVersion> OldVersions, TConstArrayView<FNiagaraAssetVersion> NewVersions);

	/** Long values are cut down to the part around their first difference, so the truncated pair still reads differently. */
	void MakeChangedValueTexts(const FString& OldValue, const FString& NewValue, FText& OutOldText, FText& OutNewText);

	FText VariableValueToText(const FNiagaraVariable& Variable);
	FText ObjectToText(const UObject* Object);
	FText BoolToText(bool bValue);
}
