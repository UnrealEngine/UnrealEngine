// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularTestRunnerWindow.h"

#if WITH_MODULAR_TEST_RUNNER

#include "AutomationState.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Filters/GenericFilter.h"
#include "Filters/SBasicFilterBar.h"
#include "Filters/SFilterSearchBox.h"
#include "Misc/ConfigCacheIni.h"
#include "ModularTestRunnerStyle.h"
#include "ModularTestViewModel.h"
#include "Modules/ModuleManager.h"
#include "ModularTestRunnerMenu.h"
#include "MTFTestContext.h"
#include "PropertyEditorModule.h"
#include "Styling/StyleColors.h"
#include "TestItems.h"
#include "Widgets/Views/STreeView.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "ModularTestRunnerWindow"

namespace ModularTestRunnerWindow::Private
{
	const FSlateBrush* GetStatusIcon(EAutomationState Status)
	{
		switch (Status)
		{
		case EAutomationState::Success: return FModularTestRunnerStyle::Get().GetBrush("ModularTestRunner.Success");
		case EAutomationState::Fail: return FModularTestRunnerStyle::Get().GetBrush("ModularTestRunner.Fail");
		case EAutomationState::InProcess: return FModularTestRunnerStyle::Get().GetBrush("ModularTestRunner.InProcess");
		case EAutomationState::Skipped: return FModularTestRunnerStyle::Get().GetBrush("ModularTestRunner.Skipped");
		default: return FModularTestRunnerStyle::Get().GetBrush("ModularTestRunner.NotRun");
		}
	};

	TSharedRef<FFilterBase<FTestItemPtr>> CreateContextFilter(EMTFTestContext Context, const FString& InName, const FText& InDisplayName)
	{
		static TSharedRef<FFilterCategory> Category = MakeShared<FFilterCategory>(
			LOCTEXT("ContextFiltersLabel", "Context"),
			LOCTEXT("ContextFiltersTooltip", "Filter tests by the runtime context they require"));

		const auto Filter = FGenericFilter<FTestItemPtr>::FOnItemFiltered::CreateLambda([Context](const FTestItemPtr& Item)
		{
			return EnumHasAnyFlags(Item->GetContext(), Context); 
		});

		return MakeShared<FGenericFilter<FTestItemPtr>>(Category, InName, InDisplayName, Filter);
	}

	TSharedRef<TTextFilter<FTestItemPtr>> CreateTextFilter()
	{
		const auto Filter = TTextFilter<FTestItemPtr>::FItemToStringArray::CreateLambda([](FTestItemPtr InItem, TArray<FString>& OutStrings)
		{
			if (InItem)
			{
				OutStrings.Add(InItem->GetDisplayName());
			}
		});

		return MakeShared<TTextFilter<FTestItemPtr>>(Filter);
	}

	TArray<TSharedRef<FFilterBase<FTestItemPtr>>> CreateContextFilters()
	{
		return TArray
		{
			CreateContextFilter(EMTFTestContext::Editor, "Editor", LOCTEXT("ModularTestRunnerContextEditor", "Editor")),
			CreateContextFilter(EMTFTestContext::Client, "Client", LOCTEXT("ModularTestRunnerContextClient", "Client")),
			CreateContextFilter(EMTFTestContext::Server, "Server", LOCTEXT("ModularTestRunnerContextServer", "Server")),
			CreateContextFilter(EMTFTestContext::Commandlet, "Commandlet", LOCTEXT("ModularTestRunnerContextCommandlet", "Commandlet"))
		};
	}

	constexpr FStringView ConfigName = TEXTVIEW("ModularTestRunnerWindow");
	constexpr FStringView ExpandedItemsConfig = TEXTVIEW("ExpandedItems");

	bool LoadExpansionStateFromConfig(TSet<FName>& Keys)
	{
		TArray<FString> KeyArray;
		if (GConfig->GetArray(ConfigName.GetData(), ExpandedItemsConfig.GetData(), KeyArray, GEditorPerProjectIni))
		{
			Algo::Transform(KeyArray, Keys, [](const FString& Name) { return FName(Name); });
			return true;
		}
		return false;
	}

