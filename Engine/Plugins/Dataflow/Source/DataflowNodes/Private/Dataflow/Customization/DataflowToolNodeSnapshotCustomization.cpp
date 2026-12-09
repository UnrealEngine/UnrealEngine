// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/Customization/DataflowToolNodeSnapshotCustomization.h"

#include "Dataflow/DataflowToolNode.h"

#if WITH_EDITOR

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "DataflowToolNodeSnapshotCustomization"

////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FDataflowToolNodeSnapshotCustomization
////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<IPropertyTypeCustomization> FDataflowToolNodeSnapshotCustomization::MakeInstance()
{
	return MakeShareable(new FDataflowToolNodeSnapshotCustomization());
}

void FDataflowToolNodeSnapshotCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle> PropertyHandle,
	FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	void* RawData = nullptr;
	PropertyHandle->GetValueData(RawData);
	FDataflowToolNodeSnapshot* Snapshot = static_cast<FDataflowToolNodeSnapshot*>(RawData);

	const TWeakPtr<IPropertyUtilities> WeakUtils = CustomizationUtils.GetPropertyUtilities();

	auto IsEditable = [PropertyHandle, WeakUtils]() -> bool
	{
		if (PropertyHandle->IsEditConst())
		{
			return false;
		}
		if (TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
		{
			return Utils->IsPropertyEditingEnabled();
		}
		return true;
	};

	auto OnPreChange  = [PropertyHandle]() { PropertyHandle->NotifyPreChange(); };
	auto OnPostChange = [PropertyHandle]() { PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet); };

	HeaderRow.WholeRowContent()
	[
		BuildWidget(Snapshot, MoveTemp(IsEditable), MoveTemp(OnPreChange), MoveTemp(OnPostChange))
	];
}

TSharedRef<SWidget> FDataflowToolNodeSnapshotCustomization::BuildWidget(
	FDataflowToolNodeSnapshot* Snapshot,
	TFunction<bool()>          IsEditable,
	TFunction<void()>          OnPreChange,
	TFunction<void()>          OnPostChange)
{
	if (!Snapshot)
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SHorizontalBox)
		.IsEnabled_Lambda(MoveTemp(IsEditable))
		.ToolTipText_Lambda([Snapshot]()
			{
				return FText::FromString(Snapshot->Description);
			})

		// Lock toggle
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.f, 0.f, 6.f, 0.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(2.f)
			.ToolTipText_Lambda([Snapshot]()
				{
					return Snapshot->IsLocked()
						? LOCTEXT("UnlockAction", "Unlock — may be discarded during cleanup")
						: LOCTEXT("LockAction", "Lock — preserved during cleanup");
				})
			.OnClicked_Lambda([Snapshot, OnPreChange, OnPostChange]() -> FReply
				{
					OnPreChange();
					Snapshot->SetLocked(!Snapshot->IsLocked());
					OnPostChange();
					return FReply::Handled();
				})
			[
				SNew(SImage)
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
				.Image_Lambda([Snapshot]() -> const FSlateBrush*
					{
						return Snapshot->IsLocked()
							? FAppStyle::GetBrush("PropertyWindow.Locked")
							: FAppStyle::GetBrush("PropertyWindow.Unlocked");
					})
			]
		]

		// Editable name
		+ SHorizontalBox::Slot()
		.FillWidth(0.50f)
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 8.f, 0.f)
		[
			SNew(SEditableTextBox)
			.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
			.Text_Lambda([Snapshot]() { return FText::FromString(Snapshot->Name); })
			.OnTextCommitted_Lambda([Snapshot, OnPreChange, OnPostChange](const FText& NewText, ETextCommit::Type)
				{
					const FString NewName = NewText.ToString();
					if (Snapshot->Name != NewName)
					{
						OnPreChange();
						Snapshot->Name = NewName;
						OnPostChange();
					}
				})
		]

		// Read-only description
		+ SHorizontalBox::Slot()
		.FillWidth(0.50f)
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 8.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
			.Text_Lambda([Snapshot]() { return FText::FromString(Snapshot->Description); })
		]

		// Date (read-only)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text_Lambda([Snapshot]() -> FText
				{
					return FText::FromString(Snapshot->GetDate().ToFormattedString(TEXT("%a, %b %e, %Y at %H:%M")));
				})
		];
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FDataflowSnapshotSetListViewBuilder
////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowSnapshotSetListViewBuilder::~FDataflowSnapshotSetListViewBuilder()
{
	Unsubscribe();
}

