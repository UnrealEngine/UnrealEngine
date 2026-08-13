// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#include "VerseFieldsColumns.generated.h"

/** Tag present on every Field row that corresponds to a verse::entity sub-entity. Exclusive with FTedsComponentFieldTag. */
USTRUCT(meta = (DisplayName = "Field row represents a verse entity sub-entity"))
struct FTedsEntityFieldTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** Tag present on every Field row that corresponds to a verse::component. Exclusive with FTedsEntityFieldTag. */
USTRUCT(meta = (DisplayName = "Field row represents a verse component"))
struct FTedsComponentFieldTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** Tag present on every Field row created from a dynamic (live-instanced) field. */
USTRUCT(meta = (DisplayName = "Field row is a dynamic field"))
struct FTedsDynamicFieldTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** Tag: this Field row's value is mutable (var). Absent for let-bound fields. */
USTRUCT(meta = (DisplayName = "Verse field is var-bound (mutable)"))
struct FVerseIsVarTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** Tag: this Field row's binding is final (cannot be overridden in subclasses). Absent on overridable fields. */
USTRUCT(meta = (DisplayName = "Verse field is final"))
struct FVerseIsFinalTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Transient column placed on a Field row when its entity/component was being reinstanced but the
 * new row was not yet assigned. Stores the available (reserved) new row handle so the EntitySyncQuery cleanup
 * processor can retire the Field row if the new entity is never assigned (deleted before adoption).
 * Removed by ClaimPendingFieldRow when the Field row is adopted, and by the cleanup processor when
 * the Field row is retired.
 */
USTRUCT(meta = (DisplayName = "Verse field pending reinstancing"))
struct FVerseFieldPendingReinstancingColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsRowHandle NewRow;
};

/** Holds the value object's FName for reinstancing re-association. Present on every Field row. */
USTRUCT(meta = (DisplayName = "Verse field value object memento"))
struct FObjectValueMementoColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FName ObjectValueMemento;
};

// The access columns below are added per row, not by the FieldTable archetype, because their PRESENCE
// marks the row that declares the field - a Field row exists for every subobject, including inherited
// ones. Absence means only "nothing authored here", so readers walk up the archetype chain, falling
// back to Public only if it yields nothing (see FindFieldAccessSource). Paying for that walk on read is
// what makes editing a declaration take effect everywhere with no propagation step.
//
// Only FVerseReadAccessColumn is seeded today; write and constructor have no serialized source yet.

/** Read access specifier on a Verse Field row. */
USTRUCT(meta = (DisplayName = "Verse Read Access"))
struct FVerseReadAccessColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	EVerseAccessLevel ReadAccess = EVerseAccessLevel::Public;
};

/** Write access specifier on a Verse Field row. Only valid on rows that also carry FVerseIsVarTag. */
USTRUCT(meta = (DisplayName = "Verse Write Access"))
struct FVerseWriteAccessColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	EVerseAccessLevel WriteAccess = EVerseAccessLevel::Public;
};

/** Constructor access specifier on a Verse Field row. */
USTRUCT(meta = (DisplayName = "Verse Constructor Access"))
struct FVerseConstructorAccessColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	EVerseAccessLevel ConstructorAccess = EVerseAccessLevel::Public;
};
