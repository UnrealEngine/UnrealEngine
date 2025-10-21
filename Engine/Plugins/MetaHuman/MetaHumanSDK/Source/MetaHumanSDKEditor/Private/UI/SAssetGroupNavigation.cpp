// Copyright Epic Games, Inc. All Rights Reserved.

#include "SAssetGroupNavigation.h"

#include "MetaHumanAssetReport.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"
#include "UI/MetaHumanStyleSet.h"

#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

#define LOCTEXT_NAMESPACE "AssetGroupNavigation"

namespace UE::MetaHuman
{
namespace Private
{
	TMap<EMetaHumanAssetType, FText> SectionNames = {
		{EMetaHumanAssetType::Character, LOCTEXT("CharacterAssetNavigationSection", "Characters (Editable)")},
		{EMetaHumanAssetType::CharacterAssembly, LOCTEXT("CharacterAssemblyNavigationSection", "Characters (Assembly)")},
		{EMetaHumanAssetType::SkeletalClothing, LOCTEXT("SkeletalClothingNavigationSection", "Clothing (Skeletal)")},
		{EMetaHumanAssetType::OutfitClothing, LOCTEXT("OutfitClothingNavigationSection", "Clothing (Outfit)")},
		{EMetaHumanAssetType::Groom, LOCTEXT("GroomsNavigationSection", "Grooms")},
		{EMetaHumanAssetType::None, FText::GetEmpty()}
	};
}

void SNavigationEntry::Construct(const FArguments& Args, const TSharedRef<STableViewBase>& OwnerTableView)
{
	RowData = Args._Item;

	STableRow::Construct(
		STableRow::FArguments()
		.Content()
		[
			SNew(SBox)
			.Padding(FMetaHumanStyleSet::Get().GetMargin("ItemNavigation.ListItemMargin"))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding({this, &SNavigationEntry::GetMarginForItem})
				.AutoWidth()
				[
					SNew(SImage)
					.Image(this, &SNavigationEntry::GetIconForItem)
				]
				+ SHorizontalBox::Slot()
				.FillContentWidth(1)
				[
					SNew(STextBlock)
					.Font(FMetaHumanStyleSet::Get().GetFontStyle("ItemDetails.ListItemFont"))
					.Text(FText::FromString(RowData->Name.ToString()))
				]
			]
		],
		OwnerTableView
	);
}

const FSlateBrush* SNavigationEntry::GetIconForItem() const
{
	if (RowData.IsValid() && IsValid(RowData->VerificationReport))
	{
		if (RowData->VerificationReport->GetReportResult() == EMetaHumanOperationResult::Failure)
		{
			return FMetaHumanStyleSet::Get().GetBrush("ReportView.ErrorIcon");
		}
		if (RowData->VerificationReport->HasWarnings())
		{
			return FMetaHumanStyleSet::Get().GetBrush("ReportView.WarningIcon");
		}
		return FMetaHumanStyleSet::Get().GetBrush("ReportView.SuccessIcon");
	}
	return nullptr;
}

FMargin SNavigationEntry::GetMarginForItem() const
{
	if (RowData.IsValid() && IsValid(RowData->VerificationReport))
	{
		return FMetaHumanStyleSet::Get().GetMargin("MetaHumanManager.IconMargin");
	}
	return FMetaHumanStyleSet::Get().GetMargin("MetaHumanManager.NoIconMargin");
}

FSectionItem::FSectionItem(const EMetaHumanAssetType InType) :
	Type(InType)
{
}