	void SaveExpansionStateToConfig(const TSet<FName>& Keys)
	{
		TArray<FString> ConfigKeys;
		Algo::Transform(Keys, ConfigKeys, [](const FName& Name)	{ return Name.ToString(); });

		GConfig->SetArray(ConfigName.GetData(), ExpandedItemsConfig.GetData(), ConfigKeys, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	struct FFilteredItemsBuilder
	{
		FFilteredItemsBuilder(const TSharedPtr<TFilterCollection<FTestItemPtr>>& CustomFilters,
			const TSharedPtr<TTextFilter<FTestItemPtr>>& TextFilter)
			: CustomFilters(CustomFilters), TextFilter(TextFilter)
		{}

		const TSharedPtr<TFilterCollection<FTestItemPtr>> CustomFilters;
		const TSharedPtr<TTextFilter<FTestItemPtr>> TextFilter;
		TMap<FTestItemPtr, bool> FilteredItems;

		bool DoesItemPassesFilter(const FTestItemPtr& Item) const
		{
			if (Item->GetType() != FTestItemBase::Test)
			{
				return false;
			}

			if (TextFilter && !TextFilter->PassesFilter(Item))
			{
				return false;
			}

			if (!CustomFilters || CustomFilters->Num() <= 0)
			{
				return true;
			}

			for (const TSharedPtr<IFilter<FTestItemPtr>>& Filter : *CustomFilters)
			{
				if (Filter && Filter->PassesFilter(Item))
				{
					return true;
				}
			}

			return false;
		}

		void Build(const TArray<FTestItemPtr>& Items)
		{
			for (const FTestItemPtr& Item : Items)
			{
				if (!FilteredItems.Contains(Item))
				{
					Build(Item->GetChildren());

					bool IsVisible = false;
					if (DoesItemPassesFilter(Item))
					{
						IsVisible = true;
					}
					else if (Item->GetChildren().Num() > 0)
					{
						for (const FTestItemPtr& Child : Item->GetChildren())
						{
							if (FilteredItems[Child])
							{
								IsVisible = true;
								break;
							}
						}
					}
					FilteredItems.Add(Item, IsVisible);
				}
			}
		}
	};

	struct FDefaultExpansionVisitor : ITestItemVisitor
	{
		TSet<FName> DefaultExpansionKeys;

		virtual void Visit(TSharedRef<FPluginItem> Item) override { DefaultExpansionKeys.Add(Item->GetPathKey()); }
		virtual void Visit(TSharedRef<FSuiteItem> Item) override {}
		virtual void Visit(TSharedRef<FTestCaseItem> Item) override {}
	};
}

void SModularTestRunnerWindow::Construct(const FArguments& InArgs)
{
	const TArray<TSharedRef<FFilterBase<FTestItemPtr>>> ContextFilters = ModularTestRunnerWindow::Private::CreateContextFilters();

	TSharedPtr<SFilterSearchBox> SearchBox;
	SAssignNew(SearchBox, SFilterSearchBox)
		.HintText(LOCTEXT("FilterHint", "Filter tests..."))
		.OnTextChanged(this, &SModularTestRunnerWindow::OnFilterTextChanged);

	TextFilter = ModularTestRunnerWindow::Private::CreateTextFilter();
	const auto CreateTextFilterLambda = SBasicFilterBar<FTestItemPtr>::FCreateTextFilter::CreateLambda([this]()
	{
		return MakeShared<FCustomTextFilter<FTestItemPtr>>(TextFilter);
	});

	const TSharedRef<SBasicFilterBar<FTestItemPtr>> FilterBar = SNew(SBasicFilterBar<FTestItemPtr>)
		.CustomFilters(ContextFilters)
		.FilterBarLayout(EFilterBarLayout::Horizontal)
		.bPinAllFrontendFilters(true)
		.FilterPillStyle(EFilterPillStyle::Basic)
		.UseSectionsForCategories(true)
		.FilterSearchBox(SearchBox)
		.CreateTextFilter(CreateTextFilterLambda)
		.OnFilterChanged(this, &SModularTestRunnerWindow::OnFilterChanged);

	const TSharedRef<SWidget> FilterButton = SBasicFilterBar<FTestItemPtr>::MakeAddFilterButton(FilterBar);
	FilterCollection = FilterBar->GetAllActiveFilters();

	ViewModel = MakeShared<FModularTestViewModel>();
	ViewModel->Initialize();
	ViewModel->OnDataChanged.AddSP(this, &SModularTestRunnerWindow::OnDataChanged);
	ViewModel->OnRunStateChanged.AddSP(this, &SModularTestRunnerWindow::OnRunStateChanged);

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs Args;
	Args.bHideSelectionTip = true;
	Args.bAllowSearch = false;
	Args.bShowOptions = false;
	DetailsView = PropertyModule.CreateDetailView(Args);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 4.f, 4.f, 0.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 2.f, 0.f)
			[
				BuildRunButton()
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 2.f, 0.f)
			[
				BuildRefreshButton()
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Fill)
			.Padding(0.f, 0.f, 2.f, 0.f)
			[
				SNew(SButton)
				.VAlign(VAlign_Center)
				.Text(LOCTEXT("CheckAllButton", "Check all"))
				.ToolTipText(LOCTEXT("CheckAllTooltip", "Check all items"))
				.OnClicked_Lambda([this]()
				{
					SetCheckStateForAllItems(true); 
					return FReply::Handled();
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Fill)
			.Padding(0.f, 0.f, 2.f, 0.f)
			[
				SNew(SButton)
				.VAlign(VAlign_Center)
				.Text(LOCTEXT("UncheckAllButton", "Uncheck all"))
				.ToolTipText(LOCTEXT("UncheckAllTooltip", "Uncheck all items"))
				.OnClicked_Lambda([this]()
				{
					SetCheckStateForAllItems(false); 
					return FReply::Handled();
				})
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 2.f, 4.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f, 4.f, 0.f)
			[
				FilterButton
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SearchBox.ToSharedRef()
			]
		]

		// Filter pills row (below toolbar, shown when any pills are pinned)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 2.f, 4.f, 0.f)
		[
			FilterBar
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Vertical)

			+ SSplitter::Slot()
			.Value(0.7f)
			[
				SNew(SSplitter)
				.Orientation(Orient_Horizontal)

				// Tree view
				+ SSplitter::Slot()
				.Value(0.65f)
				[
					SAssignNew(TreeView, STreeView<FTestItemPtr>)
					.TreeItemsSource(&FilteredRootItems)
					.OnGenerateRow(this, &SModularTestRunnerWindow::OnGenerateRow)
					.OnGetChildren(this, &SModularTestRunnerWindow::OnGetChildren)
					.SelectionMode(ESelectionMode::Multi)
					.OnSelectionChanged(this, &SModularTestRunnerWindow::OnSelectionChanged)
					.OnContextMenuOpening(this, &SModularTestRunnerWindow::OnContextMenuOpening)
				]

				// Details panel
				+ SSplitter::Slot()
				.Value(0.35f)
				[
					DetailsView.ToSharedRef()
				]
			]

			// Log panel
			+ SSplitter::Slot()
			.Value(0.3f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.f, 4.f, 4.f, 2.f)
				[
					SNew(STextBlock)
					.Text(this, &SModularTestRunnerWindow::OnGetLogMessageTitle)
					.Font(FAppStyle::GetFontStyle("NormalFont"))
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					[
						SAssignNew(LogListView, SListView<TSharedRef<FTestLogMessage>>)
						.ListItemsSource(&MessageLogs)
						.OnGenerateRow(this, &SModularTestRunnerWindow::OnGenerateRow)
					]
				]
			]
		]
	];

	ViewModel->Refresh();
}