void FDataflowSnapshotSetListViewBuilder::Initialize(
	FIsOwnerAlive   InIsOwnerAlive,
	FGetSnapshotSet InGetSnapshotSet,
	FIsEditable     InIsEditable,
	FNotifyChange   InOnPreChange,
	FNotifyChange   InOnPostChange,
	FNotifyChange   InOnActiveSnapshotChanged)
{
	Unsubscribe();

	IsOwnerAliveFn   = MoveTemp(InIsOwnerAlive);
	GetSnapshotSetFn = MoveTemp(InGetSnapshotSet);
	IsEditableFn     = MoveTemp(InIsEditable);
	OnPreChangeFn    = MoveTemp(InOnPreChange);
	OnPostChangeFn   = MoveTemp(InOnPostChange);
	OnActiveSnapshotChangedFn = MoveTemp(InOnActiveSnapshotChanged);

	SubscribeIfNeeded();
	RefreshListItems();
}

void FDataflowSnapshotSetListViewBuilder::SubscribeIfNeeded()
{
	FDataflowToolNodeSnapshotSet* CurrentSet = GetSnapshotSetFn ? GetSnapshotSetFn() : nullptr;
	if (CurrentSet == SubscribedSet)
	{
		return;
	}
	Unsubscribe();
	if (CurrentSet)
	{
		SubscribedSet = CurrentSet;

		// AddLambda + owner-alive gate rather than AddRaw: if the owner (and therefore this
		// builder) has been destroyed by the time a broadcast fires, the callback is skipped
		// instead of dereferencing freed memory.
		FIsOwnerAlive IsAlive = IsOwnerAliveFn;
		SubscriptionHandle = CurrentSet->OnSnapshotSetChanged.AddLambda(
			[this, IsAlive](FDataflowToolNodeSnapshotSet& Set)
			{
				if (!IsAlive || IsAlive())
				{
					OnExternalSetChanged(Set);
				}
			});
	}
}

void FDataflowSnapshotSetListViewBuilder::Unsubscribe()
{
	if (SubscriptionHandle.IsValid())
	{
		// Re-resolve rather than dereferencing SubscribedSet: the previously-subscribed set
		// may have been destroyed (bag entry removed, TMap rehash). If the resolver returns
		// a different set (or null), the old delegate died with its owner — nothing to remove.
		if (FDataflowToolNodeSnapshotSet* Current = GetSnapshotSetFn ? GetSnapshotSetFn() : nullptr)
		{
			Current->OnSnapshotSetChanged.Remove(SubscriptionHandle);
		}
	}
	SubscribedSet = nullptr;
	SubscriptionHandle.Reset();
}

void FDataflowSnapshotSetListViewBuilder::OnExternalSetChanged(FDataflowToolNodeSnapshotSet& /*Set*/)
{
	RefreshView();
}

bool FDataflowSnapshotSetListViewBuilder::IsEditable() const
{
	return IsEditableFn ? IsEditableFn() : true;
}

void FDataflowSnapshotSetListViewBuilder::NotifyActiveSnapshotChanged()
{
	if (OnActiveSnapshotChangedFn)
	{
		OnActiveSnapshotChangedFn();
	}
}

TSharedRef<SWidget> FDataflowSnapshotSetListViewBuilder::BuildListViewWidget()
{
	return SNew(SBox)
		.MaxDesiredHeight(300.f)
		.IsEnabled_Raw(this, &FDataflowSnapshotSetListViewBuilder::IsEditable)
		[
			SAssignNew(ListView, SListView<FSnapshotItem>)
			.ListItemsSource(&ListItems)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow_Raw(this, &FDataflowSnapshotSetListViewBuilder::OnGenerateRow)
			.OnSelectionChanged_Raw(this, &FDataflowSnapshotSetListViewBuilder::OnSelectionChanged)
			.OnContextMenuOpening_Raw(this, &FDataflowSnapshotSetListViewBuilder::OnContextMenuOpening)
			.HeaderRow(
				SNew(SHeaderRow)
				+ SHeaderRow::Column("Snapshot")
				.DefaultLabel(LOCTEXT("SnapshotHeader", "Snapshot"))
				.FillWidth(1.f))
		];
}

