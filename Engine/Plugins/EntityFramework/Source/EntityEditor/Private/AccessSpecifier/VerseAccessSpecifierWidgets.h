// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Columns/VerseAccessSpecifierColumns.h"
#include "Containers/ArrayView.h"
#include "IVerseAccessSpecifierProvider.h"
#include "UObject/WeakObjectPtr.h"

class FProperty;
class IDetailLayoutBuilder;
class IDetailPropertyRow;
class IPropertyHandle;
class UObject;
struct FSubobjectData;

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

	/** How content the previewed path can't see is labelled in Mode. */
	FText GetAccessPreviewMarkLabel(EVerseAccessPreviewMode Mode);

	/** Whether a subobject editor row is marked because the previewed path can't see it. */
	bool IsAccessPreviewMarked(const FSubobjectData& SubobjectData);

	/** How a subobject editor row's mark reads. Empty when it isn't marked. */
	FText GetAccessPreviewMarkLabel(const FSubobjectData& SubobjectData);

	/** Why the previewed path can't see a subobject editor row, for its tooltip. Empty when it isn't marked. */
	FText GetAccessPreviewMarkToolTip(const FSubobjectData& SubobjectData);

	/** The access preview for the objects a details customization shows, read once per layout. */
	struct FDetailsAccessPreview
	{
		/** Null when data storage isn't available. */
		UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
		/** The preview in effect. Inactive when there is none. */
		FVerseAccessPreviewColumn AccessPreview;
		/** Denied when the previewed path can't reach one of the objects, which denies all of their properties. */
		UE::Editor::DataStorage::FVerseAccessDecision ObjectsDecision{ .bAllowed = true };

		/** Whether the previewed path can read Property on the objects. Always allowed without a preview. */
		UE::Editor::DataStorage::FVerseAccessDecision GetPropertyDecision(const FProperty& Property) const;
	};

	/** Reads the access preview of the current scope and checks every one of Objects can be reached from it. */
	FDetailsAccessPreview GetDetailsAccessPreview(TConstArrayView<TWeakObjectPtr<UObject>> Objects);

	/** Labels a details panel property row the previewed path can't see, dims its name and says why in its tooltip. */
	void MarkPropertyRowForAccessPreview(
		IDetailPropertyRow& PropertyRow,
		const IPropertyHandle& PropertyHandle,
		const FDetailsAccessPreview& DetailsPreview,
		const UE::Editor::DataStorage::FVerseAccessDecision& Decision);
}