SModularTestRunnerWindow::~SModularTestRunnerWindow()
{
	ModularTestRunnerWindow::Private::SaveExpansionStateToConfig(GetExpansionKeys());

	if (ViewModel.IsValid())
	{
		ViewModel->CancelTests();
		ViewModel->OnDataChanged.RemoveAll(this);
		ViewModel->OnRunStateChanged.RemoveAll(this);
	}
}

TSharedRef<ITableRow> SModularTestRunnerWindow::OnGenerateRow(FTestItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	const FText Label = FText::FromString(Item->GetDisplayName());
	const FSlateFontInfo Font = Item->GetType() == FTestItemBase::EItemType::Plugin 
		? FModularTestRunnerStyle::Get().GetFontStyle("ModularTestRunner.PluginSection") 
		: FModularTestRunnerStyle::Get().GetFontStyle("ModularTestRunner.Section");

	float ExtraLeftPadding = 0.f;
	if (Item->GetType() == FTestItemBase::EItemType::Suite)
	{
		ExtraLeftPadding = 12.f;
	}
	else if (Item->GetType() == FTestItemBase::EItemType::Test)
	{
		ExtraLeftPadding = 24.f;
	}
	
	return SNew(STableRow<FTestItemPtr>, OwnerTable)
	.Padding(FMargin(ExtraLeftPadding, 1.f, 0.f, 1.f))
	.IsEnabled_Lambda([Item]() { return Item->IsValid(); })
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.f, 0.f, 2.f, 0.f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SModularTestRunnerWindow::GetCheckState, Item)
			.OnCheckStateChanged(this, &SModularTestRunnerWindow::OnCheckStateChanged, Item)
		]

		//Status icon
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f, 4.f, 0.f)
		[
			TSharedRef<SWidget>(SNew(SImage)
			.Image_Lambda([Item]() { return ModularTestRunnerWindow::Private::GetStatusIcon(Item->GetStatus()); }))
		]

		// Label
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(Font)
			.HighlightText_Lambda([this]() { return TextFilter ? TextFilter->GetRawFilterText() : FText::GetEmpty(); })
		]
	];
}

TSharedRef<ITableRow> SModularTestRunnerWindow::OnGenerateRow(TSharedRef<FTestLogMessage> Message, const TSharedRef<STableViewBase>& OwnerTable) const
{
	FSlateColor Color = FSlateColor::UseForeground();
	if (Message->Type == EAutomationEventType::Error)
	{
		Color = FStyleColors::Error;
	}
	else if (Message->Type == EAutomationEventType::Warning)
	{
		Color = FStyleColors::Warning;
	}

	return SNew(STableRow<TSharedRef<FTestLogMessage>>, OwnerTable)
	[
		SNew(STextBlock)
		.Text(FText::FromString(Message->Text))
		.ColorAndOpacity(Color)
	];
}

TSharedRef<SWidget> SModularTestRunnerWindow::BuildRunButton() const
{
	return SNew( SButton )
	.ToolTipText( LOCTEXT("StartStopTests", "Start / Stop tests"))
	.OnClicked(this, &SModularTestRunnerWindow::OnClickRunButton)
	[
		SNew(SHorizontalBox)

		// Play icon
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.Image(this, &SModularTestRunnerWindow::GetRunAutomationIcon)
		]

		// Test count
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(this, &SModularTestRunnerWindow::OnGetCheckedTestsCount)
			.ColorAndOpacity(FSlateColor::UseForeground())
		]
	];
}

