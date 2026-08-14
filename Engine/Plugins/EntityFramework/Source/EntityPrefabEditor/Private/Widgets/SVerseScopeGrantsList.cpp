// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SVerseScopeGrantsList.h"

#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPrefab.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Internationalization/Text.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SVersePathBuilderWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseScopeGrantsList"

void SVerseScopeGrantsList::Construct(const FArguments& InArgs)
{
	using namespace UE::Editor::DataStorage;

	Storage = InArgs._Storage;
	check(Storage != nullptr);
	VerseRow = InArgs._VerseRow;
	Verb = InArgs._Verb;
	WeakPrefab = InArgs._Prefab;

	switch (Verb)
	{
	case EVerseAccessSpecifierComboVerb::Read:
		GrantRelation = Storage->FindRelationType(VersePathGrantsReadAccessRelationName);
		break;
	case EVerseAccessSpecifierComboVerb::Construct:
		GrantRelation = Storage->FindRelationType(VersePathGrantsConstructionAccessRelationName);
		break;
	}

	// ChildSlot is split into two siblings: EntryRowsBox (one slot per FGrantEntry) and a fixed
	// footer row carrying "+ Add Scope". Splitting them lets AppendEntrySlot / RemoveEntrySlot
	// mutate only the entry rows without ever destroying the footer or sibling entry widgets,
	// which preserves SSuggestionTextBox state (focus, in-progress typing, suggestion popup)
	// across add/delete operations.
	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(EntryRowsBox, SVerticalBox)
		]

		// Trailing "Add" button. An info icon sits beside it when the list is empty
		// (Scoped with no grantees is equivalent to Private; the tooltip explains).
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 2.f, 0.f, 0.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ToolTipText(LOCTEXT("AddGrant_Tooltip", "Add a new scope grant."))
				.OnClicked_Lambda([this]()
					{
						AppendEmptyEntry();
						return FReply::Handled();
					})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AddGrant", "+ Add Scope"))
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(6.f, 0.f, 0.f, 0.f))
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Info"))
				.ToolTipText(LOCTEXT("EmptyGrants_InfoTooltip",
					"Scoped access requires at least one verse path."))
				.Visibility(this, &SVerseScopeGrantsList::GetEmptyInfoVisibility)
			]
		]
	];

	ReconcileEntriesWithStorage();
}

void SVerseScopeGrantsList::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Grant relations are created and destroyed by VPR sync and by undo so polling is the only way to notice. 
	// The toolkit collapses this widget unless the access level is Scoped and Slate does not tick collapsed widgets, so no cost in
	// the common case.
	ReconcileEntriesWithStorage();
}

void SVerseScopeGrantsList::ReconcileEntriesWithStorage()
{
	using namespace UE::Editor::DataStorage;

	if (GrantRelation == InvalidRelationTypeHandle || !Storage->IsRowAvailable(VerseRow))
	{
		return;
	}

	TArray<RowHandle, TInlineAllocator<8>> GranteeRows;
	Storage->ForEachRelationObject(GrantRelation, VerseRow, [&GranteeRows](RowHandle Grantee)
	{
		GranteeRows.AddUnique(Grantee);
	});

	for (int32 EntryIndex = Entries.Num() - 1; EntryIndex >= 0; --EntryIndex)
	{
		const TSharedPtr<FGrantEntry>& Entry = Entries[EntryIndex];
		if (!Entry.IsValid())
		{
			Entries.RemoveAt(EntryIndex);
			continue;
		}
		if (Entry->GranteeRow == InvalidRowHandle || GranteeRows.Contains(Entry->GranteeRow))
		{
			continue;
		}
		RemoveEntrySlot(Entry.ToSharedRef());
		Entries.RemoveAt(EntryIndex);
	}

	for (const RowHandle Grantee : GranteeRows)
	{
		const bool bAlreadyShown = Entries.ContainsByPredicate(
			[Grantee](const TSharedPtr<FGrantEntry>& Entry)
			{
				return Entry.IsValid() && Entry->GranteeRow == Grantee;
			});
		if (bAlreadyShown)
		{
			continue;
		}

		TSharedRef<FGrantEntry> Entry = MakeShared<FGrantEntry>();
		Entry->GranteeRow = Grantee;
		Entries.Add(Entry);
		AppendEntrySlot(Entry);
	}
}