void FSectionItem::SetItems(const TArray<FMetaHumanAssetDescription>& SourceItems)
{
	bool bNeedsUpdate = false;
	TArray<TSharedRef<FMetaHumanAssetDescription>> NewItems;
	for (const FMetaHumanAssetDescription& Source : SourceItems)
	{
		// Need to duplicate the list as the SListItem API requires arrays of TSharedPtr or TSharedRef for data sources
		NewItems.Emplace(MakeShared<FMetaHumanAssetDescription>(Source));
	}

	NewItems.Sort([](const TSharedPtr<FMetaHumanAssetDescription>& A, const TSharedPtr<FMetaHumanAssetDescription>& B)
	{
		return A->Name.Compare(B->Name) < 0;
	});

	check(!NewItems.IsEmpty()) // There should always be items in the new list, otherwise we would just be destroying this section.

	for (int32 Cursor = 0; Cursor < NewItems.Num();)
	{
		FString PathA = Cursor < Items.Num() ? Items[Cursor]->AssetData.GetObjectPathString() : TEXT("");
		FString PathB = NewItems[Cursor]->AssetData.GetObjectPathString();
		if (PathA == PathB)
		{
			Cursor++;
		}
		else
		{
			bNeedsUpdate = true;
			FName NameA = Cursor < Items.Num() ? Items[Cursor]->Name : NAME_None;
			FName NameB = NewItems[Cursor]->Name;
			if (NameA.IsNone() || NameA.Compare(NameB) > 0)
			{
				Items.Insert(NewItems[Cursor], Cursor);
				Cursor++;
			}
			else
			{
				Items.RemoveAt(Cursor);
			}
		}
	}

	// If required, remove any trailing entries
	if (NewItems.Num() < Items.Num())
	{
		bNeedsUpdate = true;
		Items.RemoveAt(NewItems.Num(), Items.Num() - NewItems.Num());
	}

	if (bNeedsUpdate)
	{
		OnUpdateItems.ExecuteIfBound();
	}
}

const TArray<TSharedRef<FMetaHumanAssetDescription>>& FSectionItem::GetItems() const
{
	return Items;
}
const EMetaHumanAssetType FSectionItem::GetType() const
{
	return Type;
}

const FText& FSectionItem::GetName() const
{
	return Private::SectionNames[Type];
}
void FSectionItem::SetOnUpdateItems(const FOnUpdateItems& Callback)
{
	OnUpdateItems = Callback;
}

void SNavigationSection::Construct(const FArguments& InArgs)
{
	SectionItem = InArgs._SectionItem;
	ExpansionCallback = InArgs._OnExpand;
	NavigateCallback = InArgs._OnNavigate;

	ChildSlot
	[
		SAssignNew(ExpandableArea, SExpandableArea)
		.AreaTitle(SectionItem->GetName())
		.AreaTitleFont(FMetaHumanStyleSet::Get().GetFontStyle("ItemNavigation.HeaderFont"))
		.HeaderPadding(FMetaHumanStyleSet::Get().GetFloat("ItemNavigation.HeaderPadding"))
		.OnAreaExpansionChanged(FOnBooleanValueChanged::CreateSP(this, &SNavigationSection::OnExpansionChanged))
		.InitiallyCollapsed(InArgs._InitiallyCollapsed)
		.Padding(0)
		.BodyContent()
		[
			SAssignNew(ItemsList, SListView<TSharedRef<FMetaHumanAssetDescription>>)
			.ListItemsSource(&SectionItem->GetItems())
			.OnGenerateRow(this, &SNavigationSection::OnGenerateWidgetForItem)
			.SelectionMode(ESelectionMode::Multi)
			.OnSelectionChanged(SListView<TSharedRef<FMetaHumanAssetDescription>>::FOnSelectionChanged::CreateSP(this, &SNavigationSection::OnSelectionChanged))
		]
	];

	SectionItem->SetOnUpdateItems(FOnUpdateItems::CreateSP(ItemsList.Get(), &SListView<TSharedRef<FMetaHumanAssetDescription>>::RebuildList));

	if (!InArgs._InitiallyCollapsed)
	{
		ItemsList->SetSelection(SectionItem->GetItems()[0]);
	}
}

void SNavigationSection::Collapse()
{
	// Collapse is called by SAssetGroupNavigation to automatically collapse other sections. We don't want to notify
	// SAssetGroupNavigation again so switch out the callback temporarily
	const FOnExpansionChanged OldExpansionCallback = ExpansionCallback;
	ExpansionCallback = {};
	ExpandableArea->SetExpanded(false);
	ItemsList->ClearSelection();
	ExpansionCallback = OldExpansionCallback;
}

void SNavigationSection::OnSelectionChanged(TSharedPtr<FMetaHumanAssetDescription> Item, ESelectInfo::Type Type) const
{
	if (ExpandableArea->IsExpanded())
	{
		NavigateCallback.ExecuteIfBound(ItemsList->GetSelectedItems());
	}
}
void SNavigationSection::OnExpansionChanged(bool bIsExpanded) const
{
	ExpansionCallback.ExecuteIfBound(SectionItem, bIsExpanded);
	if (bIsExpanded)
	{
		if (SectionItem->GetItems().Num())
		{
			ItemsList->SetSelection(SectionItem->GetItems()[0]);
		}
	}
}

