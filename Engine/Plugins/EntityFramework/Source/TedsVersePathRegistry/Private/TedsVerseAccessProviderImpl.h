// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IVerseAccessSpecifierProvider.h"
#include "TedsVersePathRegistryFactory.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

// Pimpl that implements IVerseAccessSpecifierProvider. Three-branch dispatch on the
// target row's tag columns: entity/component field rows, type-info rows, VPR-mirrored
// rows. Holds no ICoreProvider reference; storage is supplied per call.
class UTedsVersePathRegistryFactory::FAccessProviderImpl final : public UE::Editor::DataStorage::IVerseAccessSpecifierProvider
{
	using EAccessResult = UE::Editor::DataStorage::EAccessResult;
	using FVerseAccessResult = UE::Editor::DataStorage::FVerseAccessResult;
	using RowHandle = UE::Editor::DataStorage::RowHandle;

public:
	struct FInit
	{
		RelationTypeHandle VersePathChildOfRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
		RelationTypeHandle VersePathSubClassRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
		RelationTypeHandle VersePathImplementsRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
		RelationTypeHandle VersePathGrantsReadAccessRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
		RelationTypeHandle VersePathGrantsWriteAccessRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
		RelationTypeHandle VersePathGrantsConstructionAccessRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	};

	explicit FAccessProviderImpl(const FInit& Init);

	virtual ~FAccessProviderImpl() override = default;

