// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "DataStorage/MapKey.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Misc/Build.h"
#include "Templates/Tuple.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"

#define UE_API TEDSVERSEPATHREGISTRY_API

class UClass;

// Errors returned by the Verse path row, access and class row functions. Access queries answer with FVerseAccessResult instead.
UE_DECLARE_ERROR_MODULE(UE_API, UE::Editor::DataStorage::VersePathRegistry);
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 1, NotAVersePathRow,
	"Row {Row} is not a live Verse path row.", (uint64, Row, 0));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 2, NoAccessLevel,
	"'{Path}' is not a Verse definition, so it has no access level.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 3, NotConstructible, "'{Path}' has no constructor access.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 4, EpicInternalNotAllowed,
	"'{Path}' isn't under an Epic-internal module, so neither it nor its fields can have epic_internal access.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 5, RegistryNotReady, "The Verse path registry is not ready.");
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 6, InvalidVersePath, "'{Path}' is not a valid Verse path.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 7, EpicInternalScopeGrantNotAllowed,
	"'{Path}' is an epic_internal scope, so only an Epic-internal definition can grant access to it.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 8, VersePathOccupied,
	"'{Path}' is already registered to a different Verse path row.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 9, NotAClassRow, "'{Path}' is not a class row.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 10, NotAGrantableScope,
	"'{Path}' is not a module or domain, so it can't be granted access.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 11, AccessLevelNotAllowed,
	"'{Path}' can't have {Level} access.", (FString, Path), (FString, Level));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 12, ScopesNeedScopedAccess,
	"'{Path}' can't take scopes with {Level} access, only with scoped access.", (FString, Path), (FString, Level));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 13, ScopedAccessNeedsScopes,
	"'{Path}' has scoped access but no scopes.", (FString, Path));
UE_DECLARE_ERROR(UE_API, UE::Editor::DataStorage::VersePathRegistry, 14, FieldAccessLevelNotAllowed,
	"The field can't have {Level} access. Allowed: {AllowedLevels}.", (FString, Level), (FString, AllowedLevels));

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	struct FQueryDescription;

	namespace Queries
	{
		class FConditions;
	}

	/**
	 * Row's Verse path, built from the names of Row and its parents, with '.' before a name whose parent is a class or interface. "/" for
	 * the root, and empty when Row's top ancestor has no name. Returns NotAVersePathRow when Row isn't a live Verse path row, or
	 * RegistryNotReady.
	 */
	UE_INTERNAL UE_API TValueOrError<FString, UE::UnifiedError::FError> GetVersePathStringForRow(ICoreProvider& Storage, RowHandle Row);

	/**
	 * The normalized path of the definition that contains VersePath, e.g. "/domain.com/Module" for "/Domain.com/Module/Class". Empty for a
	 * top-level path, which only the root contains.
	 */
	UE_INTERNAL UE_API FString GetParentVersePath(FStringView VersePath);

	/**
	 * The key the registry stores VersePath under. The last separator becomes '/', because property paths use '.' before a field
	 * ("/domain.com/Module/Class.Field"), and the domain is lowercased, because Verse domains are case-insensitive. ResolveVersePathRow
	 * does this itself.
	 */
	UE_INTERNAL UE_API FString NormalizeVersePathForLookup(FStringView VersePath);

	/**
	 * The Verse path row registered at VersePath, which need not be normalized. Empty when nothing live is registered there. Returns
	 * InvalidVersePath when VersePath is empty or doesn't start with '/'.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveVersePathRow(ICoreProvider& Storage, FStringView VersePath);

	/**
	 * The row at VersePath, or else at its nearest registered ancestor below the root. Empty when there's none. Returns InvalidVersePath
	 * when VersePath doesn't start with '/'.
	 *
	 * Only for picking where to check Verse access from, such as a level's folder or a prefab's class: a folder with no Verse content has no
	 * row yet, but gets the same answers as its nearest ancestor. For the row of a class or field itself, use ResolveVersePathRow.
	 *
	 * TODO: Remove once every content folder has a module, so every content path has its own row.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveNearestVersePathRow(
		ICoreProvider& Storage, FStringView VersePath);

	/**
	 * The editor-only Verse path root, "/", the parent of every top-level row. As an editing scope it sees only Public members. Returns
	 * RegistryNotReady until the registry has registered.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathRootRow(const ICoreProvider& Storage);

	/**
	 * The Verse path row that contains Row: the root for a top-level row, empty for the root itself. Returns NotAVersePathRow when Row isn't
	 * live, or RegistryNotReady.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathParentRow(ICoreProvider& Storage, RowHandle Row);

	/** The Verse path rows directly inside Row. Returns NotAVersePathRow when Row isn't live, or RegistryNotReady. */
	UE_INTERNAL UE_API TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> GetVersePathChildRows(ICoreProvider& Storage, RowHandle Row);

	/**
	 * The relation from a Verse path row to the row that contains it. Only the registry adds or removes these relations.
	 * Returns RegistryNotReady until the registry has registered.
	 */
	UE_INTERNAL UE_API TValueOrError<RelationTypeHandle, UE::UnifiedError::FError> GetVersePathParentRelation(const ICoreProvider& Storage);

	/** The mapping domain and key of the Verse path root. */
	UE_INTERNAL UE_API TTuple<FName, FMapKey> GetVersePathRootMapping();

	/** The kind of Verse definition a Verse path row stands for. Undetermined until a Verse compile says otherwise. */
	enum class EVersePathKind : uint8
	{
		Root,
		Domain,
		Module,
		Class,
		Interface,
		Function,
		Field,
		Alias,
		Undetermined
	};

	/** Facts a Verse compile records about a Verse path row. */
	enum class EVersePathFlag : uint8
	{
		Var, /** A field that can be assigned. */
		Abstract, /** A class that can't be constructed. */
		Final, /** A class that can't be a supertype, or a field that can't be overridden. */
		EpicInternalScope, /** A scope whose code may use epic_internal definitions, so EpicInternal is a legal access level under it. */
		IgnoreAccessSpecifiers /** A field whose own access specifier is waived, by the editor and by data validation. */
	};

	/** Row's kind. Returns NotAVersePathRow when Row isn't a live Verse path row. */
	UE_INTERNAL UE_API TValueOrError<EVersePathKind, UE::UnifiedError::FError> GetVersePathKind(const ICoreProvider& Storage, RowHandle Row);

	/** Row's own name, the last segment of its Verse path. Returns NotAVersePathRow when Row isn't a live Verse path row. */
	UE_INTERNAL UE_API TValueOrError<FName, UE::UnifiedError::FError> GetVersePathName(const ICoreProvider& Storage, RowHandle Row);

	/** Whether Row has Flag. Returns NotAVersePathRow when Row isn't a live Verse path row. */
	UE_INTERNAL UE_API TValueOrError<bool, UE::UnifiedError::FError> HasVersePathFlag(const ICoreProvider& Storage, RowHandle Row, EVersePathFlag Flag);

	/** Query conditions matching the Verse path rows of Kind. */
	UE_INTERNAL UE_API Queries::FConditions MatchVersePathKind(EVersePathKind Kind);

	/**
	 * The Verse path row of the class that Row's class directly inherits from. Empty when Row has none.
	 * Returns NotAVersePathRow when Row isn't a live Verse path row, or RegistryNotReady.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathSuperClassRow(const ICoreProvider& Storage, RowHandle Row);

	/**
	 * The TedsTypeInfo row of Row's class or interface. Empty when the class or interface isn't loaded.
	 * Returns NotAVersePathRow when Row isn't a live Verse path row, or RegistryNotReady.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathTypeInfoRow(const ICoreProvider& Storage, RowHandle Row);

	/** A query matching the object rows of Verse module-level instances, for pickers that list them. */
	UE_INTERNAL UE_API FQueryDescription SelectVerseModuleInstanceRows();

	/**
	 * The Verse path row of the class that declares the field behind FieldRow. Empty when the field's owner has no declaring class, such
	 * as a level-owned field. Returns the field lookup's error when FieldRow isn't an entity or component field row.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveFieldDeclaringClassVersePathRow(
		ICoreProvider& Storage, RowHandle FieldRow);

	/** The Verse path row registered at Class's Verse path, empty when there is none. Returns InvalidVersePath when Class has no Verse path. */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveClassVersePathRow(ICoreProvider& Storage, const UClass& Class);

