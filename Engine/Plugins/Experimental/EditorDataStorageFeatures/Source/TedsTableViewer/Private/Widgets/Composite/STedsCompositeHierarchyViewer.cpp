// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Composite/STedsCompositeHierarchyViewer.h"

#include "DragAndDrop/Widgets/WidgetDropHandler.h"
#include "TedsQueryStackInterfaces.h"
#include "Widgets/STedsFilterBar.h"
#include "Widgets/STedsSearchBox.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "TedsCompositeHierarchyViewer"

namespace UE::Editor::DataStorage
{

	FTedsCompositeHierarchyViewerShowOption::FTedsCompositeHierarchyViewerShowOption(const FText& InShowSettingTitle, const FText& InShowSettingTitleToolTip, bool bInActive)
		: ShowOptionTitle(InShowSettingTitle)
		, ShowOptionToolTip(InShowSettingTitleToolTip)
		, bActive(bInActive)
	{
	}

	bool FTedsCompositeHierarchyViewerShowOption::IsActive() const
	{
		return bActive;
	}

	void FTedsCompositeHierarchyViewerShowOption::ToggleIsActive()
	{
		bActive = !bActive;
		OnToggleEvent.Broadcast(bActive);
	}

	void FTedsCompositeHierarchyViewerShowOption::AddMenu(FMenuBuilder& InMenuBuilder)
	{
		TSharedRef<FTedsCompositeHierarchyViewerShowOption> SharedThis = AsShared();

		InMenuBuilder.AddMenuEntry(
			ShowOptionTitle,
			ShowOptionToolTip,
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(SharedThis, &FTedsCompositeHierarchyViewerShowOption::ToggleIsActive),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(SharedThis, &FTedsCompositeHierarchyViewerShowOption::IsActive)
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);
	}

	void STedsCompositeHierarchyViewer::Construct(const FArguments& InArgs, TSharedPtr<IHierarchyViewerDataInterface> InHierarchyInterface)
	{
		ShowOptions = InArgs._ShowOptions;

		TSharedPtr<SVerticalBox> ContentWidget = SNew(SVerticalBox);

		const bool bFilteringEnabled = InArgs._EnableFiltering;
		const bool bSearchingEnabled = InArgs._EnableSearching;

		SHierarchyViewer::FArguments HierarchyViewerArgs = InArgs._HierarchyViewerArgs;
		TSharedPtr<QueryStack::IRowNode> QueryStackNode = HierarchyViewerArgs._AllNodeProvider;
		
		if(bFilteringEnabled || bSearchingEnabled)
		{
			// Box containing the default search + filter widgets
			TSharedPtr<SHorizontalBox> FilterSearchBar = SNew(SHorizontalBox);

			if (bSearchingEnabled)
			{
				SearchBox = SNew(STedsSearchBox)
					.InSearchableRowNode(QueryStackNode)
					.OutSearchNode(&SearchNode);

				if (SearchNode.IsValid())
				{
					QueryStackNode = SearchNode;
				}
			}
			if (bFilteringEnabled)
			{
				FilterBar = SNew(STedsFilterBar)
					.InFilterableRowNode(QueryStackNode)
					.OutFilteredNode(&FilterNode)
					.CommonSectionFilters(InArgs._CommonSectionFilters)
					.Filters(InArgs._Filters)
					.ClassFilters(InArgs._ClassFilters)
					.UseSectionsForCategories(InArgs._UseSectionsForCategories)
					.OnPostFiltersChanged_Lambda([this]()
					{
						if (HierarchyViewer.IsValid() && FilterNode.IsValid())
						{
							// Forward the updated FilterNode to the Model QueryStack since it holds a static copy to the old filter node
							// Only called when the filters have changed, meaning the query stack has to be recomputed
							HierarchyViewer->SetQueryStack(FilterNode);
						}
					});

				if (FilterNode.IsValid())
				{
					QueryStackNode = FilterNode;
				}
			}

			// Add Filter Menu Button before Search Box if it was successfully created
			if (FilterBar)
			{
				FilterSearchBar->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(2.0f)
				[
					FilterBar->MakeAddFilterButton(FilterBar.ToSharedRef())
				];
			}
			// Add Search Box if it was successfully created
			if (SearchBox)
			{
				FilterSearchBar->AddSlot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(2.0f)
				[
					SearchBox.ToSharedRef()
				];
			}

			// Add Filter menu dropdown button + search bar above the viewer
			// TODO: Make it so that different default styles can be set to show the Filter/Search bar in different ways
			ContentWidget->AddSlot()
			.AutoHeight()
			[
				FilterSearchBar.ToSharedRef()
			];

			// Add Filter shelf
			if (bFilteringEnabled)
			{
				ContentWidget->AddSlot()
				.AutoHeight()
				.Padding(2.0f)
				[
					FilterBar.ToSharedRef()
				];
			}

			// View mode combo button
			FilterSearchBar->AddSlot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SAssignNew(SettingsComboButton, SComboButton)
					.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButtonWithIcon") // Use the tool bar item style for this button
					.OnGetMenuContent(this, &STedsCompositeHierarchyViewer::GetSettingsButtonContent)
					.HasDownArrow(false)
					.ButtonContent()
					[
						SNew(SImage)
							.ColorAndOpacity(FSlateColor::UseForeground())
							.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					]
			];
		}

