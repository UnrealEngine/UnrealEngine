// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SVerseAccessSpecifierCombo.h"

class UEntityPrefab;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

class SVerticalBox;
class SVersePathBuilderWidget;
class SWidget;

class SVerseScopeGrantsList;

template <>
struct TWidgetTypeTraits<SVerseScopeGrantsList>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/** VerseRow is resolved once at Construct and cached; the widget assumes the row outlives it. */
class SVerseScopeGrantsList : public SCompoundWidget
{
public:
	using ICoreProvider = UE::Editor::DataStorage::ICoreProvider;
	using RowHandle = UE::Editor::DataStorage::RowHandle;
	using RelationTypeHandle = UE::Editor::DataStorage::RelationTypeHandle;

	SLATE_BEGIN_ARGS(SVerseScopeGrantsList)
			: _Storage(nullptr)
			, _VerseRow(UE::Editor::DataStorage::InvalidRowHandle)
			, _Verb(EVerseAccessSpecifierComboVerb::Read)
		{
		}

		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, VerseRow)
		SLATE_ARGUMENT(EVerseAccessSpecifierComboVerb, Verb)
		/** Prefab the row belongs to. Used to seed FScopedTransaction's Modify() when a
		 *  grant relation is created or destroyed. May be null when the widget is used
		 *  outside the prefab editor, in which case writes still go through. */
		SLATE_ARGUMENT(TWeakObjectPtr<UEntityPrefab>, Prefab)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * Re-reads the grant relation set from TEDS and rebuilds every row in EntryRowsBox to
	 * reflect it. Called from the toolkit's PostUndo / PostRedo after the transaction annotation
	 * has already restored TEDS state. Destroys focus / in-progress typing in SSuggestionTextBox;
	 * that is acceptable for the undo path since the user explicitly asked for the state to roll back.
	 */
	void RefreshFromStorageAndRebuild();

private:
	struct FGrantEntry
	{
		RowHandle GranteeRow = UE::Editor::DataStorage::InvalidRowHandle;
		TSharedPtr<SVersePathBuilderWidget> Builder;
		/** The composite row widget added to EntryRowsBox; cached so we can remove it on delete
		 *  without rebuilding the whole list and destroying focus/state on the surviving entries. */
		TSharedPtr<SWidget> RowWidget;
	};

	void RefreshFromStorage();
	/** Full rebuild: clears EntryRowsBox and re-creates a slot for every entry. Called once
	 *  from Construct after RefreshFromStorage. Not used for incremental add/delete. */
	void RebuildAllEntrySlots();
	/** Adds a single slot to EntryRowsBox for one entry. Used by AppendEmptyEntry so existing
	 *  entries' SSuggestionTextBox state (focus, in-progress typing, suggestion popup) survives. */
	void AppendEntrySlot(TSharedRef<FGrantEntry> Entry);
	/** Removes the slot previously added by AppendEntrySlot for Entry. Used by OnDeleteClicked
	 *  so the surviving entries' widget state is preserved. */
	void RemoveEntrySlot(TSharedRef<FGrantEntry> Entry);

	void AppendEmptyEntry();
	void OnBuilderPathChanged(RowHandle NewLeafRow, TWeakPtr<FGrantEntry> WeakEntry);
	void OnDeleteClicked(TWeakPtr<FGrantEntry> WeakEntry);

	/** Returns true iff `Row` is not already held by any entry other than `ExcludeEntry`. */
	bool IsRowAcceptableForEntry(RowHandle Row, TWeakPtr<FGrantEntry> ExcludeEntry) const;

	EVisibility GetEmptyInfoVisibility() const;

	ICoreProvider* Storage = nullptr;
	RowHandle VerseRow = UE::Editor::DataStorage::InvalidRowHandle;
	EVerseAccessSpecifierComboVerb Verb = EVerseAccessSpecifierComboVerb::Read;
	RelationTypeHandle GrantRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	TWeakObjectPtr<UEntityPrefab> WeakPrefab;

	TArray<TSharedPtr<FGrantEntry>> Entries;
	/** Holds one slot per FGrantEntry. Sits above the "+ Add Scope" footer row in ChildSlot,
	 *  so entry add/remove never touches the footer. */
	TSharedPtr<SVerticalBox> EntryRowsBox;
};