#if WITH_AUTOMATION_WORKER
	/**
	 * Adds a row of the given kind for Path, maps Path to it and parents it under ParentRow, for tests that stage Verse path rows directly.
	 * Replaces a mapping to a removed row. Returns InvalidRowHandle if Path already maps to a live row or the registry isn't ready.
	 */
	UE_INTERNAL UE_API RowHandle AddVersePathRowForTesting(ICoreProvider& Storage, EVersePathKind Kind, FStringView Path, RowHandle ParentRow);

	/** Unmaps Path without removing its row, for tests of rows whose path no longer resolves. */
	UE_INTERNAL UE_API void RemoveVersePathRowMappingForTesting(ICoreProvider& Storage, FStringView Path);

	/** Moves Row under ParentRow, or leaves it with no parent when ParentRow is InvalidRowHandle. */
	UE_INTERNAL UE_API void SetVersePathParentRowForTesting(ICoreProvider& Storage, RowHandle Row, RowHandle ParentRow);

	/** Records ClassRow as a subclass of SuperClassRow. */
	UE_INTERNAL UE_API void AddVersePathSubClassForTesting(ICoreProvider& Storage, RowHandle ClassRow, RowHandle SuperClassRow);

	/** Whether ClassRow is recorded as a direct subclass of SuperClassRow. */
	UE_INTERNAL UE_API bool IsVersePathSubClassForTesting(ICoreProvider& Storage, RowHandle ClassRow, RowHandle SuperClassRow);

	/** Records ClassRow as implementing InterfaceRow. */
	UE_INTERNAL UE_API void AddVersePathImplementsForTesting(ICoreProvider& Storage, RowHandle ClassRow, RowHandle InterfaceRow);

	/** Sets or clears Flag on Row, for tests that stage Verse path rows directly. */
	UE_INTERNAL UE_API void SetVersePathFlagForTesting(ICoreProvider& Storage, RowHandle Row, EVersePathFlag Flag, bool bSet);

	/** Whether Row has a Verse path registry handle, which marks it as owned by a Verse compile. */
	UE_INTERNAL UE_API bool HasVersePathRegistryHandleForTesting(ICoreProvider& Storage, RowHandle Row);

	/** Gives Row a placeholder Verse path registry handle or clears it, for tests of what the editor may change. */
	UE_INTERNAL UE_API void SetVersePathRegistryHandleForTesting(ICoreProvider& Storage, RowHandle Row, bool bHasRegistryHandle);
#endif // WITH_AUTOMATION_WORKER
} // namespace UE::Editor::DataStorage

#undef UE_API