TSharedRef<ITableRow> SNavigationSection::OnGenerateWidgetForItem(TSharedRef<FMetaHumanAssetDescription> Item, const TSharedRef<STableViewBase>& Owner)
{
	return SNew(SNavigationEntry, Owner)
		.Item(Item);
}

void SAssetGroupNavigation::Construct(const FArguments& InArgs)
{
	NavigateCallback = InArgs._OnNavigate;
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("ExpandableArea.Border"))
		.BorderBackgroundColor(FLinearColor::White)
		.Padding(FMetaHumanStyleSet::Get().GetFloat("ItemNavigation.BorderPadding"))
		[
			SAssignNew(SectionsSplitter, SSplitter)
			.PhysicalSplitterHandleSize(2)
			.Orientation(Orient_Vertical)
		]
	];
}

void SAssetGroupNavigation::Refresh()
{
	// bIsUpdating = true; // Disable selection callback
	int32 InsertionCursor = 0;
	InsertionCursor = UpdateSection(InsertionCursor, EMetaHumanAssetType::Character);
	InsertionCursor = UpdateSection(InsertionCursor, EMetaHumanAssetType::CharacterAssembly);
	InsertionCursor = UpdateSection(InsertionCursor, EMetaHumanAssetType::SkeletalClothing);
	InsertionCursor = UpdateSection(InsertionCursor, EMetaHumanAssetType::OutfitClothing);
	UpdateSection(InsertionCursor, EMetaHumanAssetType::Groom);
}


int32 SAssetGroupNavigation::UpdateSection(int32 InsertionCursor, EMetaHumanAssetType Type)
{
	bool bHasSection = Sections.Num() > InsertionCursor && Sections[InsertionCursor]->GetType() == Type;
	const TArray<FMetaHumanAssetDescription> Assets = UMetaHumanAssetManager::FindAssetsForPackaging(Type);
	if (Assets.IsEmpty())
	{
		if (bHasSection)
		{
			// If this section was expanded, lose any selection that might have been there
			if (SectionsSplitter->SlotAt(InsertionCursor).GetSizingRule() == SSplitter::FractionOfParent)
			{
				NavigateCallback.ExecuteIfBound({});
			}
			Sections.RemoveAt(InsertionCursor);
			SectionsSplitter->RemoveAt(InsertionCursor);
		}
		// Nothing to add, next item will attempt to be inserted at the same location
		return InsertionCursor;
	}

	if (!bHasSection)
	{
		Sections.Insert(MakeShared<FSectionItem>(Type), InsertionCursor);
		Sections[InsertionCursor]->SetItems(Assets);
		SectionsSplitter->AddSlot(InsertionCursor)
						.SizeRule(SSplitter::SizeToContent)
						.Resizable(false)
		[
			SNew(SNavigationSection)
			.OnNavigate(NavigateCallback)
			.OnExpand(FOnExpansionChanged::CreateSP(this, &SAssetGroupNavigation::OnExpansionChanged))
			.SectionItem(Sections[InsertionCursor])
			.InitiallyCollapsed(Sections.Num() > 1)
		];
	}
	else
	{
		Sections[InsertionCursor]->SetItems(Assets);
	}

	// This location now has the entry for this Type, insert the next section at the next location

	return InsertionCursor + 1;
}

void SAssetGroupNavigation::OnExpansionChanged(TSharedPtr<FSectionItem> ExpandedSection, bool bIsExpanded)
{
	for (int i = 0; i < SectionsSplitter->GetChildren()->Num(); i++)
	{
		if (Sections[i] != ExpandedSection || !bIsExpanded)
		{
			TSharedRef<SWidget> Item = SectionsSplitter->GetChildren()->GetChildAt(i);
			TSharedRef<SNavigationSection> NavigationSection = StaticCastSharedRef<SNavigationSection>(Item);
			NavigationSection->Collapse();
			SectionsSplitter->SlotAt(i).SetSizingRule(SSplitter::SizeToContent);
		}
		else
		{
			SectionsSplitter->SlotAt(i).SetSizingRule(SSplitter::FractionOfParent);
		}
	}
}
}

#undef LOCTEXT_NAMESPACE
