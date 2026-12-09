// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Logging/LogMacros.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UObject;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;

	/** Feature name for use with GetVerseAccessSpecifierProvider(). */
	extern const FName VerseAccessSpecifierFeatureName;

	/** Mapping domain that normalized Verse path strings are registered under. */
	extern const FName VersePathMappingDomain;

	/** Names of the Verse Path tables registered by TedsVersePathRegistry. */
	extern const FName VersePathTableName;
	extern const FName VersePathDomainTableName;
	extern const FName VersePathModuleTableName;
	extern const FName VersePathClassTableName;
	extern const FName VersePathInterfaceTableName;
	extern const FName VersePathFunctionTableName;
	extern const FName VersePathFieldTableName;
	extern const FName VersePathAliasTableName;

	/** Upper bound on parent and superclass walks, so a cycle can't loop forever. Far deeper than any real Verse nesting. */
	inline constexpr int32 VersePathMaxAncestorDepth = 64;

	/** Relation type names. Look up handles via ICoreProvider::FindRelationType(). */
	extern const FName VersePathChildOfRelationName;
	extern const FName VersePathSubClassRelationName;
	extern const FName VersePathImplementsRelationName;
	extern const FName VersePathGrantsReadAccessRelationName;
	extern const FName VersePathGrantsWriteAccessRelationName;
	extern const FName VersePathGrantsConstructionAccessRelationName;
	extern const FName VersePathTypeInfoOfRelationName;

	/**
	 * Index of the last '/' or '.' separator in a Verse path, or INDEX_NONE. '.' counts as a separator only when the path has 2+ '/'
	 * characters, because the Verse compiler emits '.' before data fields (e.g. "/domain.com/Module/Class.Field").
	 */
	int32 FindLastVersePathSeparator(FStringView Path);

	/**
	 * The Verse path row of the class that declares SourceObject: its outermost object must be its class's default object. Returns
	 * InvalidRowHandle when it isn't (worlds, placed instances), or the class has no registered Verse class row.
	 */
	RowHandle ResolveObjectDeclaringClassVersePathRow(ICoreProvider& Storage, const UObject& SourceObject);
}

// Defined in TedsVersePathSyncImpl.cpp.
DECLARE_LOG_CATEGORY_EXTERN(LogTedsVersePathSync, Log, All);

// When non-zero, logs every path interned into VersePathMappingDomain with its source site.
extern int32 GTedsVprLogPathInterning;

namespace UE::Editor::DataStorage::VersePathRowUtils
{
	// True when Row exists and is a Verse path row. Every Verse path row has a name segment, whatever its kind.
	bool IsVersePathRow(const ICoreProvider& Storage, RowHandle Row);

	// True when the Verse path registry sync wrote Row, so a compile owns it and the editor must leave it alone.
	bool HasVersePathRegistryHandle(ICoreProvider& Storage, RowHandle Row);

	// Path and name segment of the Verse path root. Not a valid FVersePath, so assets and user input can never name it.
	inline constexpr FStringView RootVersePath = TEXTVIEW("/");

	// Finds the root, creating it in the Verse path table if it doesn't exist yet.
	RowHandle EnsureRootRow(ICoreProvider& Storage);

	// A stub row is a placeholder for a domain or module path that no Verse compile has registered yet. It has no registry handle until a
	// compile, or a class row created for the same path, takes it over.

	// Returns the row at NormalizedPath, of any kind, or adds a stub: a domain for a top-level path, otherwise a module.
	// NormalizedPath must be in NormalizeVersePathForLookup form. A top-level stub in an Epic domain is tagged Epic-internal.
	RowHandle FindOrAddStubRow(ICoreProvider& Storage, TableHandle DomainTable, TableHandle ModuleTable, FStringView NormalizedPath);

	// True when Row is a live domain, module or undetermined row with no registry handle, so no compile or class row has taken it over.
	bool IsStubRow(ICoreProvider& Storage, RowHandle Row);

	// IsEpicInternalAccessAllowed for the row NormalizedPath has or would have, whether or not that row or its ancestors exist yet.
	bool IsEpicInternalAccessAllowedForPath(ICoreProvider& Storage, FStringView NormalizedPath);

	// Creates any missing ancestor rows of NormalizedPath with FindOrAddStubRow and wires the VersePathChildOf chain down to LeafRow.
	void EnsureAncestorChain(
		ICoreProvider& Storage,
		TableHandle DomainTable,
		TableHandle ModuleTable,
		RelationTypeHandle ChildOfRelation,
		FStringView NormalizedPath,
		RowHandle LeafRow);

	// Returns the substring after the last separator, or the whole path when there is none.
	FStringView GetVersePathLastSegment(FStringView Path);

	// Writes NormalizeVersePathForLookup(Path) into OutKey, so a lookup can build its key on the stack.
	void BuildVersePathLookupKey(FStringView Path, FStringBuilderBase& OutKey);

	// Breaks any existing exclusive relation on either end, then creates the new one. Returns
	// InvalidRowHandle when nothing was created.
	RowHandle DestroyThenCreateExclusiveRelation(
		ICoreProvider& Storage,
		RelationTypeHandle RelationType,
		RowHandle Subject,
		RowHandle Object);

	// Destroys every relation of RelationType where Row is the subject.
	void ClearRelationsWhereSubject(ICoreProvider& Storage, RelationTypeHandle RelationType, RowHandle Row);

	// Creates the grant relation from Subject to Grantee unless it already exists. A grant from a row to itself is
	// left out: a module's content reaches it without one, and TEDS does not accept a relation from a row to itself.
	// Returns true when a relation was created.
	bool AddGrantRelation(ICoreProvider& Storage, RelationTypeHandle GrantRelation, RowHandle Subject, RowHandle Grantee);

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
