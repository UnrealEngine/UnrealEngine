// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtr.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

class UObject;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::EntityEditor::AccessSpecifier
{
	/** Which Field-row access column an operation targets. */
	enum class EFieldAccessVerb : uint8
	{
		Read,  // FVerseReadAccessColumn; edits mirror UBaseVerseSubobject::VerseAccessibility
		Write, // FVerseWriteAccessColumn; TEDS only (no serialized home yet)
	};

	/** One selected value object paired with its owning Field row. */
	struct FFieldAccessTarget
	{
		TWeakObjectPtr<UObject> ValueObject;
		UE::Editor::DataStorage::RowHandle FieldRow = UE::Editor::DataStorage::InvalidRowHandle;
	};

	/**
	 * Walks each object -> value row (compatibility) -> Field row (VerseFieldValueOf).
	 * Objects with no assigned row or no Field row are skipped. Returns one target per
	 * resolved Field row (deduplicated).
	 */
	TArray<FFieldAccessTarget> ResolveFieldAccessTargets(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<TWeakObjectPtr<UObject>> Objects);

	/**
	 * The value shared by every target's column for the verb, or an unset optional when the
	 * targets disagree ("mixed") or Targets is empty. A missing column reads as Public
	 * (the column default).
	 */
	TOptional<EVerseAccessLevel> ComputeCommonAccess(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb);

	/** True when every target's Field row carries FVerseIsVarTag (write access only applies to var fields). */
	bool AllTargetsAreVar(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets);

	/**
	 * True when every target's verse-path row, or one of its ancestors, carries
	 * FVersePathEpicInternalTag. Resolved per target:
	 * Field row -> parent entity row (VerseFieldOf) -> UObject -> UClass::GetVersePath() ->
	 * verse-path row (VersePathMappingDomain) -> walk VersePathChildOf.
	 * Any unresolvable step yields false.
	 */
	bool AllScopesAllowEpicInternal(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets);

	/**
	 * Writes NewValue to every target's Field-row column for the verb, calling Modify() on each
	 * value object first so the edit (and its FactoryTransactionAnnotation snapshot) rides the
	 * caller's transaction. For the Read verb, also mirrors the value into
	 * UBaseVerseSubobject::VerseAccessibility (the serialization workaround); the Field row
	 * remains the conceptual source of truth. Caller is responsible for the FScopedTransaction.
	 */
	void ApplyAccess(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb,
		EVerseAccessLevel NewValue);
}
