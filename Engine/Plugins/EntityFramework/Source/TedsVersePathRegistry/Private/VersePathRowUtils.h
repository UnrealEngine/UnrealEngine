// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Logging/LogMacros.h"
#include "Templates/Function.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

// Defined in TedsVersePathSyncImpl.cpp.
DECLARE_LOG_CATEGORY_EXTERN(LogTedsVersePathSync, Log, All);

// When non-zero, logs every path interned into VersePathMappingDomain with its source site.
extern int32 GTedsVprLogPathInterning;

namespace UE::Editor::DataStorage::VersePathRowUtils
{
	// Path and name segment of the Verse path root. Not a valid FVersePath, so assets and user input can never name it.
	inline constexpr FStringView RootVersePath = TEXTVIEW("/");

	// Finds the root, creating it in the Verse path table if it doesn't exist yet.
	RowHandle EnsureRootRow(ICoreProvider& Storage);

	// Finds the row for NormalizedPath, creating it in StubTable when absent. NormalizedPath must
	// already be in NormalizeVersePathForLookup form.
	RowHandle EnsureStubRow(ICoreProvider& Storage, TableHandle StubTable, FStringView NormalizedPath);

	// Mints any missing ancestor rows of NormalizedPath and wires the VersePathChildOf chain down to LeafRow.
	void EnsureAncestorChain(
		ICoreProvider& Storage,
		TableHandle StubTable,
		RelationTypeHandle ChildOfRelation,
		FStringView NormalizedPath,
		RowHandle LeafRow);

	// Returns the substring after the last separator, or the whole path when there is none.
	FStringView GetVersePathLastSegment(FStringView Path);

	// Breaks any existing exclusive relation on either end, then creates the new one. Returns
	// InvalidRowHandle when nothing was created.
	RowHandle DestroyThenCreateExclusiveRelation(
		ICoreProvider& Storage,
		RelationTypeHandle RelationType,
		RowHandle Subject,
		RowHandle Object);

	// Destroys every relation of RelationType where Row is the subject.
	void ClearRelationsWhereSubject(ICoreProvider& Storage, RelationTypeHandle RelationType, RowHandle Row);

	// Depth-first walk over Row's VersePathChildOf descendants. Each descendant's mapping key is
	// recomputed as its parent's path plus '/' plus its own name segment, then normalized, making
	// it byte identical to the key interned when the row was created. OldKey and NewKey are built
	// from the two parent paths in parallel so a rename can re-key in one pass; pass the same path
	// twice when only one key is needed. Descendants without a name segment are skipped along with
	// their subtrees. Both paths must already be in NormalizeVersePathForLookup form.
	void ForEachDescendantKey(
		ICoreProvider& Storage,
		RelationTypeHandle ChildOfRelation,
		RowHandle Row,
		FStringView OldPath,
		FStringView NewPath,
		TFunctionRef<void(RowHandle DescendantRow, const FString& OldKey, const FString& NewKey)> Visitor);
}
