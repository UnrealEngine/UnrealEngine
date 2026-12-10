// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/STableInfoCard.h"

#include "Elements/Columns/TableColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Styling/AppStyle.h"
#include "TedsTableViewerUtils.h"
#include "UObject/Class.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Table/STableColumnCapsule.h"
#include "Widgets/Table/TableContentWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TableInfoCard"

namespace UE::Editor::DataStorage::Debug
{
	void STableInfoCard::Construct(const FArguments& InArgs, ICoreProvider& InStorage, TableHandle InTable)
	{
		Storage = &InStorage;
		Table = InTable;
		ComparedTable = InArgs._ComparedTable;
		MirrorRow = InArgs._MirrorRow;
		ContentWindow = InArgs._ContentWindow;
		bHoldsTableViewerWidgets = HoldsTableViewerWidgets();

		const FTableInfoView TableInfo = Storage->GetTableInfo(Table);

		TSharedRef<SWrapBox> ColumnCapsules = SNew(SWrapBox).UseAllottedSize(true);
		const FText ColumnHeading = ComparedTable == InvalidTableHandle
			? BuildColumnCapsules(ColumnCapsules)
			: BuildComparedColumnCapsules(ColumnCapsules);

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(CardPadding)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(SectionPadding)
				[
					SNew(STextBlock)
					.Text(FText::FromName(TableInfo.Name))
					.Font(FAppStyle::GetFontStyle("BoldFont"))
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(SectionPadding)
				[
					MakeDetailRow(LOCTEXT("ForeignKeysOwned", "Foreign Keys"), BuildForeignKeyText(false))
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(SectionPadding)
				[
					MakeDetailRow(LOCTEXT("ForeignKeysInherited", "Inherited Foreign Keys"), BuildForeignKeyText(true))
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(SectionPadding)
				[
					SNew(STextBlock)
					.Text(ColumnHeading)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					ColumnCapsules
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				.Padding(ButtonPadding)
				[
					SNew(SButton)
					.Text(LOCTEXT("ShowContent", "Show Content"))
					.ToolTipText(this, &STableInfoCard::GetShowContentToolTip)
					.IsEnabled(this, &STableInfoCard::CanShowContent)
					.OnClicked(this, &STableInfoCard::OnShowContentClicked)
				]
			]
		];
	}

	FText STableInfoCard::BuildForeignKeyText(bool bInherited) const
	{
		// The domains from sources include the table's own, so those are collected first and skipped.
		TSet<FName> OwnedDomains;
		if (bInherited)
		{
			Storage->ListTableForeignKeyDomains(Table, false, [&OwnedDomains](const FName& DomainName)
				{
					OwnedDomains.Add(DomainName);
				});
		}

		TStringBuilder<256> Domains;
		Storage->ListTableForeignKeyDomains(Table, bInherited, [&Domains, &OwnedDomains](const FName& DomainName)
			{
				if (!OwnedDomains.Contains(DomainName))
				{
					if (Domains.Len() > 0)
					{
						Domains.Append(TEXT(", "));
					}
					Domains.Append(DomainName.ToString());
				}
			});
		return Domains.Len() > 0 ? FText::FromString(Domains.ToString()) : LOCTEXT("NoForeignKeyDomains", "None");
	}

	TSharedRef<SWidget> STableInfoCard::MakeDetailRow(const FText& Label, const FText& Value) const
	{
		return SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(Label)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(LabelSpacing, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(Value)
				.AutoWrapText(true)
			];
	}

	FText STableInfoCard::BuildColumnCapsules(const TSharedRef<SWrapBox>& Capsules) const
	{
		int32 ColumnCount = 0;
		Storage->ListTableColumns(Table, [this, &Capsules, &ColumnCount](const UScriptStruct* ColumnType)
			{
				AddCapsule(Capsules, ColumnType, STableColumnCapsule::EState::Plain);
				++ColumnCount;
				return true;
			});
		return FText::Format(LOCTEXT("ColumnHeading", "Columns ({0})"), FText::AsNumber(ColumnCount));
	}

	FText STableInfoCard::BuildComparedColumnCapsules(const TSharedRef<SWrapBox>& Capsules) const
	{
		TSet<const UScriptStruct*> ComparedColumns;
		Storage->ListTableColumns(ComparedTable, [&ComparedColumns](const UScriptStruct* ColumnType)
			{
				ComparedColumns.Add(ColumnType);
				return true;
			});

		int32 ColumnCount = 0;
		int32 AddedCount = 0;
		TSet<const UScriptStruct*> OwnColumns;
		Storage->ListTableColumns(Table,
			[this, &Capsules, &ColumnCount, &AddedCount, &ComparedColumns, &OwnColumns](const UScriptStruct* ColumnType)
			{
				OwnColumns.Add(ColumnType);
				STableColumnCapsule::EState State = STableColumnCapsule::EState::Shared;
				if (!ComparedColumns.Contains(ColumnType))
				{
					State = STableColumnCapsule::EState::Added;
					++AddedCount;
				}
				AddCapsule(Capsules, ColumnType, State);
				++ColumnCount;
				return true;
			});

		// Walked again rather than iterating the set built above, because a set hands them back in hash order.
		int32 RemovedCount = 0;
		Storage->ListTableColumns(ComparedTable, [this, &Capsules, &OwnColumns, &RemovedCount](const UScriptStruct* ColumnType)
			{
				if (!OwnColumns.Contains(ColumnType))
				{
					AddCapsule(Capsules, ColumnType, STableColumnCapsule::EState::Removed);
					++RemovedCount;
				}
				return true;
			});

		// The parts that are zero are left out, so the compared table's own card reads like an uncompared one.
		FText Heading = FText::Format(LOCTEXT("ColumnHeading", "Columns ({0})"), FText::AsNumber(ColumnCount));
		if (AddedCount > 0 && RemovedCount > 0)
		{
			Heading = FText::Format(LOCTEXT("ColumnHeadingAddedRemoved", "Columns ({0}, {1} added, {2} removed)"),
				FText::AsNumber(ColumnCount), FText::AsNumber(AddedCount), FText::AsNumber(RemovedCount));
		}
		else if (AddedCount > 0)
		{
			Heading = FText::Format(LOCTEXT("ColumnHeadingAdded", "Columns ({0}, {1} added)"),
				FText::AsNumber(ColumnCount), FText::AsNumber(AddedCount));
		}
		else if (RemovedCount > 0)
		{
			Heading = FText::Format(LOCTEXT("ColumnHeadingRemoved", "Columns ({0}, {1} removed)"),
				FText::AsNumber(ColumnCount), FText::AsNumber(RemovedCount));
		}
		return Heading;
	}

	void STableInfoCard::AddCapsule(const TSharedRef<SWrapBox>& Capsules, const UScriptStruct* ColumnType,
		STableColumnCapsule::EState State) const
	{
		Capsules->AddSlot()
			.Padding(CapsulePadding)
			[
				SNew(STableColumnCapsule, ColumnType, State)
			];
	}

	bool STableInfoCard::HoldsTableViewerWidgets() const
	{
		const FName RowWidgetTableName = TableViewerUtils::GetRowWidgetTableName();
		const FName CellWidgetTableName = TableViewerUtils::GetWidgetTableName();

		// Cell widgets pick up columns after they're added, so they end up in variants rather than the table they start in.
		bool bHoldsWidgets = false;
		TableHandle CurrentTable = Table;
		while (!bHoldsWidgets && CurrentTable != InvalidTableHandle)
		{
			const FTableInfoView TableInfo = Storage->GetTableInfo(CurrentTable);
			bHoldsWidgets = TableInfo.Name == RowWidgetTableName || TableInfo.Name == CellWidgetTableName;
			CurrentTable = TableInfo.Type == ETableType::Variant ? TableInfo.Source : InvalidTableHandle;
		}
		return bHoldsWidgets;
	}

	bool STableInfoCard::HasRows() const
	{
		// Read off the mirrored row rather than counted here, because a processor already keeps that value current every frame.
		const FTableRowCountColumn* RowCount = Storage->GetColumn<FTableRowCountColumn>(MirrorRow);
		return RowCount != nullptr && RowCount->RowCount > 0;
	}

	bool STableInfoCard::CanShowContent() const
	{
		return !bHoldsTableViewerWidgets && HasRows();
	}

	FText STableInfoCard::GetShowContentToolTip() const
	{
		FText ToolTip = LOCTEXT("ShowContentToolTip", "Open this table's rows in a separate window.");
		if (bHoldsTableViewerWidgets)
		{
			ToolTip = LOCTEXT("ShowContentWidgetTableToolTip",
				"This table holds the widgets of table viewers, so showing it would keep adding rows to it.");
		}
		else if (!HasRows())
		{
			ToolTip = LOCTEXT("ShowContentEmptyToolTip", "This table holds no rows.");
		}
		return ToolTip;
	}

	FReply STableInfoCard::OnShowContentClicked()
	{
		if (ContentWindow.IsValid())
		{
			ContentWindow->ShowTable(Table);
		}
		return FReply::Handled();
	}
} // namespace UE::Editor::DataStorage::Debug

#undef LOCTEXT_NAMESPACE
