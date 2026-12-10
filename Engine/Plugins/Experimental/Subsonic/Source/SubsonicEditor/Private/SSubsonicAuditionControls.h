// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Styling/SlateTypes.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class ITableRow;
class SSearchBox;
class STableViewBase;
template <typename ItemType> class SListView;

namespace UE::Subsonic
{
	class USubsonicEventCollection;

	namespace Core
	{
		struct FSubsonicBrowserPreviewSettings;
		struct FSubsonicEventCollectionDefinition;
	} // namespace Core
} // namespace UE::Subsonic

// The collection editor's audition controls on its toolbar, after the transport: the Auto-Audition Events drop-down, and after
// a separator, the Content Browser preview's event and timeout.
namespace UE::Subsonic::Editor::AuditionControls
{
	// One event the controls list.
	struct FEventItem
	{
		// None for the preview picker's None row.
		FName Name;
		bool bIsInherited = false;
	};
	using FEventItemPtr = TSharedPtr<FEventItem>;

	// The events the preview and auto-audition can play, the public ones of the effective set, local and inherited, by name.
	TArray<FEventItemPtr> GatherPublicEvents(const Core::FSubsonicEventCollectionDefinition& Definition);

	// Whether any public event of the effective set auto-auditions.
	bool HasAutoAuditionEvents(const Core::FSubsonicEventCollectionDefinition& Definition);

	// Whether the event's name holds every word of FilterWords, ignoring case.
	bool MatchesFilter(FName EventName, TConstArrayView<FString> FilterWords);

	// Sets the collection's preview settings as one undoable edit; nothing when they are unchanged.
	void SetBrowserPreviewSettings(USubsonicEventCollection& Collection, const Core::FSubsonicBrowserPreviewSettings& Settings);

	// Sets the auto-audition of each of EventNames as one undoable edit; nothing when none changes.
	void SetAutoAudition(USubsonicEventCollection& Collection, TConstArrayView<FName> EventNames, bool bAutoAudition);
} // namespace UE::Subsonic::Editor::AuditionControls

namespace UE::Subsonic::Editor
{
	/**
	 * Picks the event the Content Browser's preview of a collection plays: a search box over None and the collection's public
	 * events, inherited ones included, with the event picked marked. A click picks; Up, Down and Enter pick from the search
	 * box.
	 */
	class SSubsonicPreviewEventPicker : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPreviewEventPicker) { }
			SLATE_ARGUMENT(TWeakObjectPtr<USubsonicEventCollection>, Collection)

			// Fired after a pick, so the menu that opened the picker can close.
			SLATE_EVENT(FSimpleDelegate, OnPicked)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		using FEventItem = AuditionControls::FEventItem;
		using FEventItemPtr = AuditionControls::FEventItemPtr;

		// Rebuilds the shown rows from the filter text.
		void Populate();

		TSharedRef<ITableRow> OnGenerateRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnMouseButtonClick(FEventItemPtr Item);
		void OnSelectionChanged(FEventItemPtr Item, ESelectInfo::Type SelectInfo);
		void OnFilterTextChanged(const FText& InFilterText);

		ECheckBoxState GetPickedState(FEventItemPtr Item) const;
		void OnPickedStateChanged(ECheckBoxState NewState, FEventItemPtr Item);

		void Pick(const FEventItem& Item);
		bool IsPicked(const FEventItem& Item) const;
		FText GetFilterText() const;

		TWeakObjectPtr<USubsonicEventCollection> Collection;
		FSimpleDelegate OnPicked;

		// None, then every event, unfiltered.
		TArray<FEventItemPtr> AllItems;
		TArray<FEventItemPtr> ShownItems;

		FText FilterText;

		TSharedPtr<SSearchBox> SearchBox;
		TSharedPtr<SListView<FEventItemPtr>> ListView;
	};

	/**
	 * The Content Browser preview's timeout: a check box that turns it on, its name, and the seconds after which the preview
	 * stops by itself, which take a value only while it is on. Each change is one undoable edit.
	 */
	class SSubsonicPreviewTimeout : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPreviewTimeout) { }
			SLATE_ARGUMENT(TWeakObjectPtr<USubsonicEventCollection>, Collection)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		ECheckBoxState GetEnabledState() const;
		void OnEnabledStateChanged(ECheckBoxState NewState);
		TOptional<float> GetTimeout() const;
		void OnTimeoutCommitted(float NewTimeout, ETextCommit::Type CommitType);
		bool IsTimeoutEnabled() const;

		TWeakObjectPtr<USubsonicEventCollection> Collection;
	};

	/**
	 * Turns auto-audition on and off for each of a collection's public events, inherited ones included: a search box over a
	 * row per event with a check box. Ctrl or Shift click selects several rows, and checking one of them sets them all; the
	 * check box above the rows sets every row the search shows. Enter in the search box toggles the highlighted row. Each
	 * change is one undoable edit.
	 */
	class SSubsonicAutoAuditionEvents : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicAutoAuditionEvents) { }
			SLATE_ARGUMENT(TWeakObjectPtr<USubsonicEventCollection>, Collection)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		using FEventItemPtr = AuditionControls::FEventItemPtr;

		// Rebuilds the shown rows from the filter text.
		void Populate();

		TSharedRef<ITableRow> OnGenerateRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnSelectionChanged(FEventItemPtr Item, ESelectInfo::Type SelectInfo);
		void OnFilterTextChanged(const FText& InFilterText);

		ECheckBoxState GetRowState(FEventItemPtr Item) const;
		void OnRowStateChanged(ECheckBoxState NewState, FEventItemPtr Item);

		ECheckBoxState GetShownState() const;
		void OnShownStateChanged(ECheckBoxState NewState);
		bool HasShownItems() const;

		bool IsAutoAudition(FName EventName) const;
		void SetAutoAudition(TConstArrayView<FEventItemPtr> Items, bool bAutoAudition);

		FText GetFilterText() const;
		FText GetItemCountText() const;

		TWeakObjectPtr<USubsonicEventCollection> Collection;

		TArray<FEventItemPtr> AllItems;
		TArray<FEventItemPtr> ShownItems;

		FText FilterText;

		TSharedPtr<SSearchBox> SearchBox;
		TSharedPtr<SListView<FEventItemPtr>> ListView;
	};
} // namespace UE::Subsonic::Editor
