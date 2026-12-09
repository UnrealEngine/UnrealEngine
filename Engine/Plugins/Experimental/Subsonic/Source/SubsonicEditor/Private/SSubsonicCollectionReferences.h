// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "SSubsonicCollectionReferencePicker.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class ITableRow;
class STableViewBase;
class SWidget;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
}

namespace UE::Subsonic::Editor
{
	// Invoked with a referenced collection when its card's menu asks for it to be dropped.
	DECLARE_DELEGATE_OneParam(FOnSubsonicCollectionReferenceRemoved, USubsonicEventCollection& /*Reference*/);

	/**
	 * References tab content: an Add Collection dropdown over a card per collection the edited
	 * collection inherits from, each showing how much that parent authors and how much of it the edited
	 * collection shadows.
	 *
	 * Reads the collection but never writes it. Adding and removing a reference are raised as delegates
	 * rather than applied here, and the card list is re-derived on Refresh. The search text and sort
	 * direction are view state held only here, so a Refresh reapplies them rather than clearing them.
	 */
	class SSubsonicCollectionReferences : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicCollectionReferences) { }
			SLATE_EVENT(FOnSubsonicCollectionPicked, OnAddCollection)
			SLATE_EVENT(FOnSubsonicCollectionReferenceRemoved, OnRemoveCollection)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, USubsonicEventCollection& InCollection);
		virtual ~SSubsonicCollectionReferences() override;

		// Re-derives every card from the collection's current references. Cards are never cached across
		// an edit or an undo, either of which can drop a reference with no gesture from this widget.
		void Refresh();

	private:
		struct FReferenceCard
		{
			TWeakObjectPtr<USubsonicEventCollection> Collection;
			FSoftObjectPath Path;
			FText Name;
			int32 EventCount = 0;
			int32 ParameterCount = 0;
			int32 OverriddenEventCount = 0;
			int32 OverriddenParameterCount = 0;
		};

		// Re-derives VisibleCards from Cards for the current search text and sort direction.
		void ApplyFilterAndSort();

		TSharedRef<SWidget> BuildCardMenu(TSharedPtr<FReferenceCard> Card);

		// One "N things" run with an accent "(M overridden)" tail that collapses when M is zero.
		TSharedRef<SWidget> BuildCountWidget(FText CountText, int32 OverriddenCount) const;

		TSharedRef<SWidget> BuildSortButton();

		TSharedRef<SWidget> BuildToolbar();

		// Opens the collection for edit.
		void EditCollection(FSoftObjectPath Path) const;

		FText GetCollectionCountText() const;

		// Selects the collection in the Content Browser without loading or opening it.
		void LocateCollection(FSoftObjectPath Path) const;

		void OnFilterTextChanged(const FText& InText);

		TSharedRef<ITableRow> OnGenerateCard(TSharedPtr<FReferenceCard> Card, const TSharedRef<STableViewBase>& OwnerTable);

		// Fills Cards from the collection's references, skipping entries that resolve to nothing.
		void RebuildCards();

		// Raises the removal for the owner to apply. Reached from a card menu that can outlive the card
		// it was opened from, so the reference is revalidated rather than assumed.
		void RemoveCollection(TWeakObjectPtr<USubsonicEventCollection> Reference) const;

		FOnSubsonicCollectionPicked OnAddCollection;
		FOnSubsonicCollectionReferenceRemoved OnRemoveCollection;

		TWeakObjectPtr<USubsonicEventCollection> EditedCollection;

		// Every reference, in the order the collection stores them.
		TArray<TSharedPtr<FReferenceCard>> Cards;

		// What the list view draws: the subset of Cards the search leaves, in the chosen order. Kept apart
		// from Cards so the count line and the empty state can tell "no collections" from "no results".
		TArray<TSharedPtr<FReferenceCard>> VisibleCards;

		TSharedPtr<SListView<TSharedPtr<FReferenceCard>>> CardListView;

		FString FilterText;
		bool bSortAscending = true;

		FDelegateHandle RegistryChangedHandle;
	};
} // namespace UE::Subsonic::Editor
