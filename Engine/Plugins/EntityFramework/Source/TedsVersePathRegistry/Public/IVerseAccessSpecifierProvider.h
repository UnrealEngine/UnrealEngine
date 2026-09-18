// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Features/IModularFeature.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#define UE_API TEDSVERSEPATHREGISTRY_API

class UClass;
class UObject;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;

	/** Feature name for use with GetVerseAccessSpecifierProvider(). */
	UE_API const extern FName VerseAccessSpecifierFeatureName;

	/**
	 * Mapping domain name for verse path string to TEDS row handle lookups.
	 * Use with ICoreProvider::LookupMappedRow(VersePathMappingDomain, FMapKeyView(versePath)).
	 */
	UE_API const extern FName VersePathMappingDomain;

	/** Names of the Verse Path tables registered by TedsVersePathRegistry. */
	UE_API const extern FName VersePathTableName;
	UE_API const extern FName VersePathDomainTableName;
	UE_API const extern FName VersePathModuleTableName;
	UE_API const extern FName VersePathClassTableName;
	UE_API const extern FName VersePathInterfaceTableName;
	UE_API const extern FName VersePathFunctionTableName;
	UE_API const extern FName VersePathFieldTableName;
	UE_API const extern FName VersePathAliasTableName;

	/**
	 * Depth bound for VersePathChildOf ancestor walks. Guards loops that traverse from a
	 * row to its enclosing module or to the path root against pathological cycles (none
	 * should exist in well-formed VPR data; this is a defensive ceiling, not a tunable).
	 * Deep enough for any realistic verse module nesting (Domain / Module / submodule /
	 * Class / nested Class / field / ...) with plenty of headroom.
	 */
	inline constexpr int32 VersePathMaxAncestorDepth = 64;

	/** Relation type names. Look up handles via ICoreProvider::FindRelationType(). */
	UE_API const extern FName VersePathChildOfRelationName;
	UE_API const extern FName VersePathSubClassRelationName;
	UE_API const extern FName VersePathImplementsRelationName;
	UE_API const extern FName VersePathGrantsReadAccessRelationName;
	UE_API const extern FName VersePathGrantsWriteAccessRelationName;
	UE_API const extern FName VersePathGrantsConstructionAccessRelationName;

	/** Tri-state result for composed access queries. */
	enum class EAccessResult : uint8
	{
		Hidden, /** Not visible at all from the scope. */
		Partial, /** Visible, but the value's runtime type is clamped to a readable ancestor. */
		Full /** Visible as the value's actual type. */
	};

	/** Which access verb a query is about. Write additionally requires FVerseIsVarTag on the Field row. */
	enum class EVerseAccessVerb : uint8
	{
		Read,
		Write,
		Construct
	};

	/**
	 * The outcome of an access query
	 *
	 * Identity of Result:
	 *   Full    - Query returns true.  If the target has a type (ie. is a value), the full target type may be displayed.
	 *   Partial - Query returns true.  If the target has a type it is not fully accessible.  VisibleTypeRow + VisibleClass populated with upcastable type.
	 *   Hidden  - Query returns false.
	 *
	 * VisibleTypeRow is the type row that the editor should present the result as. VisibleClass is a convenience mirror for consumers that are still UClass-typed
	 * and is expected to be removed once they move to rows.
	 *
	 * A Full result may legitimately carry no identity, for example, the target may be a non-type VersePath row (module, function),
	 * a Field row with no value. Callers must handle that and must not treat it as an error.
	 *
	 * Pointers are valid for the duration of the call only; do not cache VisibleClass across frames.
	 */
	struct FVerseAccessResult
	{
		EAccessResult Result = EAccessResult::Hidden;
		RowHandle VisibleTypeRow = InvalidRowHandle;
		const UClass* VisibleClass = nullptr;
	};

	/**
	 * Tri-state composed access queries dispatching on target row tag columns.
	 * Accepts Field rows (FTedsEntityFieldTag/FTedsComponentFieldTag), Type rows (FTypeInfoTag),
	 * or VPR-mirrored rows (FVersePathReadAccessColumn etc.). ScopeVersePathRow must be a
	 * VersePathMappingDomain row (a module or class row, not an editing scope row); obtain it via
	 * UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow. The enclosing module and class are
	 * resolved from it via VersePathChildOf.
	 */
	class IVerseAccessSpecifierProvider : public IModularFeature
	{
	public:
		virtual ~IVerseAccessSpecifierProvider() = default;

		virtual FVerseAccessResult CanRead(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const = 0;
		virtual FVerseAccessResult CanConstruct(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const = 0;

		virtual TOptional<EVerseAccessLevel> GetFieldAccessLevel(
			ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb) const = 0;
	};

	/** Returns the active provider, or nullptr if the TedsVersePathRegistry module is not running. */
	UE_API IVerseAccessSpecifierProvider* GetVerseAccessSpecifierProvider();

	/**
	 * Reconstructs the canonical Verse path string for a VPR-mirrored row by walking
	 * VersePathChildOf to the root. Segments separated by '.' when the parent is a class
	 * or interface row, otherwise by '/'. Returns an empty string for invalid rows, rows
	 * with no name segments, or rows whose top ancestor has no name segment.
	 *
	 * Single canonical encoder shared by the sync writer and any caller that needs to
	 * round-trip a row into a stable path string (e.g. presave hooks persisting scope
	 * grants into asset metadata).
	 */
	UE_API FString GetVersePathStringForRow(ICoreProvider& Storage, RowHandle Row);

	/**
	 * Index of the last '/' or '.' separator in a Verse path, or INDEX_NONE. '.' counts as a
	 * separator only when the path has 2+ '/' characters -- a workaround for the Verse compiler
	 * emitting '.' before data fields (e.g. "/domain.com/Module/Class.Field").
	 */
	UE_API int32 FindLastVersePathSeparator(FStringView Path);

	/**
	 * Converts a Verse path string into the exact key form used to intern and resolve rows in
	 * VersePathMappingDomain. Two normalizations are done:
	 * 1. Force the final separator to '/' (the Verse compiler emits '.' before data fields, e.g.
	 *     "/domain.com/Module/Class.Field", where the canonical separator is '/').  This is a workaround for
	 *     a bug when getting verse paths of properties out of the UObject system
	 * 2. lowercase the domain segment (everything up to the second '/'), mirroring
	 *     FVersePath::TryMake's NormalizeDomainCase.
	 */
	UE_API FString NormalizeVersePathForLookup(FStringView Path);

	/**
	 * The VersePathMappingDomain VersePath row of the declaring class of SourceObject. Walks to
	 * SourceObject's outermost object, requires that object to be its class's CDO, and maps the
	 * class's Verse path to a row. Returns InvalidRowHandle when the root is not a CDO (worlds,
	 * placed instances), the class has no valid Verse path, or the mapped row is missing or is
	 * not a class row.
	 */
	UE_INTERNAL UE_API RowHandle ResolveObjectDeclaringClassVersePathRow(ICoreProvider& Storage, const UObject& SourceObject);

	/**
	 * The VersePathMappingDomain VersePath row of the class that declares the field behind FieldRow. Takes one
	 * VerseFieldOf hop to the field's owner and resolves that owner via ResolveObjectDeclaringClassVersePathRow.
	 * Returns InvalidRowHandle when FieldRow is not an entity or component Field row (FTedsEntityFieldTag /
	 * FTedsComponentFieldTag), the owner cannot be resolved, or the owner has no declaring class (level-owned fields).
	 */
	UE_INTERNAL UE_API RowHandle ResolveFieldDeclaringClassVersePathRow(ICoreProvider& Storage, RowHandle FieldRow);

	/** Set access levels for a newly created VersePath class row. */
	struct FVersePathClassRowParams
	{
		EVerseAccessLevel ReadAccess        = EVerseAccessLevel::Public;
		EVerseAccessLevel ConstructorAccess = EVerseAccessLevel::Internal;

		// Set when the levels above came from an asset's persisted policy rather than these defaults.
		bool bAuthored = false;

		// Scope module paths granted read access; only meaningful when ReadAccess is Scoped.
		TArray<FString> ReadGrantPaths;

		// Scope module paths granted construct access; only meaningful when ConstructorAccess is Scoped.
		TArray<FString> ConstructGrantPaths;
	};

	/**
	 * Finds or creates the Verse path row for Class and sets Params on it. Returns a compile-adopted
	 * class row untouched, promotes a Domain or Undetermined stub, and returns InvalidRowHandle on a
	 * collision with any other kind, an invalid Verse path, or when TEDS is not ready.
	 * For a prefab class, member rows are reconciled via SyncVersePathClassMemberRows before
	 * returning; a compile-adopted class row bypasses that as well. Game thread only.
	 */
	UE_API RowHandle CreateVersePathClassRow(
		ICoreProvider& Storage, const UClass& Class, const FVersePathClassRowParams& Params = {});

	/**
	 * Reconciles the Data kind member rows under Class's Verse path row with the class CDO's
	 * current OwnedEntities and Components arrays: missing member rows are created (mirroring the
	 * Verse compile path's shape: field table, ReadAccess Internal, ChildOf to the class row),
	 * existing ones have their name segment and read access refreshed, and stale ones are removed
	 * together with their key mappings. Rows adopted by a compile (non-zero
	 * FVersePathRegistryHandleColumn) are never touched and rows targeted by a grant relation are
	 * never removed. Does nothing when Class has no mapped row, is not a prefab, or has no CDO.
	 * Safe to call on every edit of the prefab's members. Game thread only.
	 */
	UE_API void SyncVersePathClassMemberRows(ICoreProvider& Storage, const UClass& Class);

	/**
	 * Moves the row mapped at OldVersePath to Class's current Verse path and recomputes the name
	 * segment, ancestry and Epic internal tag; the access columns are left alone. OldVersePath need
	 * not be normalized. Returns InvalidRowHandle when the destination is occupied by a different
	 * live row or no live row is mapped at OldVersePath. Descendant rows keep their ChildOf edges
	 * and are re-keyed under the new path; a descendant whose destination key is occupied loses its
	 * old mapping instead of clobbering the occupant. Game thread only.
	 */
	UE_API RowHandle RenameVersePathClassRow(
		ICoreProvider& Storage, FStringView OldVersePath, const UClass& Class);

	/**
	 * Removes the row at VersePath and its mapping. A row that is not a class row, was adopted by a
	 * compile (non-zero FVersePathRegistryHandleColumn), or is the target of any grant relation is
	 * left in place. Descendant rows are destroyed by the VersePathChildOf cascade; only their key
	 * mappings are removed here, since the cascade does not clean those up. Game thread only.
	 */
	UE_API void RemoveVersePathClassRow(ICoreProvider& Storage, FStringView VersePath);
} // namespace UE::Editor::DataStorage

#undef UE_API