TSharedRef<SWidget> SModularTestRunnerWindow::BuildRefreshButton() const
{
	return SNew(SButton)
	.ToolTipText(LOCTEXT("RefreshTip", "Refresh tests list"))
	.OnClicked_Lambda([this]()
	{
		ViewModel->Refresh();
		return FReply::Handled();
	})
	.IsEnabled_Lambda([this]() { return !ViewModel->IsRunning(); })
	[
		SNew(SHorizontalBox)

		// refresh icon
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.Image(FModularTestRunnerStyle::Get().GetBrush(TEXT("ModularTestRunner.RefreshTests")))
			.ColorAndOpacity(FSlateColor::UseForeground())
		]

		// label
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("RefreshTests", "Refresh"))
		]
	];
}

FText SModularTestRunnerWindow::OnGetCheckedTestsCount() const
{
	return FText::AsNumber(ViewModel->GetCheckedTestItemsCount());
}

FText SModularTestRunnerWindow::OnGetLogMessageTitle() const
{
	return SelectedItem.IsValid() 
		?  FText::Format(LOCTEXT("MessageLogTitle", "Result: {0}"), FText::FromString(SelectedItem->GetDisplayName())) : FText::GetEmpty();
}

void SModularTestRunnerWindow::SetCheckStateForAllItems(bool bCheckAllItems)
{
	if (ViewModel)
	{
		for (const TSharedPtr<FTestItemBase>& RootItem : ViewModel->GetRootItems())
		{
			SetCheckState(RootItem, bCheckAllItems);
		}
	}
}

void SModularTestRunnerWindow::UpdateMessageLogs()
{
	MessageLogs = SelectedItem.IsValid() ? SelectedItem->GetMessageLogs() : TArray<TSharedRef<FTestLogMessage>>();
}

bool SModularTestRunnerWindow::DoesItemPassesFilters(const FTestItemPtr& Item) const
{
	if (const bool* Found = FilteredItems.Find(Item))
	{
		return Found != nullptr ? *Found : false;
	}

	return false;
}

void SModularTestRunnerWindow::OnGetChildren(FTestItemPtr Item, TArray<FTestItemPtr>& OutChildren)
{
	if (Item)
	{
		for (const FTestItemPtr& Child : Item->GetChildren())
		{
			if (DoesItemPassesFilters(Child))
			{
				OutChildren.Add(Child);
			}
		}
	}
}

void SModularTestRunnerWindow::OnSelectionChanged(FTestItemPtr Item, ESelectInfo::Type)
{
	SelectedItem = Item;
	if (LogListView)
	{
		UpdateMessageLogs();
		LogListView->RequestListRefresh();
	}
	if (Item && DetailsView)
	{
		DetailsView->SetObject(ViewModel->GetDetailsObject(Item));
	}
}

ECheckBoxState SModularTestRunnerWindow::GetCheckState(FTestItemPtr Item) const
{
	return Item ? Item->GetCheckState() : ECheckBoxState::Undetermined;
}

void SModularTestRunnerWindow::SetCheckState(const FTestItemPtr& Item, bool bChecked) const
{
	if (Item)
	{
		if (DoesItemPassesFilters(Item))
		{
			Item->SetChecked(bChecked);
		}
		for (const FTestItemPtr& Child : Item->GetChildren())
		{
			SetCheckState(Child, bChecked);
		}
	}
}

void SModularTestRunnerWindow::OnCheckStateChanged(ECheckBoxState NewState, FTestItemPtr Item)
{
	if (Item)
	{
		SetCheckState(Item, !Item->IsChecked());
		TreeView->RequestTreeRefresh();
	}
}

void SModularTestRunnerWindow::OnDataChanged()
{
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
	
	if (LogListView.IsValid())
	{
		UpdateMessageLogs();
		LogListView->RequestListRefresh();
	}

	UpdateFilters();
}

FReply SModularTestRunnerWindow::OnClickRunButton() const
{
	if (ViewModel->IsRunning())
	{
		ViewModel->CancelTests();
	}
	else
	{
		ViewModel->RunCheckedTests();
	}
	return FReply::Handled();
}

