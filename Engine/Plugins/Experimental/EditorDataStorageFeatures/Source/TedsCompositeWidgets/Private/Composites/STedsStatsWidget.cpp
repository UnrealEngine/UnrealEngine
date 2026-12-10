// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Composites/STedsStatsWidget.h"

#include "Cells/Stats/StatValueWidget.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/StatColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "TedsQueryNode.h"
#include "TedsQueryStackExecutor.h"
#include "TedsRowQueryResultsNode.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TedsStatsWidget"

namespace UE::Editor::DataStorage
{
	namespace Private
	{
		static const FMargin StatEntryPadding(6.0f, 2.0f);
		static const FMargin NameToValueSpacing(8.0f, 0.0f, 0.0f, 0.0f);
		// Gives the entries in a menu room to spread, as a menu otherwise shrinks to its contents and leaves nothing for the
		// names to absorb, which is what puts the values in a column.
		static constexpr float StatMenuMinWidth = 220.0f;
	} // namespace Private

	/** Watches the statistics table on behalf of every statistics widget, as they all watch the same table. */
	class FStatsWidgetQueryStack
	{
	public:
		explicit FStatsWidgetQueryStack(ICoreProvider& Storage)
			: RowsNode(MakeShared<QueryStack::FRowQueryResultsNode>(Storage,
				MakeShared<QueryStack::FQueryNode>(Storage, Queries::Select().ReadOnly<FStatNameColumn>().Compile()),
				QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate))
			, Executor("TedsStatsWidget", Storage, RowsNode, ICoreProvider::ECooperativeTaskPriority::Low)
		{
		}

		static TSharedRef<FStatsWidgetQueryStack> FindOrCreate(ICoreProvider& Storage)
		{
			static TWeakPtr<FStatsWidgetQueryStack> SharedInstance;
			TSharedPtr<FStatsWidgetQueryStack> Result = SharedInstance.Pin();
			if (!Result)
			{
				Result = MakeShared<FStatsWidgetQueryStack>(Storage);
				SharedInstance = Result;
			}
			return Result.ToSharedRef();
		}

		/** Changes whenever a statistic is added, removed or attached, as each of those moves rows in the statistics table. */
		QueryStack::INode::RevisionId GetRevision() const
		{
			return RowsNode->GetRevision();
		}

	private:
		TSharedPtr<QueryStack::FRowQueryResultsNode> RowsNode;
		QueryStack::FCooperativeExecutor Executor;
	};

	void STedsStatsWidget::Construct(const FArguments& InArgs)
	{
		StatGroup = InArgs._StatGroup;
		Orientation = InArgs._Orientation;

		ConnectToStorage();
		RefreshEntries();
	}

