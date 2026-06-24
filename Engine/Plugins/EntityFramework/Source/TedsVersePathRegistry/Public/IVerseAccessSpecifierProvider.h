// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

#define UE_API TEDSVERSEPATHREGISTRY_API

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

	/**
	 * Tri-state composed access queries dispatching on target row tag columns.
	 * Accepts Field rows (FTedsEntityFieldTag/FTedsComponentFieldTag), Type rows (FTypeInfoTag),
	 * or VPR-mirrored rows (FVersePathReadAccessColumn etc.). Scope row is expected to live in
	 * the Verse path hierarchy so that enclosing module/class can be resolved via VersePathChildOf.
	 */
	class IVerseAccessSpecifierProvider : public IModularFeature
	{
	public:
		virtual ~IVerseAccessSpecifierProvider() = default;

		virtual EAccessResult CanRead(ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const = 0;
		virtual EAccessResult CanConstruct(ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const = 0;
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
} // namespace UE::Editor::DataStorage

#undef UE_API
