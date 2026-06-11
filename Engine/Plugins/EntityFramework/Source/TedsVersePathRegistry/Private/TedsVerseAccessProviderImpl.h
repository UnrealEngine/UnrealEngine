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
	virtual EAccessResult CanRead(ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const override;
	virtual EAccessResult CanConstruct(ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const override;
	//~ End IVerseAccessSpecifierProvider

private:
	enum class EAccessVerb : uint8
	{
		Read,
		Write,
		Construct
	};

	// Three-branch dispatch: field rows, type-info rows, VPR-mirrored rows.
	EAccessResult Dispatch(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle TargetRow,
		EAccessVerb Verb) const;

	// Branch 1: entity/component field rows (carry FTedsEntityFieldTag or FTedsComponentFieldTag).
	// Three-phase access model -- runs the per-field check, the declared-type check, and the
	// value-type check (in that order) and combines the results. See CheckField impl for the
	// merge rule.
	EAccessResult CheckField(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Phase 1: per-field access specifier authored on the FieldRow itself. Binary -- returns
	// Full or Hidden only. Missing access column defaults to Internal (Read/Write) or Public
	// (Construct, via the column's default value). Write verb additionally requires FVerseIsVarTag.
	EAccessResult CheckFieldAccess(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Phase 2: access to the field's declared type (independent of the runtime value's actual
	// class). NOT IMPLEMENTED -- the declared type isn't tracked on Field rows today. Stub
	// returns Full until an FVerseFieldDeclaredTypeColumn (or equivalent) is added to the
	// VerseEntityFields table and populated from the UClass*/KeyClass already plumbed through
	// FindOrCreate{Entity,Component}FieldRow.
	EAccessResult CheckDeclaredType(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Phase 3: access to the type of the value the field currently points to. Walks
	// VerseFieldValueOf to the value row, reads its FTypedElementClassTypeInfoColumn, resolves
	// both the TypeInfo row and the corresponding VPR-mirrored VersePath row, then delegates
	// to CheckTypeComposed for the direct-and-ancestor walk.
	EAccessResult CheckValueType(
		ICoreProvider& Storage,
		RowHandle ScopeRow,
		RowHandle FieldRow,
		EAccessVerb Verb) const;

	// Branch 2: type-info rows (carry FTypeInfoTag). Walk-up via ClassHierarchy.
	// Takes both a TypeInfo row (for ancestor walking via TypeInfo::ClassHierarchyName) and the
	// corresponding VersePath row (which carries the FVerse{Read,Write,Constructor}AccessColumn
	// data). Either may be InvalidRowHandle -- direct check is skipped when VersePathRow is
	// invalid, ancestor walk is skipped when TypeInfoRow is invalid.
	EAccessResult CheckTypeComposed(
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
	static EAccessResult Combine(EAccessResult A, EAccessResult B);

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