	void STedsStatsWidget::Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime)
	{
		SCompoundWidget::Tick(AllottedGeometry, CurrentTime, DeltaTime);

		if (!StatsQueryStack)
		{
			ConnectToStorage();
		}

		if (StatsQueryStack && StatsQueryStack->GetRevision() != StatsRevision)
		{
			StatsRevision = StatsQueryStack->GetRevision();
			RefreshEntries();
		}
	}

	void STedsStatsWidget::ConnectToStorage()
	{
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		UiProvider = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		if (Storage)
		{
			StatsQueryStack = FStatsWidgetQueryStack::FindOrCreate(*Storage);
		}
	}

	void STedsStatsWidget::RefreshEntries()
	{
		GroupRow = InvalidRowHandle;
		if (Storage)
		{
			StatsHierarchy = Storage->GetStatHierarchy();
			if (Storage->IsValidHierarchyHandle(StatsHierarchy))
			{
				GroupRow = Storage->FindStatGroup(StatGroup);
			}
		}

		ChildSlot
		[
			CreateStatEntries()
		];
	}

	TSharedRef<SWidget> STedsStatsWidget::CreateStatEntries() const
	{
		TArray<TSharedRef<SWidget>> Entries;
		FText EmptyMessage;
		if (GroupRow != InvalidRowHandle)
		{
			// The callback never stops early, so a false result means the backend can't walk the children.
			const bool bWalkedChildren = Storage->IterateChildren(StatsHierarchy, GroupRow,
				[this, &Entries](const ICoreProvider&, RowHandle Child)
				{
					Entries.Add(Storage->HasChildren(StatsHierarchy, Child)
						? CreateStatMenuEntry(Child)
						: CreateStatEntry(Child));
					return true;
				});

			if (!bWalkedChildren)
			{
				EmptyMessage = LOCTEXT("ChildrenUnavailable", "The statistics hierarchy can't be walked.");
			}
			else if (Entries.IsEmpty())
			{
				EmptyMessage = FText::Format(
					LOCTEXT("GroupEmpty", "The statistics group '{0}' is empty."), FText::FromName(StatGroup));
			}
		}

		if (!EmptyMessage.IsEmpty())
		{
			Entries.Add(SNew(STextBlock)
				.Text(EmptyMessage)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground()));
		}

		if (Orientation == Orient_Horizontal)
		{
			TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
			for (const TSharedRef<SWidget>& Entry : Entries)
			{
				Row->AddSlot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(Private::StatEntryPadding)
					[
						Entry
					];
			}
			return Row;
		}

		TSharedRef<SVerticalBox> Column = SNew(SVerticalBox);
		for (const TSharedRef<SWidget>& Entry : Entries)
		{
			Column->AddSlot()
				.AutoHeight()
				.Padding(Private::StatEntryPadding)
				[
					Entry
				];
		}
		return Column;
	}

	TSharedRef<SWidget> STedsStatsWidget::CreateStatEntry(RowHandle StatRow) const
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					CreateStatName(StatRow)
				]
			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(Private::NameToValueSpacing)
				[
					CreateStatValues(StatRow)
				];
	}

	TSharedRef<SWidget> STedsStatsWidget::CreateStatMenuEntry(RowHandle StatRow) const
	{
		return SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.OnGetMenuContent(FOnGetContent::CreateSP(this, &STedsStatsWidget::CreateStatMenuContent, StatRow))
			.ButtonContent()
			[
				CreateStatEntry(StatRow)
			];
	}

	TSharedRef<SWidget> STedsStatsWidget::CreateStatMenuContent(RowHandle StatRow) const
	{
		// Nothing in the menu is there to be picked, so selecting an entry shouldn't dismiss it, and a breakdown short enough
		// to read at a glance doesn't need searching.
		FMenuBuilder MenuBuilder(
			/*bShouldCloseWindowAfterMenuSelection*/ false, nullptr, nullptr, /*bCloseSelfOnly*/ false, &FAppStyle::Get(),
			/*bSearchable*/ false);
		FillStatMenu(MenuBuilder, StatRow);

		return SNew(SBox)
			.MinDesiredWidth(Private::StatMenuMinWidth)
			[
				MenuBuilder.MakeWidget()
			];
	}

	void STedsStatsWidget::FillStatMenu(FMenuBuilder& MenuBuilder, RowHandle StatRow) const
	{
		// Filled as the menu opens, so a breakdown added later still shows and only the unfolded levels cost anything.
		Storage->IterateChildren(StatsHierarchy, StatRow,
			[this, &MenuBuilder](const ICoreProvider&, RowHandle Child)
			{
				if (Storage->HasChildren(StatsHierarchy, Child))
				{
					MenuBuilder.AddSubMenu(
						CreateStatEntry(Child),
						FNewMenuDelegate::CreateSP(this, &STedsStatsWidget::FillStatMenu, Child));
				}
				else
				{
					MenuBuilder.AddWidget(CreateStatEntry(Child), FText::GetEmpty());
				}
				return true;
			});
	}

	TSharedRef<SWidget> STedsStatsWidget::CreateStatName(RowHandle StatRow) const
	{
		TSharedPtr<SWidget> NameWidget;
		if (UiProvider)
		{
			// Only the name column is offered, as an exact match against the whole row would also see the values.
			TArray<TWeakObjectPtr<const UScriptStruct>> NameColumn = { FStatNameColumn::StaticStruct() };
			const RowHandle PurposeRow = UiProvider->FindPurpose(UiProvider->GetGeneralWidgetPurposeID());
			const TableHandle WidgetTable = UiProvider->GetWidgetTable();
			const FMetaDataView Arguments;

			UiProvider->CreateWidgetConstructors(PurposeRow, IUiProvider::EMatchApproach::ExactMatch, NameColumn, Arguments,
				[this, StatRow, WidgetTable, &Arguments, &NameWidget](
					IUiProvider::FWidgetConstructorPtr Constructor,
					TConstArrayView<TWeakObjectPtr<const UScriptStruct>> /*MatchedColumns*/)
				{
					const RowHandle WidgetRow = Storage->AddRow(WidgetTable);
					Storage->ChangeColumns(WidgetRow).AddData(FTypedElementRowReferenceColumn{ .Row = StatRow }).Commit();

					NameWidget = UiProvider->ConstructWidget(WidgetRow, *Constructor, Arguments);
					if (!NameWidget.IsValid())
					{
						Storage->RemoveRow(WidgetRow);
					}
					return false;
				});
		}
		return NameWidget ? NameWidget.ToSharedRef() : SNullWidget::NullWidget;
	}

	TSharedRef<SWidget> STedsStatsWidget::CreateStatValues(RowHandle StatRow) const
	{
		TSharedPtr<SWidget> Values;
		if (UiProvider)
		{
			// The value widget declares no columns, so an exact match hands it the whole row.
			const RowHandle PurposeRow = UiProvider->FindPurpose(FStatValueWidgetConstructor::GetPurposeID());
			Values = UiProvider->ConstructWidget(PurposeRow, IUiProvider::EMatchApproach::ExactMatch, StatRow, FMetaDataView());
		}
		return Values ? Values.ToSharedRef() : SNullWidget::NullWidget;
	}
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE
