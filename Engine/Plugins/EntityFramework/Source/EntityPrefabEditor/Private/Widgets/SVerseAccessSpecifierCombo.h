// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "Containers/Array.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class UEntityPrefab;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

template <typename OptionType>
class SComboBox;

/**
 * Verbs supported by the combo. Picks which TEDS column it reads/writes:
 *   Read      -> FVersePathReadAccessColumn::ReadAccess
 *   Construct -> FVersePathConstructorAccessColumn::ConstructorAccess
 */
enum class EVerseAccessSpecifierComboVerb : uint8
{
	Read,
	Construct
};

class SVerseAccessSpecifierCombo;

template <>
struct TWidgetTypeTraits<SVerseAccessSpecifierCombo>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * Combo box for editing a single verse access specifier on a TEDS verse path row.
 *
 * - Source items: Public, Internal, Scoped, plus EpicInternal when the row or one of its
 *   ancestors carries FVersePathEpicInternalTag. Private and Protected are intentionally
 *   omitted: Verse only permits them on inner classes or interfaces, and prefab-asset
 *   classes are neither.
 * - Unspecified is never a source item. When the current column value is Unspecified, a
 *   warning icon appears to prompt the user to pick a real value.
 * - Writes set the column and add FVersePathAccessAuthoredTag to prevent in-session VPR
 *   sync from clobbering the user's choice.
 *
 * Scope grants (for the Scoped access value) are NOT rendered by this widget: callers
 * embed SVerseScopeGrantsList in their own layout (e.g. a separate panel row) and use
 * ReadAccessValue() to gate its visibility against the current column value.
 *
 * The widget assumes Storage and VerseRow outlive the widget. VerseRow is resolved once
 * at construction and cached; it is not re-read per-frame.
 */
class SVerseAccessSpecifierCombo : public SCompoundWidget
{
public:
	using ICoreProvider = UE::Editor::DataStorage::ICoreProvider;
	using RowHandle = UE::Editor::DataStorage::RowHandle;

	SLATE_BEGIN_ARGS(SVerseAccessSpecifierCombo)
			: _Storage(nullptr)
			, _VerseRow(UE::Editor::DataStorage::InvalidRowHandle)
			, _Verb(EVerseAccessSpecifierComboVerb::Read)
		{
		}

		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, VerseRow)
		SLATE_ARGUMENT(EVerseAccessSpecifierComboVerb, Verb)
		/** Prefab the row belongs to. Used to seed FScopedTransaction's Modify() so the
		 *  edit shows up as an undoable change on the prefab asset. May be null when the
		 *  combo is used outside the prefab editor, in which case writes still go through
		 *  but no transaction is opened. */
		SLATE_ARGUMENT(TWeakObjectPtr<UEntityPrefab>, Prefab)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * Reads the current access enum value for the given row + verb directly from TEDS.
	 * Returns Unspecified when the row has no matching column (or Storage is null).
	 * Used by callers (e.g. the toolkit) to gate scope-list visibility on per-tick layout.
	 */
	static TOptional<EVerseAccessLevel> ReadAccessValue(
		ICoreProvider* Storage,
		RowHandle VerseRow,
		EVerseAccessSpecifierComboVerb Verb);

	/**
	 * Re-resolves the dropdown's selected item from the current TEDS value. The label text
	 * is bound to GetSelectionLabel and refreshes implicitly each tick, but SComboBox's
	 * selected-item highlight (the check next to a dropdown row) only updates when something
	 * calls SetSelectedItem. PostUndo / PostRedo must invoke this after the transaction
	 * annotation has restored TEDS state so the highlight matches what the label shows.
	 */
	void RefreshFromStorage();

private:
	TOptional<EVerseAccessLevel> GetCurrentValue() const;
	void SetCurrentValue(EVerseAccessLevel NewValue);

	/** Returns the Options entry whose value equals the row's current column value, or null
	 *  when the current value does not appear in Options (e.g. Unspecified). Shared between
	 *  Construct (initial selection seed) and RefreshFromStorage (post-undo refresh). */
	TSharedPtr<EVerseAccessLevel> FindOptionForCurrentValue() const;

	/** True when the row or one of its VersePathChildOf ancestors carries FVersePathEpicInternalTag. */
	bool ScopeAllowsEpicInternal() const;

	/** Combo callbacks. */
	TSharedRef<SWidget> OnGenerateOptionWidget(TSharedPtr<EVerseAccessLevel> Value) const;
	void OnComboSelectionChanged(TSharedPtr<EVerseAccessLevel> NewSelection, ESelectInfo::Type SelectInfo);
	FText GetSelectionLabel() const;
	EVisibility GetUnspecifiedWarningVisibility() const;

	ICoreProvider* Storage = nullptr;
	RowHandle VerseRow = UE::Editor::DataStorage::InvalidRowHandle;
	EVerseAccessSpecifierComboVerb Verb = EVerseAccessSpecifierComboVerb::Read;
	TWeakObjectPtr<UEntityPrefab> WeakPrefab;

	TArray<TSharedPtr<EVerseAccessLevel>> Options;

	TSharedPtr<SComboBox<TSharedPtr<EVerseAccessLevel>>> ComboBox;
};