void SVerseScopeGrantsList::AppendEntrySlot(TSharedRef<FGrantEntry> Entry)
{
	using namespace UE::Editor::DataStorage;

	if (!EntryRowsBox.IsValid())
	{
		return;
	}

	TSharedPtr<SVersePathBuilderWidget> Builder;
	const TWeakPtr<FGrantEntry> WeakEntry = Entry;

	TSharedRef<SWidget> RowWidget =
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SAssignNew(Builder, SVersePathBuilderWidget)
			.Storage(Storage)
			.InitialSelection(Entry->GranteeRow)
			.OnPathChanged(SVersePathBuilderWidget::FOnPathChanged::CreateSP(
				this, &SVerseScopeGrantsList::OnBuilderPathChanged, WeakEntry))
			.IsRowAcceptable(SVersePathBuilderWidget::FIsRowAcceptable::CreateSP(
				this, &SVerseScopeGrantsList::IsRowAcceptableForEntry, WeakEntry))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(4.f, 0.f, 0.f, 0.f))
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("DeleteGrant_Tooltip", "Remove this scope grant."))
			.OnClicked_Lambda([this, WeakEntry]()
				{
					OnDeleteClicked(WeakEntry);
					return FReply::Handled();
				})
			.ContentPadding(FMargin(2.f))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("DeleteGrant", "X"))
			]
		];

	Entry->Builder = Builder;
	Entry->RowWidget = RowWidget;

	EntryRowsBox->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.f, 0.f, 0.f, 2.f))
	[
		RowWidget
	];
}

void SVerseScopeGrantsList::RemoveEntrySlot(TSharedRef<FGrantEntry> Entry)
{
	if (!EntryRowsBox.IsValid())
	{
		return;
	}

	if (Entry->RowWidget.IsValid())
	{
		EntryRowsBox->RemoveSlot(Entry->RowWidget.ToSharedRef());
		Entry->RowWidget.Reset();
	}
	Entry->Builder.Reset();
}

void SVerseScopeGrantsList::AppendEmptyEntry()
{
	// No transaction here: appending an empty entry is purely UI add. The actual TEDS
	// write happens later in OnBuilderPathChanged when the user picks a path, and the
	// transaction is opened there.
	TSharedRef<FGrantEntry> Entry = MakeShared<FGrantEntry>();
	Entries.Add(Entry);
	AppendEntrySlot(Entry);
}

void SVerseScopeGrantsList::OnBuilderPathChanged(RowHandle NewLeafRow, TWeakPtr<FGrantEntry> WeakEntry)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<FGrantEntry> Entry = WeakEntry.Pin();
	if (!Entry.IsValid())
	{
		return;
	}

	if (Storage == nullptr || !Storage->IsRowAvailable(VerseRow) || GrantRelation == InvalidRelationTypeHandle)
	{
		return;
	}

	const RowHandle OldGrantee = Entry->GranteeRow;

	if (NewLeafRow == OldGrantee)
	{
		return;
	}

	// Defensive check mirroring the builder's IsRowAcceptable validation. The builder
	// only sees this widget's cached entries; a duplicate could still slip through if
	// another writer touched TEDS, so suppress when the local list would conflict.
	if (NewLeafRow != InvalidRowHandle && !IsRowAcceptableForEntry(NewLeafRow, WeakEntry))
	{
		return;
	}

	// Open an undo transaction so the destroy/create pair rolls back atomically. The
	// prefab's FactoryTransactionAnnotation snapshots the grant list into the transaction
	// record; Modify() registers the prefab as touched so PostEditUndo fires on it.
	FScopedTransaction Transaction(LOCTEXT("EditVerseScopeGrant", "Edit Verse Scope Grant"));
	if (UEntityPrefab* Prefab = WeakPrefab.Get())
	{
		Prefab->Modify();
	}

	if (Storage->IsRowAvailable(OldGrantee))
	{
		Storage->DestroyRelation(GrantRelation, VerseRow, OldGrantee);
	}
	// Guard against creating a duplicate relation row. The grant relations are non-exclusive
	// in both directions, so UEditorDataStorage::CreateRelation will not deduplicate for us.
	if (NewLeafRow != InvalidRowHandle && !Storage->HasRelation(GrantRelation, VerseRow, NewLeafRow))
	{
		Storage->CreateRelation(GrantRelation, VerseRow, NewLeafRow);
	}

	// The edit above is not in any compile yet, so the next VPR sync would clear it.
	// Add Authored to prevent that from happening.
	Storage->AddColumn<FVersePathAccessAuthoredTag>(VerseRow);

	Entry->GranteeRow = NewLeafRow;
}