FText FDataflowSnapshotSetListViewBuilder::GetHeaderText() const
{
	return FText::Format(
		LOCTEXT("SnapshotCount", "{0} snapshot(s)"),
		FText::AsNumber(ListItems.Num()));
}

int32 FDataflowSnapshotSetListViewBuilder::GetSnapshotIndex(FSnapshotItem Item) const
{
	const int32 SelectedItemIndex = ListItems.Find(Item);
	return SelectedItemIndex != INDEX_NONE ? (ListItems.Num() - 1 - SelectedItemIndex) : INDEX_NONE;
}

bool FDataflowSnapshotSetListViewBuilder::IsActiveSnapshot(FSnapshotItem Item) const
{
	if (!Item.IsValid() || !GetSnapshotSetFn)
	{
		return false;
	}
	FDataflowToolNodeSnapshotSet* Set = GetSnapshotSetFn();
	return Set && (Set->GetActiveSnapshot() == Item->Snapshot);
}

TSharedPtr<SWidget> FDataflowSnapshotSetListViewBuilder::OnContextMenuOpening()
{
	if (!IsEditable())
	{
		return nullptr;
	}

	TArray<FSnapshotItem> SelectedItems = ListView->GetSelectedItems();
	if (SelectedItems.Num() == 0)
	{
		return nullptr;
	}

	FSnapshotItem Item = SelectedItems[0];
	const bool bIsActiveSnapshot = IsActiveSnapshot(Item);

	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("ActivateSnapshot", "Activate snapshot"),
		LOCTEXT("ActivateSnapshotTooltip", "Make this snapshot the active one"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this, Item]()
				{
					const int32 SnapshotIndex = GetSnapshotIndex(Item);
					if (SnapshotIndex == INDEX_NONE)
					{
						return;
					}
					if (FDataflowToolNodeSnapshotSet* Set = GetSnapshotSetFn())
					{
						OnPreChangeFn();
						Set->SetActiveSnapshot(SnapshotIndex, /*bNotify*/true);
						OnPostChangeFn();
						NotifyActiveSnapshotChanged();
						RefreshView();
					}
				}),
			FCanExecuteAction::CreateLambda([bIsActiveSnapshot]() { return !bIsActiveSnapshot; }))
	);

	MenuBuilder.AddMenuSeparator();

	MenuBuilder.AddMenuEntry(
		LOCTEXT("DeleteSnapshot", "Delete snapshot"),
		LOCTEXT("DeleteSnapshotTooltip", "Delete this snapshot"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this, Item]()
				{
					const int32 SnapshotIndex = GetSnapshotIndex(Item);
					if (SnapshotIndex == INDEX_NONE)
					{
						return;
					}
					if (FDataflowToolNodeSnapshotSet* Set = GetSnapshotSetFn())
					{
						OnPreChangeFn();
						const bool bActiveSnapshotBeingDeleted = Set->IsActiveSnapshot(SnapshotIndex);
						Set->RemoveSnapshot(SnapshotIndex, /*bNotify*/true);
						OnPostChangeFn();
						if (bActiveSnapshotBeingDeleted)
						{
							NotifyActiveSnapshotChanged();
						}
						RefreshView();
					}
				}))
	);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("DeleteAllSnapshot", "Delete All snapshots"),
		LOCTEXT("DeleteAllSnapshotTooltip", "Delete All snapshots (Regardless of their lock state)"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this, Item]()
				{
					if (FDataflowToolNodeSnapshotSet* Set = GetSnapshotSetFn())
					{
						if (!Set->GetSnapshots().IsEmpty())
						{
							OnPreChangeFn();
							Set->ClearSnapshots(/*bNotify*/true);
							OnPostChangeFn();
							NotifyActiveSnapshotChanged();
							RefreshView();
						}
					}
				}))
	);

	return MenuBuilder.MakeWidget();
}