		HierarchyViewerArgs.AllNodeProvider(QueryStackNode);
		SAssignNew(HierarchyViewer, SHierarchyViewer, MoveTemp(InHierarchyInterface))
			.AllNodeProvider(HierarchyViewerArgs._AllNodeProvider)
			.TableViewerIdentifier(HierarchyViewerArgs._TableViewerIdentifier)
			.Columns(HierarchyViewerArgs._Columns)
			.EmptyRowsMessage(HierarchyViewerArgs._EmptyRowsMessage)
			.CellWidgetPurpose(HierarchyViewerArgs._CellWidgetPurpose)
			.HeaderWidgetPurpose(HierarchyViewerArgs._HeaderWidgetPurpose)
			.ColumnMetaData(HierarchyViewerArgs._ColumnMetaData)
			.ListSelectionMode(HierarchyViewerArgs._ListSelectionMode)
			.OnSelectionChanged(HierarchyViewerArgs._OnSelectionChanged)
			.GetCustomTableViewerRowMapping(HierarchyViewerArgs._GetCustomTableViewerRowMapping)
			.PrimaryColumn(HierarchyViewerArgs._PrimaryColumn)
			.AllowInvisibleItemSelection(HierarchyViewerArgs._AllowInvisibleItemSelection);
		
		ContentWidget->AddSlot()
		[
			HierarchyViewer->AsWidget()
		];
		
