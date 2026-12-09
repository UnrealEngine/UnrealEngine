// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Misc/Optional.h"
#include "Templates/ValueOrError.h"
#include "UObject/WeakObjectPtr.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

class UObject;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	enum class EVerseAccessVerb : uint8;
}

namespace UE::EntityEditor::AccessSpecifier
{
	/** Which Field-row access column an operation targets. */
	enum class EFieldAccessVerb : uint8
	{
		Read,  // Authored read access; edits mirror UBaseVerseSubobject::VerseAccessibility
		Write, // Authored write access; TEDS only (no serialized home yet)
	};

	/** One selected value object paired with its owning Field row. */
	struct FFieldAccessTarget
	{
		TWeakObjectPtr<UObject> ValueObject;
		UE::Editor::DataStorage::RowHandle FieldRow = UE::Editor::DataStorage::InvalidRowHandle;
	};

	/**
	 * Whether Object's field access can be edited: never a class default object, which a prefab's root is, or an instance placed in a
	 * level. A prefab's own entities and components can, including while the in-place editor mode edits them in the level editor world.
	 */
	bool CanEditFieldAccessOn(const UObject& Object);

	/**
	 * Walks each object -> value row (compatibility) -> Field row (VerseFieldValueOf).
	 * Objects with no assigned row or no Field row are skipped. Returns one target per
	 * resolved Field row (deduplicated).
	 */
	TArray<FFieldAccessTarget> ResolveFieldAccessTargets(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<TWeakObjectPtr<UObject>> Objects);

	/**
	 * The level shared by every target for the verb, or an unset optional when the targets disagree
	 * ("mixed") or Targets is empty.
	 *
	 * Resolved through IVerseAccessSpecifierProvider, so a target with no access column of its own reports
	 * the level it inherits from the archetype that declares the field rather than the column default.
	 * Public when nothing in the chain declares the verb, or when the provider is unavailable.
	 */
	TOptional<EVerseAccessLevel> ComputeCommonAccess(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb);

	/** True when every target's Field row is var (IsFieldVar; write access only applies to var fields). */
	bool AllTargetsAreVar(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets);

	/**
	 * True when every target's Field row represents its own Verse field's declaration, i.e. the selected
	 * entity/component was added on the object that owns it rather than inherited from its archetype
	 * (VerseFields::IsFieldDeclaredHere). Empty Targets yields false.
	 *
	 * An access specifier belongs to a Verse field's declaration, and an inherited presence is not a
	 * redeclaration even though it has a Field row of its own, so a selection containing one cannot be authored.
	 */
	bool AllTargetsDeclaredHere(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets);

	/** The access levels GetAllowedFieldAccessLevels offers on every target for the verb, in display order. Empty when Targets is empty. */
	TArray<EVerseAccessLevel> GetCommonAllowedAccessLevels(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb);

	/**
	 * Sets one field's Verb access to NewValue. CanSetFieldAccess is checked first, so a refusal changes nothing. Then calls Modify() on
	 * ValueObject so the edit (and its FactoryTransactionAnnotation snapshot) rides the caller's transaction, writes the Field row, and for
	 * Read also mirrors the value into UBaseVerseSubobject::VerseAccessibility (the serialization workaround); the Field row remains the
	 * conceptual source of truth. Caller is responsible for the FScopedTransaction.
	 */
	TValueOrError<void, UE::UnifiedError::FError> ApplyFieldAccess(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UObject& ValueObject,
		UE::Editor::DataStorage::RowHandle FieldRow,
		UE::Editor::DataStorage::EVerseAccessVerb Verb,
		EVerseAccessLevel NewValue);

	/**
	 * ApplyFieldAccess on every target. Targets it refuses are skipped with a warning, such as an inherited field, whose column would
	 * shadow the archetype it should resolve through. Caller is responsible for the FScopedTransaction.
	 */
	void ApplyAccess(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb,
		EVerseAccessLevel NewValue);
}