bool SVerseScopeGrantsList::IsRowAcceptableForEntry(RowHandle Row, TWeakPtr<FGrantEntry> ExcludeEntry) const
{
	using namespace UE::Editor::DataStorage;

	if (Row == InvalidRowHandle)
	{
		return true;
	}

	const TSharedPtr<FGrantEntry> ExcludePinned = ExcludeEntry.Pin();
	for (const TSharedPtr<FGrantEntry>& Other : Entries)
	{
		if (!Other.IsValid())
		{
			continue;
		}
		if (Other == ExcludePinned)
		{
			continue;
		}
		if (Other->GranteeRow == Row)
		{
			return false;
		}
	}
	return true;
}

void SVerseScopeGrantsList::OnDeleteClicked(TWeakPtr<FGrantEntry> WeakEntry)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<FGrantEntry> Entry = WeakEntry.Pin();
	if (!Entry.IsValid())
	{
		return;
	}

	const int32 EntryIndex = Entries.IndexOfByKey(Entry);
	if (EntryIndex == INDEX_NONE)
	{
		return;
	}

	const RowHandle Grantee = Entry->GranteeRow;
	// HasRelation guard mirrors OnBuilderPathChanged: a recycled handle could match an
	// unrelated live row that happens to share a grant with VerseRow, so we must confirm
	// the specific (VerseRow, Grantee) relation actually exists before destroying it.
	const bool bDestroyedRelation = (Storage != nullptr
		&& Storage->IsRowAvailable(VerseRow)
		&& GrantRelation != InvalidRelationTypeHandle
		&& Storage->IsRowAvailable(Grantee)
		&& Storage->HasRelation(GrantRelation, VerseRow, Grantee));

	// Only open a transaction for the path that actually mutates TEDS state. Removing an
	// empty-row entry (no grantee yet) is purely UI cleanup; no need to dirty the prefab.
	// The FScopedTransaction destructor commits when the inner scope exits, before the
	// trailing UI cleanup runs; that ordering is fine since the cleanup does not touch
	// TEDS.
	if (bDestroyedRelation)
	{
		FScopedTransaction Transaction(LOCTEXT("DeleteVerseScopeGrant", "Delete Verse Scope Grant"));
		if (UEntityPrefab* Prefab = WeakPrefab.Get())
		{
			Prefab->Modify();
		}
		Storage->DestroyRelation(GrantRelation, VerseRow, Grantee);
		// Same reason as OnBuilderPathChanged: an unsaved removal must survive the next sync.
		Storage->AddColumn<FVersePathAccessAuthoredTag>(VerseRow);
	}

	// Remove only this entry's slot from EntryRowsBox: sibling entries keep their
	// SVersePathBuilderWidget instances and therefore preserve focus / in-progress typing
	// in their SSuggestionTextBox.
	RemoveEntrySlot(Entry.ToSharedRef());
	Entries.RemoveAt(EntryIndex);
}

EVisibility SVerseScopeGrantsList::GetEmptyInfoVisibility() const
{
	using namespace UE::Editor::DataStorage;

	for (const TSharedPtr<FGrantEntry>& Entry : Entries)
	{
		if (Entry.IsValid() && Storage->IsRowAvailable(Entry->GranteeRow))
		{
			return EVisibility::Collapsed;
		}
	}
	return EVisibility::Visible;
}

#undef LOCTEXT_NAMESPACE
