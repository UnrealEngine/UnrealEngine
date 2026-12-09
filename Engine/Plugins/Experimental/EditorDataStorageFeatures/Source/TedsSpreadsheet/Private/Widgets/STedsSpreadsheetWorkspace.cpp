// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/STedsSpreadsheetWorkspace.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/Docking/LayoutService.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "TedsSpreadsheetCommands.h"
#include "UObject/Package.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STedsPropertyColumnPanel.h"
#include "Widgets/STedsPropertySpreadsheetViewer.h"
#include "Widgets/STedsSearchBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STedsSpreadsheetWorkspace"

namespace UE::Editor::DataStorage
{
	const FName STedsSpreadsheetWorkspace::GridTabId(TEXT("TedsSpreadsheetWorkspace_Grid"));
	const FName STedsSpreadsheetWorkspace::ColumnsTabId(TEXT("TedsSpreadsheetWorkspace_Columns"));
	const FName STedsSpreadsheetWorkspace::DetailsTabId(TEXT("TedsSpreadsheetWorkspace_Details"));
	
	namespace SpreadsheetWorkspace::Private
	{
		FName MakeLayoutName(FName TableViewerIdentifier)
		{
			return TableViewerIdentifier.IsNone() ? 
				FName(TEXT("TedsSpreadsheetWorkspaceLayout_v1")) :
				FName(*FString::Printf(TEXT("TedsSpreadsheetWorkspaceLayout_%s_v1"), *TableViewerIdentifier.ToString()));
		}
		FText GridTabLabel() { return LOCTEXT("GridTabLabel", "Grid"); }
		FText ColumnsTabLabel() { return LOCTEXT("ColumnsTabLabel", "Pinned Columns"); }
		FText DetailsTabLabel() { return LOCTEXT("DetailsTabLabel", "Details"); }

		// Whether a property change can alter which rows the details view shows, requiring a full rebuild rather
		// than relying on existing rows to pick up the new value on their own.
		bool IsStructuralPropertyChange(const FPropertyChangedEvent& Event)
		{
			switch (Event.ChangeType)
			{
			case EPropertyChangeType::ArrayAdd:
			case EPropertyChangeType::ArrayRemove:
			case EPropertyChangeType::ArrayClear:
			case EPropertyChangeType::Duplicate:
				return true;
			default:
				break;
			}

			return Event.Property && (CastField<FOptionalProperty>(Event.Property) || CastField<FObjectPropertyBase>(Event.Property));
		}
	}
	
	STedsSpreadsheetWorkspace::~STedsSpreadsheetWorkspace()
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
	}

	void STedsSpreadsheetWorkspace::Construct(const FArguments& InArgs)
	{
		ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(
			this, &STedsSpreadsheetWorkspace::HandleObjectPropertyChanged);

		PinnedColumns = MakeShared<FTedsPinnedPropertyColumns>();
		PinnedColumns->SetPropertySourcesDelegate(InArgs._GetPropertySources);
		PinnedColumns->SetIsPropertyVisibleDelegate(InArgs._IsPropertyVisible);
		
		ColumnPanel = SNew(STedsPropertyColumnPanel)
			.PinnedColumns(PinnedColumns);
		
		SourceRowNode = InArgs._QueryStack;
		
		SAssignNew(SearchBox, STedsSearchBox)
			.HintText(InArgs._SearchHintText.IsSet()
				? InArgs._SearchHintText
				: TAttribute<FText>(LOCTEXT("SearchHint", "Search")))
			.InSearchableRowNode(SourceRowNode)
			.OutSearchNode(&SearchNode)
			.InSearchQueryFunction(Queries::BuildConstQueryFunction<bool>(
				[Widget = AsWeak()](Queries::TConstQueryContext<Queries::CurrentRowInfo> Context)
				{
					if (const TSharedPtr<SWidget> WidgetPtr = Widget.Pin())
					{
						return static_cast<STedsSpreadsheetWorkspace*>(WidgetPtr.Get())->DoesRowMatchSearch(Context.GetCurrentRow());
					}
					return true;
				}))
			.OnTextChanged(this, &STedsSpreadsheetWorkspace::HandleSearchTextChanged)
			.DelayChangeNotificationsWhileTyping(true);
		
		Grid = SNew(STedsPropertySpreadsheetViewer, PinnedColumns.ToSharedRef())
			.TableViewerIdentifier(InArgs._SpreadsheetIdentifier)
			.QueryStack(SearchNode.IsValid() ? SearchNode : SourceRowNode)
			.Columns(InArgs._Columns)
			.PrimaryColumn(InArgs._PrimaryColumn)
			.ColumnMetaData(InArgs._ColumnMetaData)
			.ListSelectionMode(InArgs._ListSelectionMode)
			.EmptyRowsMessage(InArgs._EmptyRowsMessage)
			.OnSelectionChanged(this, &STedsSpreadsheetWorkspace::HandleGridSelectionChanged);
		CellAccessibilityDelegate = InArgs._CellAccessibilityDelegate;
		Grid->SetCellAccessibilityDelegate(InArgs._CellAccessibilityDelegate);
		Grid->SetResolveCellOwnerAndPropertyDelegate(InArgs._ResolveCellOwnerAndProperty);
		Grid->SetOnRowsChangedDelegate(FSimpleDelegate::CreateSP(this, &STedsSpreadsheetWorkspace::RequestSelectionRefresh));
		
		CommandList = MakeShared<FUICommandList>();
		CommandList->MapAction(FTedsSpreadsheetCommands::Get().Save, FExecuteAction::CreateSP(this, &STedsSpreadsheetWorkspace::HandleSaveCommand));
		
		DetailsPanel = SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				SAssignNew(DetailsContainer, SVerticalBox)
			];
		
		GridPanel = ConstructGridPanel();
		
		const TSharedRef<SWidget> Panels = InArgs._TabManager.IsValid()
			? ConstructTabLayout(InArgs._TabManager.ToSharedRef(),
				SpreadsheetWorkspace::Private::MakeLayoutName(InArgs._SpreadsheetIdentifier))
			: ConstructSplitterLayout();
		
		ChildSlot
		[
			SNew(SVerticalBox)
			
			+ SVerticalBox::Slot()
			.Padding(FMargin(0.f, 0.f, 0.f, 2.f))
			.AutoHeight()
			[
				ConstructToolbar(InArgs._ToolbarExtender)
			]
			+ SVerticalBox::Slot()
			.Padding(0.f, 2.f, 0.f, 0.f)
			.FillHeight(1.f)
			[
				Panels
			]
		];
		
		RefreshColumnPanel();
		RefreshEditedPackages();
		RefreshDetails();
	}
	
	TSharedRef<SWidget> STedsSpreadsheetWorkspace::ConstructGridPanel()
	{
		return SNew(SVerticalBox)
			
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SearchBox.ToSharedRef()
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				Grid.ToSharedRef()
			];
	}
	
	bool STedsSpreadsheetWorkspace::DoesRowMatchSearch(const RowHandle Row) const
	{
		if (Grid.IsValid() && !SearchTokens.IsEmpty())
		{
			TArray<FString> SearchStrings;
			Grid->GetSearchStringsForRow(Row, SearchStrings);
		
			for (const FString& Token : SearchTokens)
			{
				const bool bTokenFound = SearchStrings.ContainsByPredicate([&Token](const FString& Candidate)
				{
					return Candidate.Contains(Token, ESearchCase::IgnoreCase);
				});
			
				if (!bTokenFound)
				{
					return false;
				}
			}
		}
		return true;
	}
	
	void STedsSpreadsheetWorkspace::HandleSearchTextChanged(const FText& InSearchText)
	{
		SearchTokens.Reset();
		InSearchText.ToString().ParseIntoArrayWS(SearchTokens);
	}
	
	FRowHandleArrayView STedsSpreadsheetWorkspace::GetUnfilteredRows() const
	{
		return SourceRowNode.IsValid() ? SourceRowNode->GetRows() : FRowHandleArrayView();
	}
	
	TSharedRef<SWidget> STedsSpreadsheetWorkspace::ConstructToolbar(const TSharedPtr<FExtender>& ToolbarExtender)
	{
		FSlimHorizontalToolBarBuilder ToolBarBuilder(nullptr, FMultiBoxCustomization::None, ToolbarExtender);
		
		ToolBarBuilder.BeginSection("Asset");
		{
			ToolBarBuilder.AddToolBarButton(
				FUIAction(
					FExecuteAction::CreateSP(this, &STedsSpreadsheetWorkspace::HandleSaveClicked),
					FCanExecuteAction::CreateSP(this, &STedsSpreadsheetWorkspace::CanSave)),
				NAME_None,
				FText(),
				LOCTEXT("SaveToolTip", "Save the assets and levels the rows in this spreadsheet belong to."),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "AssetEditor.SaveAsset"));
		}
		ToolBarBuilder.EndSection();
		
		ToolBarBuilder.BeginSection("Columns");
		ToolBarBuilder.EndSection();
		
		return ToolBarBuilder.MakeWidget();
	}

	void STedsSpreadsheetWorkspace::RefreshEditedPackages()
	{
		EditedPackages.Reset();
		
		if (!Grid.IsValid() || !PinnedColumns)
		{
			return;
		}
		
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!Storage)
		{
			return;
		}
		
		TArray<FTedsPropertySource> Sources;
		
		for (RowHandle Row : GetUnfilteredRows())
		{
			PinnedColumns->GetPropertySources(*Storage, Row, Sources);

			for (const FTedsPropertySource& Source : Sources)
			{
				if (UObject* SourceObject = Source.Object.Get())
				{
					EditedPackages.AddUnique(SourceObject->GetPackage());
				}
			}
		}
		
		EditedPackages.RemoveAll([](const TWeakObjectPtr<UPackage>& Package)
			{
				return !Package.IsValid() || Package.Get() == GetTransientPackage();
			});
	}
	
	bool STedsSpreadsheetWorkspace::CanSave() const
	{
		return EditedPackages.ContainsByPredicate([](const TWeakObjectPtr<UPackage>& Package)
			{
				const UPackage* Resolved = Package.Get();
				return Resolved && Resolved->IsDirty();
			});
	}
	
	FReply STedsSpreadsheetWorkspace::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		return CommandList->ProcessCommandBindings(InKeyEvent) ? FReply::Handled() : SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
	}

	void STedsSpreadsheetWorkspace::HandleSaveCommand()
	{
		// Commits any in-progress cell edit, refreshes the packages, then saves them
		if (Grid.IsValid() && Grid->HasFocusedDescendants())
		{
			FSlateApplication::Get().SetKeyboardFocus(Grid->GetListView(), EFocusCause::SetDirectly);
		}
		RefreshEditedPackages();
		if (CanSave())
		{
			HandleSaveClicked();
		}
	}

	void STedsSpreadsheetWorkspace::HandleSaveClicked()
	{
		// Rows may have arrived since construction
		RefreshEditedPackages();

		TArray<UPackage*> PackagesToSave;
		PackagesToSave.Reserve(EditedPackages.Num());
		
		for (const TWeakObjectPtr<UPackage>& Package : EditedPackages)
		{
			if (UPackage* Resolved = Package.Get())
			{
				PackagesToSave.Add(Resolved);
			}
		}
		
		if (PackagesToSave.IsEmpty())
		{
			return;
		}

		FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, /*bCheckDirty*/ true, /*bPromptToSave*/ false);

		bForceDetailsRefreshPending = true;
		RequestSelectionRefresh();
	}
	
	TSharedRef<SWidget> STedsSpreadsheetWorkspace::ConstructTabLayout(const TSharedRef<FTabManager>& InTabManager, FName LayoutName)
	{
		TabManager = InTabManager;
		TabManager->SetAllowWindowMenuBar(true);
		
		const TSharedPtr<SDockTab> HostTab = TabManager->GetOwnerTab();
		const TSharedPtr<SWindow> HostWindow = HostTab.IsValid() ? HostTab->GetParentWindow() : nullptr;
		
		RegisterTabSpawners();
		
		TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout(LayoutName)
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.15f)
				->SetHideTabWell(true)
				->AddTab(ColumnsTabId, ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.65f)
				->SetHideTabWell(true)
				->AddTab(GridTabId, ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.20f)
				->AddTab(DetailsTabId, ETabState::OpenedTab)
			)
		);
		
		Layout = FLayoutSaveRestore::LoadFromConfig(GEditorLayoutIni, Layout);
		
		TabManager->SetOnPersistLayout(
			FTabManager::FOnPersistLayout::CreateStatic(
				[](const TSharedRef<FTabManager::FLayout>& InLayout)
				{
					if (InLayout->GetPrimaryArea().Pin().IsValid())
					{
						FLayoutSaveRestore::SaveToConfig(GEditorLayoutIni, InLayout);
					}
				}));
		
		TSharedPtr<SWidget> Restored = TabManager->RestoreFrom(Layout, HostWindow);
		if (!Restored.IsValid())
		{
			TabManager.Reset();
			return ConstructSplitterLayout();
		}
		FMenuBarBuilder MenuBarBuilder{TSharedPtr<FUICommandList>()};
		MenuBarBuilder.AddPullDownMenu(
			LOCTEXT("WindowMenuLabel", "Window"),
			FText::GetEmpty(),
			FNewMenuDelegate::CreateSP(this, &STedsSpreadsheetWorkspace::FillWindowMenu),
			"Window");
		
		TSharedRef<SWidget> MenuWidget = MenuBarBuilder.MakeWidget();
		TabManager->SetMenuMultiBox(MenuBarBuilder.GetMultiBox(), MenuWidget);
		
		return Restored.ToSharedRef();
	}
	
	TSharedRef<SWidget> STedsSpreadsheetWorkspace::ConstructSplitterLayout()
	{
		return SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			
			+ SSplitter::Slot()
			.Value(0.22f)
			[
				ColumnPanel.ToSharedRef()
			]
			
			+ SSplitter::Slot()
			.Value(0.55f)
			[
				GridPanel.ToSharedRef()
			]
			
			+ SSplitter::Slot()
			.Value(0.23f)
			[
				DetailsPanel.ToSharedRef()
			];
	}
	
	void STedsSpreadsheetWorkspace::RegisterTabSpawners()
	{
		using namespace SpreadsheetWorkspace::Private;
		
		const TSharedRef<FWorkspaceItem> MenuGroup =
			TabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenuCategory", "Spreadsheet"));
		
		TabManager->RegisterTabSpawner(GridTabId, FOnSpawnTab::CreateSP(this, &STedsSpreadsheetWorkspace::SpawnTab_Grid))
			.SetGroup(MenuGroup)
			.SetDisplayName(GridTabLabel())
			.SetAutoGenerateMenuEntry(false)
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Viewports"));
		
		TabManager->RegisterTabSpawner(ColumnsTabId, FOnSpawnTab::CreateSP(this, &STedsSpreadsheetWorkspace::SpawnTab_Columns))
			.SetGroup(MenuGroup)
			.SetDisplayName(ColumnsTabLabel())
			.SetTooltipText(LOCTEXT("ColumnsTabToolTip", "Choose which of the rows' properties are shown as columns."))
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "PropertyEditor.Grid.TabIcon"));
		
		TabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateSP(this, &STedsSpreadsheetWorkspace::SpawnTab_Details))
			.SetGroup(MenuGroup)
			.SetDisplayName(DetailsTabLabel())
			.SetTooltipText(LOCTEXT("DetailsTabToolTip", "The full details of the rows selected in the grid."))
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));
	}
	
	TSharedRef<SDockTab> STedsSpreadsheetWorkspace::MakeTabWidget(const FText& Label, const TSharedRef<SWidget>& Content)
	{
		return SNew(SDockTab)
			.TabRole(ETabRole::PanelTab)
			.Label(Label)
			[
				Content
			];
	}
	
	TSharedRef<SDockTab> STedsSpreadsheetWorkspace::SpawnTab_Grid(const FSpawnTabArgs& Args)
	{
		return MakeTabWidget(SpreadsheetWorkspace::Private::GridTabLabel(), GridPanel.ToSharedRef());
	}
	
	TSharedRef<SDockTab> STedsSpreadsheetWorkspace::SpawnTab_Columns(const FSpawnTabArgs& Args)
	{
		return MakeTabWidget(SpreadsheetWorkspace::Private::ColumnsTabLabel(), ColumnPanel.ToSharedRef());
	}
	
	TSharedRef<SDockTab> STedsSpreadsheetWorkspace::SpawnTab_Details(const FSpawnTabArgs& Args)
	{
		return MakeTabWidget(SpreadsheetWorkspace::Private::DetailsTabLabel(), DetailsPanel.ToSharedRef());
	}
	
	void STedsSpreadsheetWorkspace::FillWindowMenu(FMenuBuilder& MenuBuilder)
	{
		if (TabManager)
		{
			TabManager->PopulateLocalTabSpawnerMenu(MenuBuilder);
		}
	}
	
	TArray<RowHandle> STedsSpreadsheetWorkspace::GetSelectedRows() const
	{
		TArray<RowHandle> SelectedRows;
		if (Grid.IsValid())
		{
			Grid->ForEachSelectedRow([&SelectedRows](RowHandle Row)
			{
				SelectedRows.Add(Row);
			});
		}
		return SelectedRows;
	}
	
	void STedsSpreadsheetWorkspace::RefreshColumnPanel(bool bForceRefresh)
	{
		if (ColumnPanel.IsValid() && Grid.IsValid())
		{
			TArray<RowHandle> SelectedRows = GetSelectedRows();
			if (!SelectedRows.IsEmpty())
			{
				ColumnPanel->SetRows(SelectedRows, bForceRefresh);
				return;
			}
			
			ColumnPanel->SetRows(GetUnfilteredRows(), bForceRefresh);
		}
	}
	
	void STedsSpreadsheetWorkspace::RequestSelectionRefresh()
	{
		if (!bSelectionRefreshPending)
		{
			bSelectionRefreshPending = true;

			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &STedsSpreadsheetWorkspace::HandleSelectionRefreshTimer));
		}
	}

	void STedsSpreadsheetWorkspace::RequestForceRefresh()
	{
		bForceDetailsRefreshPending = true;
		RequestSelectionRefresh();
	}

	EActiveTimerReturnType STedsSpreadsheetWorkspace::HandleSelectionRefreshTimer(double, float)
	{
		bSelectionRefreshPending = false;

		RefreshDetails(bForceDetailsRefreshPending);
		RefreshColumnPanel(bForceDetailsRefreshPending);
		if (bForceDetailsRefreshPending && Grid.IsValid())
		{
			Grid->RefreshPinnedColumnWidgets();
		}
		bForceDetailsRefreshPending = false;
		RefreshEditedPackages();

		return EActiveTimerReturnType::Stop;
	}
	
	bool STedsSpreadsheetWorkspace::IsDetailsPropertyVisible(const FPropertyAndParent& PropertyAndParent, FName Token) const
	{
		if (!PinnedColumns.IsValid())
		{
			return true;
		}

		// A grouped selection shows one details row for every object sharing this property, so it's only visible if all of them allow it
		for (const TWeakObjectPtr<UObject>& Object : PropertyAndParent.Objects)
		{
			if (UObject* SourceObject = Object.Get())
			{
				const FTedsPropertySource Source{ .Token = Token, .Label = FText::GetEmpty(), .Object = SourceObject };
				if (!PinnedColumns->IsPropertyVisible(Source, PropertyAndParent.Property, PropertyAndParent.ParentProperties))
				{
					return false;
				}
			}
		}
		return true;
	}
	
	bool STedsSpreadsheetWorkspace::IsDetailsPropertyReadOnly(const FPropertyAndParent& PropertyAndParent, FName Token) const
	{
		if (CellAccessibilityDelegate.IsBound())
		{
			const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);

			// A bulk edit applies to every selected object sharing this property, so it's only writable if all of them are
			for (const TWeakObjectPtr<UObject>& Object : PropertyAndParent.Objects)
			{
				if (UObject* SourceObject = Object.Get())
				{
					const RowHandle OwnerRow = Compatibility ? Compatibility->FindRowWithCompatibleObject(SourceObject) : InvalidRowHandle;
					if (OwnerRow == InvalidRowHandle ||
						!CellAccessibilityDelegate.Execute(OwnerRow, PropertyAndParent.Property, PropertyAndParent.ParentProperties, ECellAccess::Write))
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	void STedsSpreadsheetWorkspace::RefreshDetails(bool bForceRefresh)
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (DetailsContainer.IsValid() && Grid.IsValid() && PinnedColumns && Storage)
		{
			TArray<RowHandle> Rows = GetSelectedRows();
			if (Rows.IsEmpty())
			{
				const FRowHandleArrayView AllRows = GetUnfilteredRows();
				Rows.Append(AllRows.GetData(), AllRows.Num());
			}

			int32 ContributingRowCount = 0;
			const TArray<FTedsPropertySourceGroup> Groups =
				PinnedColumns->GroupPropertySourcesByToken(*Storage, Rows, &ContributingRowCount);

			DetailsObjects.Reset();

			if (Groups.IsEmpty())
			{
				DetailsContainerTokens.Reset();
				DetailsContainer->ClearChildren();

				const FText Message = (ContributingRowCount == 0)
					? LOCTEXT("NoRows", "There are no rows to show details for.")
					: LOCTEXT("NothingInCommon", "The selected rows have nothing in common.\nSelect fewer rows to see their details.");

				DetailsContainer->AddSlot()
					.AutoHeight()
					.Padding(4.0f, 24.0f, 4.0f, 4.0f)
					[
						SNew(STextBlock)
						.Text(Message)
						.AutoWrapText(true)
						.Justification(ETextJustify::Center)
					];

				for (const TPair<FName, TSharedPtr<IDetailsView>>& Pair : DetailsViewsByToken)
				{
					if (Pair.Value.IsValid())
					{
						Pair.Value->SetObjects(TArray<UObject*>());
					}
				}
				return;
			}

			TArray<FName> NewTokens;
			NewTokens.Reserve(Groups.Num());
			for (const FTedsPropertySourceGroup& Group : Groups)
			{
				NewTokens.Add(Group.Token);
			}
			const bool bRebuildSlots = (NewTokens != DetailsContainerTokens);

			FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			static const FSlateRoundedBoxBrush CardBrush(FStyleColors::Panel, 4.0f, FStyleColors::Recessed, 1.0f);

			if (bRebuildSlots)
			{
				DetailsContainer->ClearChildren();
			}

			bool bIsFirstGroup = true;
			for (const FTedsPropertySourceGroup& Group : Groups)
			{
				TSharedPtr<IDetailsView>& View = DetailsViewsByToken.FindOrAdd(Group.Token);
				if (!View.IsValid())
				{
					FDetailsViewArgs DetailsViewArgs;
					DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
					DetailsViewArgs.bHideSelectionTip = true;
					DetailsViewArgs.bAllowSearch = false;
					DetailsViewArgs.bShowOptions = false;
					View = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
					View->HideFilterArea(true);

					View->SetIsPropertyVisibleDelegate(
						FIsPropertyVisible::CreateSP(this, &STedsSpreadsheetWorkspace::IsDetailsPropertyVisible, Group.Token));
					View->SetIsPropertyReadOnlyDelegate(
						FIsPropertyReadOnly::CreateSP(this, &STedsSpreadsheetWorkspace::IsDetailsPropertyReadOnly, Group.Token));
				}

				View->SetObjects(Group.Objects, bForceRefresh);
				DetailsObjects.Append(Group.Objects);

				TSharedPtr<SBorder>& CardBorder = CardBordersByToken.FindOrAdd(Group.Token);
				if (bRebuildSlots)
				{
					DetailsContainer->AddSlot()
					.AutoHeight()
					.Padding(0.0f, bIsFirstGroup ? 0.0f : 4.0f, 0.0f, 0.0f)
					[
						SAssignNew(CardBorder, SBorder)
						.Visibility(EVisibility::Collapsed)
						.BorderImage(FAppStyle::Get().GetBrush("ProjectBrowser.ProjectTile.DropShadow"))
						.BorderBackgroundColor(FLinearColor(1.0f, 1.0f, 1.0f, 0.5f))
						.Padding(6.0f)
						[
							SNew(SBorder)
							.BorderImage(&CardBrush)
							.Padding(8.0f)
							[
								View.ToSharedRef()
							]
						]
					];
				}

				if (CardBorder)
				{
					CardBorder->SetVisibility(View->CountRows() > 0 ? EVisibility::Visible : EVisibility::Collapsed);
				}
				bIsFirstGroup = false;
			}

			if (bRebuildSlots)
			{
				DetailsContainerTokens = MoveTemp(NewTokens);
			}
		}
	}
	
	void STedsSpreadsheetWorkspace::HandleObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
	{
		if (DetailsObjects.ContainsByPredicate([Object](const TWeakObjectPtr<UObject>& WeakObject) { return WeakObject.Get() == Object; }))
		{
			if (SpreadsheetWorkspace::Private::IsStructuralPropertyChange(Event))
			{
				bForceDetailsRefreshPending = true;
			}
			RequestSelectionRefresh();
		}
	}

	void STedsSpreadsheetWorkspace::HandleGridSelectionChanged(RowHandle Row, ESelectInfo::Type SelectInfo)
	{
		RequestSelectionRefresh();
	}
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE
