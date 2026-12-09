// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Misc/Build.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

class ITransactionObjectAnnotation;
class UClass;
class UObject;

#define UE_API TEDSVERSEENTITYFIELDS_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	struct IQueryContext;
}

// Errors returned by the Verse field functions below.
UE_DECLARE_ERROR_MODULE(UE_API, UE::EntityEditor::VerseFields);
UE_DECLARE_ERROR(UE_API, UE::EntityEditor::VerseFields, 1, NotAFieldRow, "Row {Row} is not an assigned Verse field row.", (uint64, Row, 0));
UE_DECLARE_ERROR(UE_API, UE::EntityEditor::VerseFields, 2, FieldNotDeclaredHere,
	"Field row {Row} doesn't declare its Verse field, so an access level can't be authored on it.", (uint64, Row, 0));
UE_DECLARE_ERROR(UE_API, UE::EntityEditor::VerseFields, 3, NoValueName, "Field row {Row} has no value name.", (uint64, Row, 0));
UE_DECLARE_ERROR(UE_API, UE::EntityEditor::VerseFields, 4, FieldNotVar, "Field row {Row} is let-bound, so it has no write access.", (uint64, Row, 0));

namespace UE::EntityEditor::VerseFields
{
	using UE::Editor::DataStorage::RowHandle;

	/** Which access specifier of a Verse field is being addressed. */
	enum class EVerseFieldAccessVerb : uint8
	{
		Read,
		Write,
		Construct,
	};

	/**
	 * Returns true when the teds.VerseEntityFields.Enable CVar is non-zero. External callers
	 * should gate every Field-row mutation and any helper that mirrors the retire pattern with
	 * this query so disabling the CVar matches pre-feature behaviour bit for bit.
	 */
	UE_API bool IsEnabled();

	/** The relation types that link a Field row to its owner and to its value. */
	struct FFieldRelationTypes
	{
		/** Subject = Field row, Object = the entity row that owns it. */
		UE::Editor::DataStorage::RelationTypeHandle VerseFieldOf = UE::Editor::DataStorage::InvalidRelationTypeHandle;
		/** Subject = value row, Object = Field row. */
		UE::Editor::DataStorage::RelationTypeHandle VerseFieldValueOf = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	};

	/**
	 * Registers the VerseFieldOf and VerseFieldValueOf relation types, or finds them when they already are. Factories
	 * register their tables in no fixed order, so any factory that registers a table with these types as relations
	 * in its composition calls this first. Registers regardless of IsEnabled.
	 */
	UE_INTERNAL UE_API FFieldRelationTypes RegisterFieldRelationTypes(UE::Editor::DataStorage::ICoreProvider& Storage);

	/**
	 * Find or create a Field row representing a verse entity sub-entity.
	 * Callable from non-processor contexts.
	 * Returns the Field row on success
	 * InvalidRowHandle when the CVar is disabled or when ParentEntityRow / EntityRow is unassigned.
	 */
	UE_INTERNAL UE_API RowHandle FindOrCreateEntityFieldRow(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		RowHandle ParentEntityRow,
		RowHandle EntityRow,
		UClass* EntityClass,
		FName EntityFName);

	/**
	 * Processor-callback overload: called from within an IQueryContext.
	 * Cross-row work is dispatched via IQueryContext::PushCommand.
	 */
	UE_INTERNAL UE_API RowHandle FindOrCreateEntityFieldRow(
		UE::Editor::DataStorage::IQueryContext& Context,
		RowHandle ParentEntityRow,
		RowHandle EntityRow,
		UClass* EntityClass,
		FName EntityFName);

	/** Find or create a Field row representing a verse component. */
	UE_INTERNAL UE_API RowHandle FindOrCreateComponentFieldRow(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		RowHandle ParentEntityRow,
		RowHandle ComponentRow,
		UClass* KeyClass,
		FName ComponentFName);

	/** Processor-callback overload. */
	UE_INTERNAL UE_API RowHandle FindOrCreateComponentFieldRow(
		UE::Editor::DataStorage::IQueryContext& Context,
		RowHandle ParentEntityRow,
		RowHandle ComponentRow,
		UClass* KeyClass,
		FName ComponentFName);

	/**
	 * The Field row whose value object is ValueRow (via VerseFieldValueOf). At most one such row
	 * exists per value; the relation is not registered exclusive, so the adopt path maintains the
	 * invariant manually and this query takes the first linked row. Returns InvalidRowHandle when
	 * the CVar is disabled, ValueRow is unassigned, or no Field row is linked.
	 */
	UE_API RowHandle FindFieldRowForValue(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle ValueRow);

	/**
	 * Whether this value was added to its owner rather than inherited through archetype initialization.
	 * An absent override record preserves the existing permissive behavior and returns true.
	 * Cooked packages don't save the override record, so their values are judged by archetype instead.
	 * Independent of field registration and whether an access setting was authored.
	 */
	UE_API bool IsFieldDeclaredHere(const UObject& ValueObject);

	/**
	 * True when FieldRow speaks for its Verse field's declaration: the subobject it points at was added
	 * on the object that owns it rather than copied from that object's archetype. A row exists per
	 * subobject, so an inherited presence has one too; this is the gate on both seeding an access column
	 * and offering the specifier for edit, since a derived prefab must not retarget what its parent declared.
	 *
	 * Answered from the value object's overridable-serialization record. An object with no record is
	 * reported as declared here, so true means "added here, or nothing on record says otherwise", and it
	 * does not imply the row has an access column. False when the CVar is disabled, FieldRow is
	 * unassigned, the VerseFieldValueOf relation is unregistered, or the value object cannot be resolved.
	 */
	UE_API bool IsFieldDeclaredHere(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/** True when Row is a Field row for a verse entity sub-entity or a verse component. */
	UE_INTERNAL UE_API bool IsFieldRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle Row);

	/** True when the field is var-bound (mutable). False for let-bound fields. Only Field rows carry the var tag, so any other row is also false. */
	UE_INTERNAL UE_API bool IsFieldVar(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/** True when the field's binding is final. False for overridable fields. Only Field rows carry the final tag, so any other row is also false. */
	UE_INTERNAL UE_API bool IsFieldFinal(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/** Marks the field var-bound or let-bound. Returns an error when FieldRow is not an assigned Field row. */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SetFieldVar(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		bool bIsVar);

	/** Marks the field final or overridable. Returns an error when FieldRow is not an assigned Field row. */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SetFieldFinal(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		bool bIsFinal);

	/**
	 * The field's access level for Verb, taken from where the field is declared, and Public when nothing authors one. Returns an error when
	 * FieldRow is not a Field row, or FieldNotVar for Write on a let-bound field.
	 */
	UE_INTERNAL UE_API TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> GetFieldAccess(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		EVerseFieldAccessVerb Verb);

	/**
	 * Sets the field's access level (public, private, ...) for Verb. Returns an error when FieldRow is not a Field row, for Write on a
	 * let-bound field, or when it doesn't declare its Verse field, such as an inherited field, since only the declaration can set it.
	 * Doesn't check the level against Verse's rules; UE::Editor::DataStorage::SetFieldAccess does, and is the one callers should use.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SetFieldAccess(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		EVerseFieldAccessVerb Verb,
		EVerseAccessLevel NewAccess);

	/** Activated whenever a field's access level is written, including by undo and redo, so processors can refresh what depends on it. */
	inline const FName FieldAccessChangedActivationName = TEXT("VerseFields.FieldAccessChanged");

	/** The entity row that owns FieldRow (the VerseFieldOf object), invalid when it has none. Returns an error when FieldRow is not a Field row. */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetFieldOwnerRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/**
	 * The row holding FieldRow's value object (the VerseFieldValueOf subject), invalid when it has none. Returns an error when FieldRow is
	 * not a Field row.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetFieldValueRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/**
	 * Replaces the name the value object had when FieldRow adopted it, used to re-match the field after
	 * reinstancing. Returns the previous name so the caller can roll back.
	 */
	UE_INTERNAL UE_API TValueOrError<FName, UE::UnifiedError::FError> SetFieldValueName(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		FName NewName);

	/** Removes every Field row owned by OwnerRow. Returns how many were removed, 0 when OwnerRow is unassigned. */
	UE_INTERNAL UE_API int32 RemoveFieldRowsOwnedBy(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle OwnerRow);

	/**
	 * Dispatched once per reinstancing pass from verse::entity::OnObjectsReInstantiated.
	 * Transfers entity-side relations from old rows onto new rows. No-op when CVar disabled.
	 */
	UE_API void OnObjectsReinstancedForVerseRows(
		const TMap<UObject*, UObject*>& OldToNewMap);

	/** What RemoveFieldValue did with the field a removed value belonged to. */
	enum class ERemovedFieldValue : uint8
	{
		/** The value had no field, ValueRow is unassigned or the CVar is disabled. */
		NoField,
		/** The value was declared here, so its field row was destroyed. */
		FieldDestroyed,
		/** The value was inherited, so its field row was kept without a value link. */
		FieldKept,
	};

	/**
	 * Call before a component or entity value is really removed (a delete, a reinstance with no replacement). A component or
	 * entity field models a Verse optional field (?Mesh), which TEDS represents virtually until Verse supports optional fields.
	 * When IsFieldDeclaredHere(ValueObject) holds, the value was added on this object and deleting it deletes the declaration, so
	 * the field row is destroyed with both relations and any pending-reinstancing state; undo restores the value with its
	 * serialized read access, and the field created for it re-seeds that access. When the value came from an archetype or parent
	 * prefab, deleting it records an absence (?Mesh<override> := false) and the field still exists, so the row is kept: only its
	 * VerseFieldValueOf link is severed and its owner is tagged with FVerseFieldMayHaveOrphansTag, so a restore or undo relinks
	 * the same row by name.
	 */
	UE_API ERemovedFieldValue RemoveFieldValue(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle ValueRow,
		const UObject& ValueObject);

	/**
	 * Tells the next field resolution under OwnerRow to look for a field that lost its value link. Call it when a value row is
	 * removed and may come back, such as on undo/redo. No-op when the CVar is disabled or OwnerRow is unassigned.
	 */
	UE_INTERNAL UE_API void MarkFieldOwnerMayHaveOrphans(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle OwnerRow);

	/**
	 * The VerseFieldValueOf relation type (Subject = value row, Object = Field row). Module-level Verse instances also use it to link their value
	 * straight to a VersePath declaration row, which is not a Field row. For those links, for caching the handle for query callbacks, or for
	 * reading a link whose value row is unassigned; prefer the functions above otherwise. InvalidRelationTypeHandle when it is not registered.
	 */
	UE_INTERNAL UE_API UE::Editor::DataStorage::RelationTypeHandle FindFieldValueOfRelationType(
		const UE::Editor::DataStorage::ICoreProvider& Storage);

	/** Where a field's access is declared: the first object up the value's archetype chain that declares the field. */
	struct FFieldDeclaration
	{
		/** The declaring Field row, when the declaration is registered in TEDS. */
		RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;

		/** The declaring object, when the declaration isn't registered. Only found for Read. */
		const UObject* Object = nullptr;

		/** The access level the declaration authors for the verb, or unset when it authors none. */
		TOptional<EVerseAccessLevel> AuthoredAccess;
	};

	/**
	 * Finds where FieldRow's access for Verb is declared. Empty when no declaration is found. For the access provider, which checks the
	 * declaring scope as well as the level; use GetFieldAccess otherwise.
	 */
	UE_INTERNAL UE_API FFieldDeclaration FindFieldDeclaration(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		EVerseFieldAccessVerb Verb);

#if WITH_EDITOR
	/**
	 * Undo support for the Field row of a verse::entity or verse::component, whose state lives in TEDS where transactions don't record it.
	 * Return this from FactoryTransactionAnnotation, with a null ValueObject for the default instance, and pass it back from PostEditUndo.
	 */
	UE_INTERNAL UE_API TSharedPtr<ITransactionObjectAnnotation> MakeFieldTransactionAnnotation(const UObject* ValueObject);

	/** Puts ValueObject's Field row back to the state Annotation captured. Annotation must come from MakeFieldTransactionAnnotation. */
	UE_INTERNAL UE_API void RestoreFieldTransactionAnnotation(const UObject& ValueObject, const ITransactionObjectAnnotation& Annotation);
#endif // WITH_EDITOR

#if WITH_AUTOMATION_WORKER
	/** The access level authored on this exact row, without looking up the declaration, for tests. Unset when it has none. */
	UE_INTERNAL UE_API TOptional<EVerseAccessLevel> FindAuthoredFieldAccessForTesting(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		EVerseFieldAccessVerb Verb);

	/** Authors Access on this exact Field row without the declaration check, for tests; unset removes it. Errors when not a Field row. */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SetAuthoredFieldAccessForTesting(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		EVerseFieldAccessVerb Verb,
		TOptional<EVerseAccessLevel> Access);

	/** Stages a bare entity Field row for tests. Owner and value may be invalid; returns InvalidRowHandle if a given row is unassigned. */
	UE_INTERNAL UE_API RowHandle AddEntityFieldRowForTesting(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle OwnerRow,
		RowHandle ValueRow,
		FName ValueName);

	/** Stages a bare component Field row for tests. Same rules as AddEntityFieldRowForTesting. */
	UE_INTERNAL UE_API RowHandle AddComponentFieldRowForTesting(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle OwnerRow,
		RowHandle ValueRow,
		FName ValueName);
#endif // WITH_AUTOMATION_WORKER
}

#undef UE_API