void SModularTestRunnerWindow::OnRunStateChanged() const
{
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SModularTestRunnerWindow::OnFilterTextChanged(const FText& InText)
{
	if (TextFilter)
	{
		if (TextFilter->GetRawFilterText().IsEmpty() && !InText.IsEmpty())
		{
			ExpandedKeys = GetExpansionKeys();
		}
		TextFilter->SetRawFilterText(InText);
	}
	OnFilterChanged();
}

void SModularTestRunnerWindow::UpdateFilters()
{
	ModularTestRunnerWindow::Private::FFilteredItemsBuilder Builder(FilterCollection, TextFilter);
	Builder.Build(ViewModel->GetRootItems());

	FilteredItems = Builder.FilteredItems;
	FilteredRootItems.Empty();
	
	for (const TSharedPtr<FTestItemBase>& Item : ViewModel->GetRootItems())
	{
		if (DoesItemPassesFilters(Item))
		{
			FilteredRootItems.Add(Item);
		}
	}

	if (TextFilter && TreeView)
	{
		if (!bHasLoadedExpandedKeys)
		{
			if (!ModularTestRunnerWindow::Private::LoadExpansionStateFromConfig(ExpandedKeys))
			{
				ModularTestRunnerWindow::Private::FDefaultExpansionVisitor Visitor;
				Visitor.VisitAll(ViewModel->GetRootItems());
				ExpandedKeys = Visitor.DefaultExpansionKeys;
			}
			bHasLoadedExpandedKeys = true;
		}
		if (!TextFilter->GetRawFilterText().IsEmpty())
		{
			for (const TTuple<TSharedPtr<FTestItemBase>, bool>& Item : FilteredItems)
			{
				TreeView->SetItemExpansion(Item.Key, DoesItemPassesFilters(Item.Key));
			}
		}
		else
		{
			SetExpansionFromKeys(ViewModel->GetRootItems(), ExpandedKeys);
		}
	}
}

void SModularTestRunnerWindow::OnFilterChanged()
{
	if (TreeView)
	{
		TreeView->ClearExpandedItems();
		TreeView->RequestTreeRefresh();
	}

	UpdateFilters();
}

TSet<FName> SModularTestRunnerWindow::GetExpansionKeys() const
{
	if (TextFilter && !TextFilter->GetRawFilterText().IsEmpty())
	{
		return ExpandedKeys;
	}

	TSet<FName> Keys;
	if (TreeView)
	{
		TSet<FTestItemPtr> ExpandedItems;
		TreeView->GetExpandedItems(ExpandedItems);
		for (const FTestItemPtr& Item : ExpandedItems)
		{
			if (Item.IsValid())
			{
				Keys.Add(Item->GetPathKey());
			}
		}
	}
	return Keys;
}

void SModularTestRunnerWindow::SetExpansionFromKeys(const TArray<TSharedPtr<FTestItemBase>>& Items, const TSet<FName>& Keys)
{
	if (TreeView)
	{
		for (const FTestItemPtr& Item : Items)
		{
			if (Item.IsValid())
			{
				const auto Key = Item->GetPathKey();
				TreeView->SetItemExpansion(Item, Keys.Contains(Key));
				SetExpansionFromKeys(Item->GetChildren(), Keys);
			}
		}
	}
}

const FSlateBrush* SModularTestRunnerWindow::GetRunAutomationIcon() const
{
	return ViewModel->IsRunning() ? FModularTestRunnerStyle::Get().GetBrush("ModularTestRunner.StopTests") 
		: FModularTestRunnerStyle::Get().GetBrush("ModularTestRunner.RunTests");
}

TSharedPtr<SWidget> SModularTestRunnerWindow::OnContextMenuOpening() const
{
	if (!TreeView.IsValid() || TreeView->GetNumItemsSelected() <= 0)
	{
		return SNullWidget::NullWidget;
	}

	return FModularTestRunnerMenu::BuildMenuForItem(TreeView->GetSelectedItems()[0].ToSharedRef());
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_MODULAR_TEST_RUNNER