		ChildSlot
		[
			ContentWidget.ToSharedRef()
		];
	}

	void STedsCompositeHierarchyViewer::SetQueryStack(TSharedPtr<QueryStack::IRowNode> InRowQueryStack)
	{
		HierarchyViewer->SetQueryStack(InRowQueryStack);
	}

	void STedsCompositeHierarchyViewer::SetColumns(const TArray<TWeakObjectPtr<const UScriptStruct>>& InColumns)
	{
		HierarchyViewer->SetColumns(InColumns);
	}
	
	void STedsCompositeHierarchyViewer::SetTableViewerIdentifier(const FName& NewIdentifier)
    {
		HierarchyViewer->SetTableViewerIdentifier(NewIdentifier);
    }

	void STedsCompositeHierarchyViewer::AddCustomRowWidget(const TSharedRef<FTedsTableViewerColumn>& InColumn)
	{
		HierarchyViewer->AddCustomRowWidget(InColumn);
	}

	void STedsCompositeHierarchyViewer::ForEachSelectedRow(TFunctionRef<void(RowHandle)> InCallback) const
	{
		HierarchyViewer->ForEachSelectedRow(InCallback);
	}

	RowHandle STedsCompositeHierarchyViewer::GetWidgetRowHandle() const
	{
		return HierarchyViewer->GetWidgetRowHandle();
	}

	void STedsCompositeHierarchyViewer::SetSelection(RowHandle Row, bool bSelected, const ESelectInfo::Type SelectInfo) const
	{
		HierarchyViewer->SetSelection(Row, bSelected, SelectInfo);
	}

	void STedsCompositeHierarchyViewer::ScrollIntoView(RowHandle Row) const
	{
		HierarchyViewer->ScrollIntoView(Row);
	}

	void STedsCompositeHierarchyViewer::ClearSelection() const
	{
		HierarchyViewer->ClearSelection();
	}

	TSharedRef<SWidget> STedsCompositeHierarchyViewer::AsWidget()
	{
		return HierarchyViewer->AsWidget();
	}

	bool STedsCompositeHierarchyViewer::IsSelected(RowHandle InRow) const
	{
		return HierarchyViewer->IsSelected(InRow);
	}

	bool STedsCompositeHierarchyViewer::IsSelectedExclusively(RowHandle InRow) const
	{
		return HierarchyViewer->IsSelectedExclusively(InRow);
	}

	void STedsCompositeHierarchyViewer::AddFilter(FTedsFilterData& InFilterData) const
	{
		if (FilterBar)
		{
			FilterBar->AddFilter(InFilterData);
		}
	}

	void STedsCompositeHierarchyViewer::AddFilters(const TArray<FTedsFilterData>& InFiltersData) const
	{
		if (FilterBar)
		{
			FilterBar->AddFilters(InFiltersData);
		}
	}

	void STedsCompositeHierarchyViewer::DeleteFilter(const FName& InFilterName) const
	{
		if (FilterBar)
		{
			FilterBar->DeleteFilter(InFilterName);
		}
	}

	void STedsCompositeHierarchyViewer::DeleteAllFilters() const
	{
		if (FilterBar)
		{
			FilterBar->DeleteAllFilters();
		}
	}

	void STedsCompositeHierarchyViewer::SetCommonFilters(const TArray<FName>& InFilters) const
	{
		if (FilterBar)
		{
			FilterBar->SetCommonFilters(InFilters);
		}
	}

	void STedsCompositeHierarchyViewer::ReplaceFilters(const TArray<FTedsFilterData>& InFilters, const bool bPersistFilterStates /*= true*/) const
	{
		if (FilterBar)
		{
			FilterBar->ReplaceFilters(InFilters, bPersistFilterStates);
		}
	}

	void STedsCompositeHierarchyViewer::ExpandAll() const
	{
		HierarchyViewer->ExpandAll();
	}

	void STedsCompositeHierarchyViewer::CollapseAll() const
	{
		HierarchyViewer->CollapseAll();
	}

	void STedsCompositeHierarchyViewer::ExpandWithParents(RowHandle Row)
	{
		HierarchyViewer->ExpandWithParents(Row);
	}

	void STedsCompositeHierarchyViewer::SetDropHandler(TUniquePtr<FWidgetDropHandler> InDropHandler)
	{
		HierarchyViewer->SetDropHandler(MoveTemp(InDropHandler));
	}

	TSharedRef<SWidget> STedsCompositeHierarchyViewer::GetSettingsButtonContent()
	{
		FMenuBuilder MenuBuilder(true, nullptr);

		MenuBuilder.BeginSection("Show", LOCTEXT("ShowHeading", "Show"));

		for (TSharedPtr<FTedsCompositeHierarchyViewerShowOption>& ShowOption : ShowOptions)
		{
			ShowOption->AddMenu(MenuBuilder);
		}

		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

} // namespace UE::Editor::DataStorage


#undef LOCTEXT_NAMESPACE
