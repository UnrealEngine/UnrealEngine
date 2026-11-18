// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Features/IModularFeature.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/ValueOrError.h"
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

	/** Which access verb a query is about. Write additionally requires the Field row to be var (IsFieldVar). */
	enum class EVerseAccessVerb : uint8
	{
		Read,
		Write,
		Construct
	};

	/** Which Verse rule denied an access query. */
	enum class EVerseAccessDenial : uint8
	{
		AccessLevel, /** SubjectRow's access level doesn't include the scope. */
		SupertypeConstructorAccess, /** SubjectRow's constructor access doesn't include the scope, as a supertype's must. */
		NotAClass, /** Only a class can be constructed. */
		NotAClassOrInterface, /** Only a class or interface can be a supertype. */
		Interface, /** An interface cannot be constructed. */
		Abstract, /** An abstract class cannot be constructed. */
		Final, /** A final class cannot be a supertype. */
		Unspecified /** Denied, with no rule more specific to name. */
	};

	/** Why an access query was denied. */
	struct FVerseAccessDenial
	{
		EVerseAccessDenial Reason = EVerseAccessDenial::Unspecified;

		/** The target, or the definition that hides it. */
		RowHandle SubjectRow = InvalidRowHandle;

		EVerseAccessVerb Verb = EVerseAccessVerb::Read;

		/**
		 * For AccessLevel and SupertypeConstructorAccess, the target's access level that leaves the scope out, so the denial can say 
		 * "only accessible from subpaths of /a/b"
		 */
		EVerseAccessLevel AccessLevel = EVerseAccessLevel::Public;

		/** The class that declares SubjectRow, when SubjectRow is a Field row. */
		RowHandle DeclaringClassRow = InvalidRowHandle;

		/** The field that was asked about, when SubjectRow is the class that declares it. */
		RowHandle DeclaredFieldRow = InvalidRowHandle;
		
		/** The ancestor whose field hides the target, when the target's own field doesn't. */
		RowHandle AncestorRow = InvalidRowHandle;
	};

	/** The answer to an access query. */
	struct FVerseAccessDecision
	{
		bool bAllowed = false;

		/** When allowed, the type to present the target as: its own type, or its nearest readable supertype. Unset when it has no type. */
		RowHandle VisibleTypeRow = InvalidRowHandle;

		/** When allowed, the class to present the target as, e.g. a readable base class when the value's own class is inaccessible. */
		const UClass* VisibleClass = nullptr;

		/** When denied, which rule denied it. */
		FVerseAccessDenial Denial;
	};

	/** Why an access query couldn't be answered: its scope or target can't be resolved. */
	enum class EVerseAccessError : uint8
	{
		ScopeUnresolved, /** There is no scope, and the target needs one. */
		TargetUnresolved /** The target isn't a row the provider can check. */
	};

	/** An access query that couldn't be answered. SubjectRow is the target, when there is one. */
	struct FVerseAccessError
	{
		EVerseAccessError Reason = EVerseAccessError::TargetUnresolved;
		RowHandle SubjectRow = InvalidRowHandle;
	};

	/** An access decision, or the error that kept the query from being answered. */
	using FVerseAccessResult = TValueOrError<FVerseAccessDecision, FVerseAccessError>;

	/**
	 * Composed access queries dispatching on target row tag columns, each answering by the Verse access rules.
	 * Accepts Field rows (IsFieldRow), Type rows (FTypeInfoTag),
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
		virtual FVerseAccessResult CanInherit(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const = 0;

		virtual TOptional<EVerseAccessLevel> GetFieldAccessLevel(
			ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb) const = 0;

		/** Why Denial denied a query, naming who may access the target as the Verse compiler does. */
		virtual FText DescribeDenial(ICoreProvider& Storage, const FVerseAccessDenial& Denial) const = 0;

		/** Why Error kept a query from being answered. */
		virtual FText DescribeError(ICoreProvider& Storage, const FVerseAccessError& Error) const = 0;
	};

	/** Returns the active provider, or nullptr if the TedsVersePathRegistry module is not running. */
	UE_API IVerseAccessSpecifierProvider* GetVerseAccessSpecifierProvider();

	/**
	 * Reconstructs the canonical Verse path string for a VPR-mirrored row by walking
	 * VersePathChildOf to the root. Segments separated by '.' when the parent is a class
	 * or interface row, otherwise by '/'. The walk stops below the root, which is not part of any path, and the root
	 * itself returns "/". Returns an empty string for invalid rows, rows with no name segments, or rows whose top
	 * ancestor has no name segment.
	 *
	 * Single canonical encoder shared by the sync writer and any caller that needs to
	 * round-trip a row into a stable path string (e.g. presave hooks persisting scope
	 * grants into asset metadata).
	 */
	UE_API FString GetVersePathStringForRow(ICoreProvider& Storage, RowHandle Row);

	/**
	 * The editor-only Verse path root, "/", which every top-level Verse path row is a child of. It sits in no module, so as an editing scope it
	 * sees only Public members, which is what a consumer outside every module sees. InvalidRowHandle until the registry has registered.
	 */
	UE_INTERNAL UE_API RowHandle GetVersePathRootRow(const ICoreProvider& Storage);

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
	 * 2. lowercase the domain segment (everything up to the second '/') with FVersePath::MakeKeyString.
	 *     Verse domains are case-insensitive, and FVersePath keeps the domain's case as written.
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
	 * Returns InvalidRowHandle when FieldRow is not an entity or component Field row (see
	 * IsFieldRow), the owner cannot be resolved, or the owner has no declaring class (level-owned fields).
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
