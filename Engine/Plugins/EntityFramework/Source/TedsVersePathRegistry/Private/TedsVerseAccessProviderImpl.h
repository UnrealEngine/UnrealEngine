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
	using EVerseAccessVerb = UE::Editor::DataStorage::EVerseAccessVerb;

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
	virtual FVerseAccessResult CanRead(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const override;
	virtual FVerseAccessResult CanConstruct(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const override;
	virtual TOptional<EVerseAccessLevel> GetFieldAccessLevel(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb) const override;
	//~ End IVerseAccessSpecifierProvider

private:
	// The verb selector is public API now; the private alias keeps the existing call sites unchanged.
	using EAccessVerb = UE::Editor::DataStorage::EVerseAccessVerb;

	// Three-branch dispatch: field rows, type-info rows, VPR-mirrored rows.
	FVerseAccessResult Dispatch(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle TargetRow,
		EAccessVerb Verb) const;

	// Branch 1: entity/component field rows (carry FTedsEntityFieldTag or FTedsComponentFieldTag).
	// Three-phase access model -- runs the per-field check, the declared-type check, and the
	// value-type check (in that order) and combines the results. See CheckField impl for the
	// merge rule.
	FVerseAccessResult CheckField(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Phase 1: binary field permission using the original declaration and its declaring scope.
	// Unset access uses Public; a known restriction with missing required scope remains denied.
	// A resolved declaring class must itself be readable from the scope, and Read caps every other verb.
	// Only Read grants implicit permission to the declaring class, and to any scope inside the module of a level
	// that declared the field, since a level is not a class and has no scope of its own. Write also requires FVerseIsVarTag.
	EAccessResult CheckFieldAccess(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	/**
	 * Original field declaration. At most one of Row and Object is set.
	 * A registered Row is authoritative even when its access column is absent. Object and
	 * ObjectSpecifier describe an unregistered declaration's serialized Read policy.
	 */
	struct FFieldAccessSource
	{
		/** Registered field row where the field was declared. */
		RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;

		/** Unregistered declaration object whose serialized Read policy is in ObjectSpecifier. */
		const UObject* Object = nullptr;

		/** Serialized Read policy for Object; unset when the declaration authored none. */
		FVerseAccessSpecifier ObjectSpecifier;
	};

	/**
	 * Stops at the first value that IsFieldDeclaredHere identifies as added, independently of its policy.
	 * Only inherited values follow their archetypes. Unregistered declarations retain their serialized Read
	 * specifier. An explicit column without a value remains supported for empty fields.
	 * Returns an empty source if no declaration can be resolved within VersePathMaxAncestorDepth.
	 */
	FFieldAccessSource FindFieldAccessSource(
		ICoreProvider& Storage,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Does Row have the Field-row access column belonging to Verb?
	static bool HasFieldAccessColumnForVerb(const ICoreProvider& Storage, RowHandle Row, EAccessVerb Verb);

	// The level a resolved source supplies for Verb, or unset when Source names nothing. Shared by
	// CheckFieldAccess and GetFieldAccessLevel so both read a source identically.
	static TOptional<EVerseAccessLevel> ReadLevelFromSource(
		ICoreProvider& Storage, const FFieldAccessSource& Source, EAccessVerb Verb);

	// Phase 2: access to the field's declared type. Contractually binary: Full or Hidden, NEVER
	// Partial, and it never sets VisibleTypeRow or VisibleClass. NOT IMPLEMENTED; stub returns Full.
	EAccessResult CheckDeclaredType(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Phase 3: access to the type of the value the field currently points to. Walks
	// VerseFieldValueOf to the value row, reads its FTypedElementClassTypeInfoColumn, resolves
	// both the TypeInfo row and the corresponding VPR-mirrored VersePath row, then delegates
	// to CheckTypeComposed for the direct-and-ancestor walk.
	FVerseAccessResult CheckValueType(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Branch 2: type-info rows (carry FTypeInfoTag). Walk-up along the superclass chain of the TypeInheritsFrom relation.
	// Takes both a TypeInfo row (for the ancestor walk) and the
	// corresponding VersePath row (which carries the FVerse{Read,Write,Constructor}AccessColumn
	// data). Either may be InvalidRowHandle -- direct check is skipped when VersePathRow is
	// invalid, ancestor walk is skipped when TypeInfoRow is invalid.
	FVerseAccessResult CheckTypeComposed(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle TypeInfoRow,
		RowHandle VersePathRow,
		EAccessVerb Verb) const;

	// Helper: is a single type row accessible from ScopeVersePathRow for the given verb?
	bool TypeAccessibleAtRow(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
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
	// walking on the VersePathChildOf hierarchy for all access levels. Read requires every
	// enclosing definition to be readable too, and caps every other verb.
	bool CheckVprRowAccess(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle TargetRow,
		EAccessVerb Verb) const;

	// True when every VersePathChildOf ancestor of Row is readable from the scope, mirroring the recursive
	// enclosing-definition check in uLang CScope::CanAccess. Row's own access is not checked. An ancestor
	// with no read access column takes uLang's default for a definition with no access specifier.
	bool AreEnclosingDefinitionsReadable(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
		RowHandle Row) const;

	bool ResolveScopedAccess(
		ICoreProvider& Storage,
		RowHandle ScopeVersePathRow,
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