	//~ Begin IVerseAccessSpecifierProvider
	virtual FVerseAccessResult CanRead(ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const override;
	virtual FVerseAccessResult CanConstruct(ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const override;
	//~ End IVerseAccessSpecifierProvider

private:
	enum class EAccessVerb : uint8
	{
		Read,
		Write,
		Construct
	};

	// Three-branch dispatch: field rows, type-info rows, VPR-mirrored rows.
	FVerseAccessResult Dispatch(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle TargetRow,
		EAccessVerb Verb) const;

	// Branch 1: entity/component field rows (carry FTedsEntityFieldTag or FTedsComponentFieldTag).
	// Three-phase access model -- runs the per-field check, the declared-type check, and the
	// value-type check (in that order) and combines the results. See CheckField impl for the
	// merge rule.
	FVerseAccessResult CheckField(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Phase 1: per-field access specifier for FieldRow. Binary: returns Full or Hidden only. The
	// level is not necessarily read off FieldRow. An absent access column means the row never
	// overrode the verb, so resolution walks the archetype chain (see FindFieldAccessSource) and
	// only an exhausted chain falls back to Public, the declared default of all three access columns.
	// Write verb additionally requires FVerseIsVarTag, checked on FieldRow before any resolution.
	EAccessResult CheckFieldAccess(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	/**
	 * Where a Field row's access level for one verb comes from. At most one of these is set: Row when
	 * some Field row in the chain overrode the verb, Object/ObjectSpecifier when no Field row did but
	 * an archetype object's serialized specifier had a value, neither when nothing overrode the verb.
	 *
	 * Two sources exist because a Field row is editor-session state while the specifier on the value
	 * object is what gets serialized. An archetype that has been touched this session has a Field row
	 * and that row is authoritative; a cold-loaded archetype has no compatibility row and therefore
	 * no Field row, and only its serialized specifier survives.
	 */
	struct FFieldAccessSource
	{
		// A Field row in the chain that has the verb's access column; read the level off its column.
		RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;
		// The archetype object whose serialized specifier supplied the level, used only when that archetype has no Field row.
		const UObject* Object = nullptr;
		// That archetype's full serialized specifier. Only the level (GetAccess()) is consumed today;
		// ScopeModulePaths is retained but not yet resolved.
		FVerseAccessSpecifier ObjectSpecifier;
	};

	/**
	 * The source of the access level FieldRow should be judged by, for one verb.
	 *
	 * A Field row that has never had its access overridden has no access column for that verb at
	 * all, so the column's presence IS the override marker. An unoverridden row therefore does not
	 * decide its own access: the value object's archetype does, recursively. That is what makes
	 * editing a prefab take effect on already placed instances with no propagation step to run and
	 * no cache to invalidate.
	 *
	 * The walk is over archetype OBJECTS, not over Field rows, so it survives an archetype that TEDS
	 * has never seen. At each hop the archetype's Field row wins when it has the verb's column; when
	 * the archetype has no Field row at all the serialized specifier on the object is consulted
	 * instead, which is the cold-load case (a level opened without ever opening its prefab asset).
	 * An archetype whose Field row exists but has no column, or whose specifier is unset, is not an
	 * override and the walk continues to the next archetype.
	 *
	 * The object step answers the Read verb only. UBaseVerseSubobject holds a single specifier and
	 * both the seed and ApplyAccess treat it as the read specifier, so using it for write or
	 * construct would invent an override out of a value that means something else.
	 *
	 * Returns a source naming FieldRow itself when FieldRow has the column, otherwise the nearest
	 * override up the archetype chain, otherwise an unset source when nothing overrode this verb
	 * (CheckFieldAccess then applies its Public fallback). The chain is bounded by
	 * VersePathMaxAncestorDepth and stops on a null or self archetype, so a class-default chain
	 * cannot spin.
	 */
	FFieldAccessSource FindFieldAccessSource(
		ICoreProvider& Storage,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Does Row have the Field-row access column belonging to Verb?
	static bool HasFieldAccessColumnForVerb(const ICoreProvider& Storage, RowHandle Row, EAccessVerb Verb);

	// Phase 2: access to the field's declared type. Contractually binary: Full or Hidden, NEVER
	// Partial, and it never sets VisibleTypeRow or VisibleClass. NOT IMPLEMENTED; stub returns Full.
	EAccessResult CheckDeclaredType(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Phase 3: access to the type of the value the field currently points to. Walks
	// VerseFieldValueOf to the value row, reads its FTypedElementClassTypeInfoColumn, resolves
	// both the TypeInfo row and the corresponding VPR-mirrored VersePath row, then delegates
	// to CheckTypeComposed for the direct-and-ancestor walk.
	FVerseAccessResult CheckValueType(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Branch 2: type-info rows (carry FTypeInfoTag). Walk-up via ClassHierarchy.
	// Takes both a TypeInfo row (for ancestor walking via TypeInfo::ClassHierarchyName) and the
	// corresponding VersePath row (which carries the FVerse{Read,Write,Constructor}AccessColumn
	// data). Either may be InvalidRowHandle -- direct check is skipped when VersePathRow is
	// invalid, ancestor walk is skipped when TypeInfoRow is invalid.
	FVerseAccessResult CheckTypeComposed(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle TypeInfoRow,
		RowHandle VersePathRow,
		EAccessVerb Verb) const;

	// Helper: is a single type row accessible from ScopeRow for the given verb?
	bool TypeAccessibleAtRow(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle TypeRow,
		EAccessVerb Verb) const;

	// Resolve a TypeInfo row's corresponding VPR-mirrored VersePath row via the
	// FTypeInfoVersePathColumn that TedsTypeInfoFactory stamps on TypeInfo rows. Returns
	// InvalidRowHandle when the column is absent, the path is empty, or the path string is
	// not registered in VersePathMappingDomain. Shared by CheckValueType and Dispatch's
	// TypeComposed branch to remove a copy-pasted block.
	RowHandle ResolveVersePathForTypeInfo(
		ICoreProvider& Storage,
		RowHandle TypeInfoRow,
		const TCHAR* DebugContext) const;

	// Combine two phase results under the ordering Hidden < Partial < Full -- equivalent to
	// min() over the underlying uint8. Used by CheckField to merge the declared-type and
	// value-type results; any Hidden in either component yields Hidden.
	static FVerseAccessResult Combine(EAccessResult Phase2, const FVerseAccessResult& Phase3);

	// Branch 3: VPR-mirrored rows. Resolves CanRead/CanConstruct via TEDS relation
	// walking on the VersePathChildOf hierarchy for all access levels.
	bool CheckVprRowAccess(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle TargetRow,
		EAccessVerb Verb) const;

	bool ResolveScopedAccess(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle SubjectRow,
		EVerseAccessLevel Level,
		EAccessVerb Verb) const;

	// Returns the VersePathGrants*AccessRelation handle for the given verb.
	RelationTypeHandle SelectGrantsRelation(EAccessVerb Verb) const;

	// Walk VersePathChildOf ancestors until a FVersePathKindModuleTag row is found.
	RowHandle FindEnclosingModule(ICoreProvider& Storage, RowHandle Row) const;

	// Walk VersePathChildOf ancestors until a FVersePathKindClassTag or FVersePathKindInterfaceTag row is found.
	RowHandle FindEnclosingScopeClass(ICoreProvider& Storage, RowHandle Row) const;

	const RelationTypeHandle VersePathChildOfRelation;
	const RelationTypeHandle VersePathSubClassRelation;
	const RelationTypeHandle VersePathImplementsRelation;
	const RelationTypeHandle VersePathGrantsReadAccessRelation;
	const RelationTypeHandle VersePathGrantsWriteAccessRelation;
	const RelationTypeHandle VersePathGrantsConstructionAccessRelation;
};
