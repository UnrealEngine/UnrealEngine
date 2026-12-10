// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicAuditionControls.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Framework/Application/SlateApplication.h"
#include "Math/UnitConversion.h"
#include "Math/UnrealMathUtility.h"
#include "SListViewSelectorDropdownMenu.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicPropertyBindingExtension.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "Widgets/Input/NumericUnitTypeInterface.inl"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SubsonicAuditionControls"


namespace UE::Subsonic::Editor
{
	namespace AuditionControlsPrivate
	{
		using namespace AuditionControls;

		// The action type menu's width (see SSubsonicSelectActionMenu).
		constexpr float MenuWidth = 280.0f;
		constexpr float ListMaxHeight = 360.0f;

		TArray<FString> ParseFilterWords(const FText& FilterText)
		{
			TArray<FString> Words;
			FilterText.ToString().ParseIntoArrayWS(Words);
			return Words;
		}

		// The event's name, then "(inherited)" in the subdued color for an inherited one; "None" for the None row.
		TSharedRef<SWidget> MakeEventLabel(const FEventItem& Item, TAttribute<FText> HighlightText)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 3.0f)
				[
					SNew(STextBlock)
					.Text(Item.Name.IsNone() ? LOCTEXT("NoPreviewEvent", "None") : FText::FromName(Item.Name))
					.HighlightText(MoveTemp(HighlightText))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 3.0f, 0.0f, 3.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("InheritedEvent", "(inherited)"))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Visibility(Item.bIsInherited ? EVisibility::Visible : EVisibility::Collapsed)
				];
		}

		// The search box over the list, both inside the dropdown menu that hands Up, Down and Enter from the box to the list.
		TSharedRef<SWidget> MakeSearchableList(const TSharedRef<SSearchBox>& SearchBox, const TSharedRef<SListView<FEventItemPtr>>& ListView, const TSharedRef<SWidget>& Header, const TSharedRef<SWidget>& Footer)
		{
			return SNew(SListViewSelectorDropdownMenu<FEventItemPtr>, SearchBox, ListView)
				[
					SNew(SBox)
					.WidthOverride(MenuWidth)
					.MaxDesiredHeight(ListMaxHeight)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(2.0f, 2.0f)
						[
							SearchBox
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SSeparator)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							Header
						]
						+ SVerticalBox::Slot()
						.FillHeight(1.0f)
						[
							SNew(SScrollBorder, ListView)
							[
								ListView
							]
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							Footer
						]
					]
				];
		}

		// Menus open without keyboard focus; the search box takes it once the menu is up, so typing searches.
		void FocusWhenOpened(SWidget& Owner, const TSharedRef<SSearchBox>& SearchBox)
		{
			Owner.RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(SearchBox, [WeakSearchBox = SearchBox.ToWeakPtr()](double, float)
			{
				FSlateApplication::Get().SetKeyboardFocus(WeakSearchBox.Pin(), EFocusCause::SetDirectly);
				return EActiveTimerReturnType::Stop;
			}));
		}
	} // namespace AuditionControlsPrivate

	namespace AuditionControls
	{
		TArray<FEventItemPtr> GatherPublicEvents(const Core::FSubsonicEventCollectionDefinition& Definition)
		{
			TArray<FEventItemPtr> Items;
			Definition.ForEachEffectiveEvent([&Items](FName EventName, const Core::FSubsonicEvent& Event, bool bIsInherited, const Core::FEventCollectionAncestorMetadata&)
			{
				if (Event.GetAccess() == ESubsonicMemberAccess::Public)
				{
					Items.Add(MakeShared<FEventItem>(FEventItem{ .Name = EventName, .bIsInherited = bIsInherited }));
				}
			});

			Items.Sort([](const FEventItemPtr& A, const FEventItemPtr& B)
			{
				return A->Name.LexicalLess(B->Name);
			});
			return Items;
		}

		bool HasAutoAuditionEvents(const Core::FSubsonicEventCollectionDefinition& Definition)
		{
			bool bHasAutoAudition = false;
			Definition.ForEachEffectiveEvent([&Definition, &bHasAutoAudition](FName EventName, const Core::FSubsonicEvent&, bool, const Core::FEventCollectionAncestorMetadata&)
			{
				bHasAutoAudition = bHasAutoAudition || Definition.GetAutoAudition(EventName);
			});
			return bHasAutoAudition;
		}

		bool MatchesFilter(FName EventName, TConstArrayView<FString> FilterWords)
		{
			const FString Name = EventName.ToString();
			return Algo::AllOf(FilterWords, [&Name](const FString& Word)
			{
				return Name.Contains(Word);
			});
		}

		void SetBrowserPreviewSettings(USubsonicEventCollection& Collection, const Core::FSubsonicBrowserPreviewSettings& Settings)
		{
			const Core::FSubsonicBrowserPreviewSettings& Current = Collection.GetDefinition().GetBrowserPreviewSettings();
			const float Timeout = FMath::Max(0.0f, Settings.Timeout);
			if (Current.EventName == Settings.EventName && Current.bEnableTimeout == Settings.bEnableTimeout && Current.Timeout == Timeout)
			{
				return;
			}

			TransactEventCollection(LOCTEXT("SetBrowserPreviewSettings", "Set Content Browser preview"), Collection, [&Settings](Core::FSubsonicEventCollectionDefinition& Definition)
			{
				Definition.SetBrowserPreviewSettings(Settings);
			});
		}

		void SetAutoAudition(USubsonicEventCollection& Collection, TConstArrayView<FName> EventNames, bool bAutoAudition)
		{
			const Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetDefinition();
			TArray<FName> ChangedNames;
			for (const FName EventName : EventNames)
			{
				if (Definition.GetAutoAudition(EventName) != bAutoAudition)
				{
					ChangedNames.Add(EventName);
				}
			}

			if (ChangedNames.IsEmpty())
			{
				return;
			}

			const FText Description = bAutoAudition
				? LOCTEXT("TurnOnAutoAudition", "Turn on event auto audition")
				: LOCTEXT("TurnOffAutoAudition", "Turn off event auto audition");
			TransactEventCollection(Description, Collection, [&ChangedNames, bAutoAudition](Core::FSubsonicEventCollectionDefinition& MutableDefinition)
			{
				for (const FName EventName : ChangedNames)
				{
					MutableDefinition.SetAutoAudition(EventName, bAutoAudition);
				}
			});
		}
	} // namespace AuditionControls

	void SSubsonicPreviewEventPicker::Construct(const FArguments& InArgs)
	{
		using namespace AuditionControlsPrivate;

		Collection = InArgs._Collection;
		OnPicked = InArgs._OnPicked;

		AllItems.Add(MakeShared<FEventItem>());
		if (const USubsonicEventCollection* EventCollection = Collection.Get())
		{
			AllItems.Append(GatherPublicEvents(EventCollection->GetDefinition()));
		}

		SAssignNew(SearchBox, SSearchBox)
			.OnTextChanged(this, &SSubsonicPreviewEventPicker::OnFilterTextChanged);

		SAssignNew(ListView, SListView<FEventItemPtr>)
			.SelectionMode(ESelectionMode::Single)
			.ListItemsSource(&ShownItems)
			.OnGenerateRow(this, &SSubsonicPreviewEventPicker::OnGenerateRow)
			.OnMouseButtonClick(this, &SSubsonicPreviewEventPicker::OnMouseButtonClick)
			.OnSelectionChanged(this, &SSubsonicPreviewEventPicker::OnSelectionChanged);

		ChildSlot
		[
			MakeSearchableList(SearchBox.ToSharedRef(), ListView.ToSharedRef(), SNullWidget::NullWidget, SNullWidget::NullWidget)
		];

		Populate();
		FocusWhenOpened(*this, SearchBox.ToSharedRef());
	}

	void SSubsonicPreviewEventPicker::Populate()
	{
		using namespace AuditionControlsPrivate;

		const TArray<FString> Words = ParseFilterWords(FilterText);

		// None is offered only without a search, as it names no event.
		ShownItems = AllItems.FilterByPredicate([&Words](const FEventItemPtr& Item)
		{
			return Words.IsEmpty() || (!Item->Name.IsNone() && MatchesFilter(Item->Name, Words));
		});
		ListView->RequestListRefresh();

		// A search highlights its first match, so Enter picks it; without one, the picked row is highlighted.
		const FEventItemPtr* Highlighted = Words.IsEmpty()
			? ShownItems.FindByPredicate([this](const FEventItemPtr& Item) { return IsPicked(*Item); })
			: (ShownItems.IsEmpty() ? nullptr : &ShownItems[0]);
		if (Highlighted)
		{
			ListView->SetSelection(*Highlighted, ESelectInfo::OnNavigation);
			ListView->RequestScrollIntoView(*Highlighted);
		}
		else
		{
			ListView->ClearSelection();
		}
	}

	TSharedRef<ITableRow> SSubsonicPreviewEventPicker::OnGenerateRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		using namespace AuditionControlsPrivate;

		const FText ToolTip = Item->Name.IsNone()
			? LOCTEXT("NoPreviewEvent_ToolTip", "Play nothing, and show no play button on the collection's Content Browser thumbnail.")
			: FText::Format(LOCTEXT("PreviewEvent_ToolTip", "Play {0} when the collection is previewed from the Content Browser."), FText::FromName(Item->Name));

		return SNew(STableRow<FEventItemPtr>, OwnerTable)
			.ToolTipText(ToolTip)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(SCheckBox)
					.Style(FAppStyle::Get(), "Menu.RadioButton")
					.IsChecked(this, &SSubsonicPreviewEventPicker::GetPickedState, Item)
					.OnCheckStateChanged(this, &SSubsonicPreviewEventPicker::OnPickedStateChanged, Item)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					MakeEventLabel(*Item, TAttribute<FText>::CreateSP(this, &SSubsonicPreviewEventPicker::GetFilterText))
				]
			];
	}

	void SSubsonicPreviewEventPicker::OnMouseButtonClick(FEventItemPtr Item)
	{
		// Clicks act here rather than on selection, which does not change when the row is already highlighted.
		if (Item)
		{
			Pick(*Item);
		}
	}

	void SSubsonicPreviewEventPicker::OnSelectionChanged(FEventItemPtr Item, ESelectInfo::Type SelectInfo)
	{
		// Enter re-selects the highlighted row directly (see SListViewSelectorDropdownMenu); arrows only navigate.
		if (Item && SelectInfo == ESelectInfo::Direct)
		{
			Pick(*Item);
		}
	}

	void SSubsonicPreviewEventPicker::OnFilterTextChanged(const FText& InFilterText)
	{
		FilterText = InFilterText;
		Populate();
	}

	void SSubsonicPreviewEventPicker::Pick(const FEventItem& Item)
	{
		USubsonicEventCollection* EventCollection = Collection.Get();
		if (!EventCollection)
		{
			return;
		}

		Core::FSubsonicBrowserPreviewSettings Settings = EventCollection->GetDefinition().GetBrowserPreviewSettings();
		Settings.EventName = Item.Name;
		AuditionControls::SetBrowserPreviewSettings(*EventCollection, Settings);

		// Copied first: the handler may close the drop-down, and this widget with it.
		const FSimpleDelegate Picked = OnPicked;
		Picked.ExecuteIfBound();
	}

	ECheckBoxState SSubsonicPreviewEventPicker::GetPickedState(FEventItemPtr Item) const
	{
		return Item && IsPicked(*Item) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	void SSubsonicPreviewEventPicker::OnPickedStateChanged(ECheckBoxState /*NewState*/, FEventItemPtr Item)
	{
		// A radio button that is checked already reports a change to unchecked when clicked; it picks the row either way.
		if (Item)
		{
			Pick(*Item);
		}
	}

	bool SSubsonicPreviewEventPicker::IsPicked(const FEventItem& Item) const
	{
		const USubsonicEventCollection* EventCollection = Collection.Get();
		return EventCollection && EventCollection->GetDefinition().GetBrowserPreviewSettings().EventName == Item.Name;
	}

	FText SSubsonicPreviewEventPicker::GetFilterText() const
	{
		return FilterText;
	}

	void SSubsonicPreviewTimeout::Construct(const FArguments& InArgs)
	{
		Collection = InArgs._Collection;

		ChildSlot
		[
			SNew(SBox)
			.Padding(FMargin(4.0f, 0.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked(this, &SSubsonicPreviewTimeout::GetEnabledState)
					.OnCheckStateChanged(this, &SSubsonicPreviewTimeout::OnEnabledStateChanged)
					.ToolTipText(LOCTEXT("Timeout_ToolTip", "Stop the Content Browser preview after a set time. Off, it plays until stopped."))
					[
						SNew(STextBlock)
						.Text(LOCTEXT("Timeout", "Timeout"))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SBox)
					.WidthOverride(90.0f)
					[
						SNew(SNumericEntryBox<float>)
						.AllowSpin(true)
						.MinValue(0.0f)
						.MinSliderValue(0.0f)
						.MaxSliderValue(30.0f)
						.Delta(0.1f)
						.MinFractionalDigits(1)
						.MaxFractionalDigits(2)
						.TypeInterface(MakeShared<TNumericUnitTypeInterface<float>>(EUnit::Seconds))
						.Value(this, &SSubsonicPreviewTimeout::GetTimeout)
						.OnValueCommitted(this, &SSubsonicPreviewTimeout::OnTimeoutCommitted)
						.IsEnabled(this, &SSubsonicPreviewTimeout::IsTimeoutEnabled)
						.ToolTipText(LOCTEXT("TimeoutSeconds_ToolTip", "Seconds the Content Browser preview plays before it stops. Zero plays until stopped."))
					]
				]
			]
		];
	}

	ECheckBoxState SSubsonicPreviewTimeout::GetEnabledState() const
	{
		return IsTimeoutEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	void SSubsonicPreviewTimeout::OnEnabledStateChanged(ECheckBoxState NewState)
	{
		if (USubsonicEventCollection* EventCollection = Collection.Get())
		{
			Core::FSubsonicBrowserPreviewSettings Settings = EventCollection->GetDefinition().GetBrowserPreviewSettings();
			Settings.bEnableTimeout = NewState == ECheckBoxState::Checked;
			AuditionControls::SetBrowserPreviewSettings(*EventCollection, Settings);
		}
	}

	TOptional<float> SSubsonicPreviewTimeout::GetTimeout() const
	{
		const USubsonicEventCollection* EventCollection = Collection.Get();
		return EventCollection ? TOptional<float>(EventCollection->GetDefinition().GetBrowserPreviewSettings().Timeout) : TOptional<float>();
	}

	void SSubsonicPreviewTimeout::OnTimeoutCommitted(float NewTimeout, ETextCommit::Type /*CommitType*/)
	{
		if (USubsonicEventCollection* EventCollection = Collection.Get())
		{
			Core::FSubsonicBrowserPreviewSettings Settings = EventCollection->GetDefinition().GetBrowserPreviewSettings();
			Settings.Timeout = NewTimeout;
			AuditionControls::SetBrowserPreviewSettings(*EventCollection, Settings);
		}
	}

	bool SSubsonicPreviewTimeout::IsTimeoutEnabled() const
	{
		const USubsonicEventCollection* EventCollection = Collection.Get();
		return EventCollection && EventCollection->GetDefinition().GetBrowserPreviewSettings().bEnableTimeout;
	}

	void SSubsonicAutoAuditionEvents::Construct(const FArguments& InArgs)
	{
		using namespace AuditionControlsPrivate;

		Collection = InArgs._Collection;
		if (const USubsonicEventCollection* EventCollection = Collection.Get())
		{
			AllItems = GatherPublicEvents(EventCollection->GetDefinition());
		}

		const FText SelectionHint = LOCTEXT("AutoAuditionSelectionHint", "Ctrl or Shift click to select several events, then check one of them to set them all.");

		SAssignNew(SearchBox, SSearchBox)
			.OnTextChanged(this, &SSubsonicAutoAuditionEvents::OnFilterTextChanged);

		SAssignNew(ListView, SListView<FEventItemPtr>)
			.SelectionMode(ESelectionMode::Multi)
			.ListItemsSource(&ShownItems)
			.OnGenerateRow(this, &SSubsonicAutoAuditionEvents::OnGenerateRow)
			.OnSelectionChanged(this, &SSubsonicAutoAuditionEvents::OnSelectionChanged);

		const TSharedRef<SWidget> Header = SNew(SBox)
			.Padding(FMargin(6.0f, 4.0f))
			[
				SNew(SCheckBox)
				.IsChecked(this, &SSubsonicAutoAuditionEvents::GetShownState)
				.OnCheckStateChanged(this, &SSubsonicAutoAuditionEvents::OnShownStateChanged)
				.IsEnabled(this, &SSubsonicAutoAuditionEvents::HasShownItems)
				.ToolTipText(LOCTEXT("AutoAuditionAllShown_ToolTip", "Turn auto-audition on or off for every event the search shows."))
				[
					SNew(STextBlock)
					.Text(this, &SSubsonicAutoAuditionEvents::GetItemCountText)
				]
			];

		const TSharedRef<SWidget> Footer = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.0f, 4.0f)
			[
				SNew(STextBlock)
				.Text(SelectionHint)
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];

		ChildSlot
		[
			MakeSearchableList(SearchBox.ToSharedRef(), ListView.ToSharedRef(), Header, Footer)
		];

		Populate();
		FocusWhenOpened(*this, SearchBox.ToSharedRef());
	}

	void SSubsonicAutoAuditionEvents::Populate()
	{
		using namespace AuditionControlsPrivate;

		const TArray<FString> Words = ParseFilterWords(FilterText);
		ShownItems = AllItems.FilterByPredicate([&Words](const FEventItemPtr& Item)
		{
			return MatchesFilter(Item->Name, Words);
		});
		ListView->RequestListRefresh();

		// A search highlights its first match, so Enter toggles it.
		if (!Words.IsEmpty() && !ShownItems.IsEmpty())
		{
			ListView->SetSelection(ShownItems[0], ESelectInfo::OnNavigation);
			ListView->RequestScrollIntoView(ShownItems[0]);
		}
		else
		{
			ListView->ClearSelection();
		}
	}

	TSharedRef<ITableRow> SSubsonicAutoAuditionEvents::OnGenerateRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		using namespace AuditionControlsPrivate;

		return SNew(STableRow<FEventItemPtr>, OwnerTable)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(SCheckBox)
					.IsChecked(this, &SSubsonicAutoAuditionEvents::GetRowState, Item)
					.OnCheckStateChanged(this, &SSubsonicAutoAuditionEvents::OnRowStateChanged, Item)
					.ToolTipText(FText::Format(LOCTEXT("AutoAuditionEvent_ToolTip", "Play {0} as soon as audition starts. With several events selected, this sets them all."), FText::FromName(Item->Name)))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					MakeEventLabel(*Item, TAttribute<FText>::CreateSP(this, &SSubsonicAutoAuditionEvents::GetFilterText))
				]
			];
	}

	void SSubsonicAutoAuditionEvents::OnSelectionChanged(FEventItemPtr Item, ESelectInfo::Type SelectInfo)
	{
		// Enter re-selects the highlighted row directly (see SListViewSelectorDropdownMenu); clicks and arrows only select.
		if (Item && SelectInfo == ESelectInfo::Direct)
		{
			SetAutoAudition({ Item }, !IsAutoAudition(Item->Name));
		}
	}

	void SSubsonicAutoAuditionEvents::OnFilterTextChanged(const FText& InFilterText)
	{
		FilterText = InFilterText;
		Populate();
	}

	ECheckBoxState SSubsonicAutoAuditionEvents::GetRowState(FEventItemPtr Item) const
	{
		return Item && IsAutoAudition(Item->Name) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	void SSubsonicAutoAuditionEvents::OnRowStateChanged(ECheckBoxState NewState, FEventItemPtr Item)
	{
		const bool bAutoAudition = NewState == ECheckBoxState::Checked;

		// A selection that holds the row sets every row selected that the search still shows.
		TArray<FEventItemPtr> SelectedItems = ListView->GetSelectedItems().FilterByPredicate([this](const FEventItemPtr& SelectedItem)
		{
			return ShownItems.Contains(SelectedItem);
		});
		if (SelectedItems.Num() > 1 && SelectedItems.Contains(Item))
		{
			SetAutoAudition(SelectedItems, bAutoAudition);
		}
		else
		{
			SetAutoAudition({ Item }, bAutoAudition);
		}
	}

	ECheckBoxState SSubsonicAutoAuditionEvents::GetShownState() const
	{
		const bool bAnyOn = Algo::AnyOf(ShownItems, [this](const FEventItemPtr& Item) { return IsAutoAudition(Item->Name); });
		const bool bAnyOff = Algo::AnyOf(ShownItems, [this](const FEventItemPtr& Item) { return !IsAutoAudition(Item->Name); });
		if (bAnyOn && bAnyOff)
		{
			return ECheckBoxState::Undetermined;
		}
		return bAnyOn ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	void SSubsonicAutoAuditionEvents::OnShownStateChanged(ECheckBoxState NewState)
	{
		// A partly checked box turns every row on, as the check box itself shows it next.
		SetAutoAudition(ShownItems, NewState != ECheckBoxState::Unchecked);
	}

	bool SSubsonicAutoAuditionEvents::HasShownItems() const
	{
		return !ShownItems.IsEmpty();
	}

	bool SSubsonicAutoAuditionEvents::IsAutoAudition(FName EventName) const
	{
		const USubsonicEventCollection* EventCollection = Collection.Get();
		return EventCollection && EventCollection->GetDefinition().GetAutoAudition(EventName);
	}

	void SSubsonicAutoAuditionEvents::SetAutoAudition(TConstArrayView<FEventItemPtr> Items, bool bAutoAudition)
	{
		USubsonicEventCollection* EventCollection = Collection.Get();
		if (!EventCollection)
		{
			return;
		}

		TArray<FName> EventNames;
		for (const FEventItemPtr& Item : Items)
		{
			if (Item)
			{
				EventNames.Add(Item->Name);
			}
		}
		AuditionControls::SetAutoAudition(*EventCollection, EventNames, bAutoAudition);
	}

	FText SSubsonicAutoAuditionEvents::GetFilterText() const
	{
		return FilterText;
	}

	FText SSubsonicAutoAuditionEvents::GetItemCountText() const
	{
		if (AllItems.IsEmpty())
		{
			return LOCTEXT("NoPublicEvents", "No public events");
		}
		return FText::Format(LOCTEXT("ShownEventCount", "All {0} {0}|plural(one=event,other=events) shown"), ShownItems.Num());
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE // SubsonicAuditionControls