void FDataflowSnapshotSetListViewBuilder::RefreshView()
{
	SubscribeIfNeeded();
	RefreshListItems();
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void FDataflowSnapshotSetListViewBuilder::RefreshListItems()
{
	ListItems.Reset();

	FDataflowToolNodeSnapshotSet* Set = GetSnapshotSetFn ? GetSnapshotSetFn() : nullptr;
	if (!Set)
	{
		return;
	}

	TConstArrayView<FDataflowToolNodeSnapshot> Snapshots = Set->GetSnapshots();
	ListItems.Reserve(Snapshots.Num());
	for (int32 Index = Snapshots.Num() - 1; Index >= 0; --Index)
	{
		ListItems.Add(MakeShared<FSnapshotEntry>(const_cast<FDataflowToolNodeSnapshot*>(&Snapshots[Index])));
	}
}

TSharedRef<ITableRow> FDataflowSnapshotSetListViewBuilder::OnGenerateRow(
	FSnapshotItem Item,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<FSnapshotItem>, OwnerTable)
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.MinWidth(16.f)
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SImage)
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
			.Image_Lambda([this, Item]() -> const FSlateBrush*
				{
					return IsActiveSnapshot(Item) ? FAppStyle::GetBrush("Symbols.Check") : nullptr;
				})
			.ColorAndOpacity(FColor::Green)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.FillWidth(1.0)
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			FDataflowToolNodeSnapshotCustomization::BuildWidget(
				Item->Snapshot,
				[this]() { return IsEditable(); },
				OnPreChangeFn,
				OnPostChangeFn)
		]
	];
}

void FDataflowSnapshotSetListViewBuilder::OnSelectionChanged(
	FSnapshotItem Item,
	ESelectInfo::Type /*SelectInfo*/)
{
	SelectedItem = Item;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FDataflowToolNodeSnapshotSetCustomization
////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<IPropertyTypeCustomization> FDataflowToolNodeSnapshotSetCustomization::MakeInstance()
{
	return MakeShareable(new FDataflowToolNodeSnapshotSetCustomization());
}

void FDataflowToolNodeSnapshotSetCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle> PropertyHandle,
	FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	const TWeakPtr<IPropertyUtilities> WeakUtils = CustomizationUtils.GetPropertyUtilities();

	auto GetSnapshotSet = [PropertyHandle]() -> FDataflowToolNodeSnapshotSet*
	{
		void* Data = nullptr;
		if (PropertyHandle->GetValueData(Data) == FPropertyAccess::Success)
		{
			return static_cast<FDataflowToolNodeSnapshotSet*>(Data);
		}
		return nullptr;
	};

	auto IsEditable = [PropertyHandle, WeakUtils]() -> bool
	{
		if (PropertyHandle->IsEditConst())
		{
			return false;
		}
		if (TSharedPtr<IPropertyUtilities> Utils = WeakUtils.Pin())
		{
			return Utils->IsPropertyEditingEnabled();
		}
		return true;
	};

	auto OnPreChange  = [PropertyHandle]() { PropertyHandle->NotifyPreChange(); };
	auto OnPostChange = [PropertyHandle]() { PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet); };

	// NotifyPostChange only reaches the notify hook; OnFinishedChangingProperties, which the Dataflow editor listens
	// on to relaunch a tool against the newly resolved snapshot, is broadcast from here instead.
	auto OnActiveSnapshotChanged = [PropertyHandle]() { PropertyHandle->NotifyFinishedChangingProperties(); };

	const TWeakPtr<IPropertyTypeCustomization> WeakThis = AsWeak();
	auto IsOwnerAlive = [WeakThis]() { return WeakThis.IsValid(); };

	Builder.Initialize(
		MoveTemp(IsOwnerAlive),
		MoveTemp(GetSnapshotSet),
		MoveTemp(IsEditable),
		MoveTemp(OnPreChange),
		MoveTemp(OnPostChange),
		MoveTemp(OnActiveSnapshotChanged));

	// Place the list directly in the property row (WholeRowContent) so SDetailSingleItemRow
	// propagates the property's IsPropertyEditingEnabled attribute down to the list widget.
	HeaderRow.WholeRowContent()
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 2.f, 0.f, 2.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(STextBlock)
					.Text(PropertyHandle->GetPropertyDisplayName())
					.Font(IDetailLayoutBuilder::GetDetailFontBold())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
					.Text_Raw(&Builder, &FDataflowSnapshotSetListViewBuilder::GetHeaderText)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			Builder.BuildListViewWidget()
		]
	];
}

void FDataflowToolNodeSnapshotSetCustomization::CustomizeChildren(
	TSharedRef<IPropertyHandle>,
	IDetailChildrenBuilder&,
	IPropertyTypeCustomizationUtils&)
{
	// List view embedded in CustomizeHeader via WholeRowContent.
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
