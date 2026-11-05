// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/WeakObjectPtr.h"

class IDetailLayoutBuilder;
class UObject;

namespace UE::EntityEditor::AccessSpecifier
{
	/**
	 * Suppression predicate for the entity/component details panel access section.
	 * Returns true (suppress) when any object is:
	 *   - the input is empty;
	 *   - a CDO (RF_ClassDefaultObject) - the prefab root object, not field-access-authored here; or
	 *   - a non-archetype object whose GetWorld() has WorldType == EWorldType::Editor (a real level
	 *     instance, out of scope).
	 *
	 * Archetype objects (RF_ArchetypeObject) are always allowed: they are the prefab's authored child
	 * entities/components, edited both in the standalone prefab editor and by the in-place editor
	 * mode - which places them in the level editor world, so they must stay editable there despite
	 * sharing the level editor's world. RF_ArchetypeObject is the entity editor's prefab-archetype
	 * signal (mirrors EntityTypedElementInterfaces).
	 *
	 * This is a pure UObject / world inspection; the "no Field row" case is handled by
	 * TryAddAccessCategory after target resolution.
	 */
	bool ShouldSuppress(TConstArrayView<TWeakObjectPtr<UObject>> Objects);

	/**
	 * Adds the "Access Specifiers" category to the layout if access specifiers are enforced (see
	 * AreAccessSpecifiersEnforced) and the current selection resolves to one or more Field rows.
	 * The category edits the Field rows directly (field-row-first): a Read access combo always,
	 * and a Write access combo only when every Field row is var.
	 */
	void TryAddAccessCategory(IDetailLayoutBuilder& Layout);

	/**
	 * Variant for customizations that wrap the selection (e.g. AEntityProxyActor). Pass the
	 * unwrapped verse::entity / verse::component pointers as Objects.
	 */
	void TryAddAccessCategory(IDetailLayoutBuilder& Layout,
							TConstArrayView<TWeakObjectPtr<UObject>> Objects);
}
