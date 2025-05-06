// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCineAssemblySchemaWindow.h"

#include "Algo/Contains.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetViewUtils.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchemaFactory.h"
#include "CineAssemblyToolsStyle.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IStructureDetailsView.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "NamingTokensEngineSubsystem.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "Settings/ContentBrowserSettings.h"
#include "Styling/StyleColors.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCineAssemblySchemaWindow"

namespace UE::CineAssemblyTools::Private
{
	auto SortTreeItems = [](const TSharedPtr<FSchemaTreeItem>& A, const TSharedPtr<FSchemaTreeItem>& B) { return A->Path < B->Path; };
};

void SCineAssemblySchemaWindow::Construct(const FArguments& InArgs, const FString& InCreateAssetPath)
{
	// Create a new transient CineAssemblySchema to configure in the UI.
	// If the configuration is successful, this will turn into the persistent object created by the factory.
	UCineAssemblySchema* NewSchema = NewObject<UCineAssemblySchema>(GetTransientPackage(), NAME_None, RF_Transient);
	CreateAssetPath = InCreateAssetPath;

	Construct(InArgs, NewSchema, ESchemaConfigMode::CreateNew);
}

void SCineAssemblySchemaWindow::Construct(const FArguments& InArgs, UCineAssemblySchema* InSchema, ESchemaConfigMode InConfigMode)
{
	SchemaToConfigure = TStrongObjectPtr<UCineAssemblySchema>(InSchema);
	Mode = InConfigMode;

	const FVector2D DefaultWindowSize = FVector2D(1400, 750);

	FText WindowTitle;
	if (Mode == ESchemaConfigMode::CreateNew)
	{
		WindowTitle = LOCTEXT("WindowTitleCreateNew", "Create Assembly Schema");
	}
	else if (Mode == ESchemaConfigMode::Edit)
	{
		WindowTitle = LOCTEXT("WindowTitleEdit", "Edit Assembly Schema");
	}

	// Initialize the content tree view with the current list of assets and folders saved in the schema
	InitializeContentTree();

	// Check the UI config settings to determine whether or not to display engine/plugin content by default in this window
	UContentBrowserSettings* ContentBrowserSettings = GetMutableDefault<UContentBrowserSettings>();

	bool bShowEngineContent = true;
	bool bShowPluginContent = true;
	GConfig->GetBool(TEXT("NewCineAssemblySchemaUI"), TEXT("bShowEngineContent"), bShowEngineContent, GEditorPerProjectIni);
	GConfig->GetBool(TEXT("NewCineAssemblySchemaUI"), TEXT("bShowPluginContent"), bShowPluginContent, GEditorPerProjectIni);

	bShowEngineContentCached = ContentBrowserSettings->GetDisplayEngineFolder();
	bShowPluginContentCached = ContentBrowserSettings->GetDisplayPluginFolders();

	ContentBrowserSettings->SetDisplayEngineFolder(bShowEngineContent);
	ContentBrowserSettings->SetDisplayPluginFolders(bShowPluginContent);

	GetOnWindowClosedEvent().AddSP(this, &SCineAssemblySchemaWindow::OnSchemaWindowClosed);

	SWindow::Construct(SWindow::FArguments()
		.Title(WindowTitle)
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(DefaultWindowSize)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			SNew(SBorder)
				.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
						[
							SNew(SSplitter)
								.Orientation(Orient_Horizontal)
								.PhysicalSplitterHandleSize(2.0f)

							+ SSplitter::Slot()
								.Value(0.2f)
								[
									MakeMenuPanel()
								]

							+ SSplitter::Slot()
								.Value(0.8f)
								[
									MakeContentPanel()
								]
						]

					+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SSeparator)
								.Orientation(Orient_Horizontal)
								.Thickness(2.0f)
						]

					+ SVerticalBox::Slot()
						.AutoHeight()
						[
							MakeButtonsPanel()
						]
				]
		]);
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeMenuPanel()
{
	return SNew(SBorder)
		.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.RecessedBackground"))
		.Padding(8.0f)
		.VAlign(VAlign_Top)
		[
			SNew(SSegmentedControl<int32>)
				.Style(&FCineAssemblyToolsStyle::Get().GetWidgetStyle<FSegmentedControlStyle>("PrimarySegmentedControl"))
				.MaxSegmentsPerLine(1)
				.Value_Lambda([this]()
				{ 
					return MenuTabSwitcher->GetActiveWidgetIndex();
				})
				.OnValueChanged_Lambda([this](int32 NewValue)
				{
					MenuTabSwitcher->SetActiveWidgetIndex(NewValue);
				})

				+ SSegmentedControl<int32>::Slot(0)
				.Text(LOCTEXT("AssetTab", "Asset"))
				.Icon(FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.Shot").GetIcon())
				.HAlign(HAlign_Left)

				+ SSegmentedControl<int32>::Slot(1)
				.Text(LOCTEXT("HierarchyTab", "Hierarchy"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderClosed").GetIcon())
				.HAlign(HAlign_Left)
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeContentPanel()
{
	MenuTabSwitcher = SNew(SWidgetSwitcher)
		+ SWidgetSwitcher::Slot()
		[
			MakeAssetTabContent()
		]

		+ SWidgetSwitcher::Slot()
		[
			MakeHierarchyTabContent()
		];

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			MenuTabSwitcher.ToSharedRef()
		]

		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
				.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
				.Padding(16.0f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
						.FillWidth(0.8)
						[
							SNullWidget::NullWidget
						]

					+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 8.0f, 0.0f)
						[
							SNew(STextBlock).Text(LOCTEXT("SchemaNameField", "Schema Name"))
						]

					+ SHorizontalBox::Slot()
						.VAlign(VAlign_Center)
						.FillWidth(0.2)
						[
							SNew(SEditableTextBox)
								.Text_Lambda([this]() -> FText 
									{ 
										return FText::FromString(SchemaToConfigure->SchemaName); 
									})
								.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type InCommitType)
									{
										SchemaToConfigure->Modify();
										SchemaToConfigure->SchemaName = InText.ToString();
									})
						]
				]
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeButtonsPanel()
{
	if (Mode == ESchemaConfigMode::CreateNew)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
			.Padding(16.0f)
			.HAlign(HAlign_Right)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
					.MinWidth(118.0f)
					.MaxWidth(118.0f)
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 8.0f, 0.0f)
					[
						SNew(SButton)
							.Text(LOCTEXT("CreateAssetButton", "Create Asset"))
							.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
							.HAlign(HAlign_Center)
							.OnClicked(this, &SCineAssemblySchemaWindow::OnCreateAssetClicked)
					]

				+ SHorizontalBox::Slot()
					.MinWidth(118.0f)
					.MaxWidth(118.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SButton)
							.Text(LOCTEXT("CancelButton", "Cancel"))
							.HAlign(HAlign_Center)
							.OnClicked(this, &SCineAssemblySchemaWindow::OnCancelClicked)
					]
			];
	}

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeAssetTabContent()
{
	AssetTabSwitcher = SNew(SWidgetSwitcher)
		+ SWidgetSwitcher::Slot()
		[ MakeOverviewWidget() ]

		+ SWidgetSwitcher::Slot()
		[ MakeDetailsWidget(false) ]

		+ SWidgetSwitcher::Slot()
		[ MakeDetailsWidget(true) ];

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(8.0f)
		[
			SNew(SSegmentedControl<int32>)
				.Value(0)
				.OnValueChanged_Lambda([Switcher = AssetTabSwitcher](int32 NewValue)
					{
						Switcher->SetActiveWidgetIndex(NewValue);
					})

				+ SSegmentedControl<int32>::Slot(0)
				.Text(LOCTEXT("OverviewTab", "Overview"))
				.Icon(FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.Animation").GetIcon())

				+ SSegmentedControl<int32>::Slot(1)
				.Text(LOCTEXT("DetailsTab", "Details"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Details").GetIcon())

				+ SSegmentedControl<int32>::Slot(2)
				.Text(LOCTEXT("DataTab", "Data"))
				.Icon(FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.DataAsset").GetIcon())
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Fill)
		[
			AssetTabSwitcher.ToSharedRef()
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeOverviewWidget()
{
	return SNew(SBorder)
		.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("Borders.PanelNoBorder"))
		.Padding(16.0f)
		[
			SNew(SVerticalBox)

				// TODO: Populate this with an actual preview image sourced from the schema
				+ SVerticalBox::Slot()
				.Padding(0.0f, 0.0f, 0.0f, 16.0f)
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(420.0f)
					.HeightOverride(300.0f)
						[
							SNew(SBorder)
								.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("Borders.Background"))
								.HAlign(HAlign_Center)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock).Text(LOCTEXT("PreviewImageText", "PREVIEW IMAGE"))
								]
						]
				]
	
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 4.0f)
				[
					SNew(STextBlock)
						.AutoWrapText(true)
						.Text_Lambda([this]() -> FText
							{
								return FText::FromString(SchemaToConfigure->SchemaName);
							})
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(STextBlock)
						.Text(LOCTEXT("SchemClassName", "Cine Assembly Schema"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
						.Text_Lambda([this]() -> FText
							{
								return !SchemaToConfigure->Description.IsEmpty() ? FText::FromString(SchemaToConfigure->Description) : LOCTEXT("EmptyDescription", "No description");
							})
				]
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeDetailsWidget(bool bShowMetadata)
{
	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;

	TSharedRef<IDetailsView> DetailsView = PropertyEditor.CreateDetailView(DetailsViewArgs);

	DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateSP(this, &SCineAssemblySchemaWindow::IsPropertyVisible, bShowMetadata));

	DetailsView->SetObject(SchemaToConfigure.Get(), true);
	DetailsView->OnFinishedChangingProperties().AddSP(this, &SCineAssemblySchemaWindow::OnSchemaPropertiesChanged);

	return DetailsView;
}

bool SCineAssemblySchemaWindow::IsPropertyVisible(const FPropertyAndParent& PropertyAndParent, bool bShowMetadata)
{
	if (PropertyAndParent.Property.GetFName() == GET_MEMBER_NAME_CHECKED(UCineAssemblySchema, AssemblyMetadata))
	{
		return bShowMetadata;
	}
	else if ((PropertyAndParent.ParentProperties.Num() > 0) && (PropertyAndParent.ParentProperties[0]->GetFName() == GET_MEMBER_NAME_CHECKED(UCineAssemblySchema, AssemblyMetadata)))
	{
		return bShowMetadata;
	}
	return !bShowMetadata;
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeHierarchyTabContent()
{
	TreeView = SNew(STreeView<TSharedPtr<FSchemaTreeItem>>)
		.TreeItemsSource(&TreeItems)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow(this, &SCineAssemblySchemaWindow::OnGenerateTreeRow)
		.OnGetChildren(this, &SCineAssemblySchemaWindow::OnGetChildren)
		.OnItemsRebuilt(this, &SCineAssemblySchemaWindow::OnTreeItemsRebuilt)
		.OnContextMenuOpening(this, &SCineAssemblySchemaWindow::MakeContentTreeContextMenu)
		.OnKeyDownHandler(this, &SCineAssemblySchemaWindow::OnTreeViewKeyDown);

	ExpandTreeRecursive(RootItem);

	TSharedRef<SWidget> ContentHierarhcyWidget = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SNew(SButton)
				.ContentPadding(FMargin(2.0f))
				.OnClicked(this, &SCineAssemblySchemaWindow::OnAddFolderClicked)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(0.0f, 0.0f, 4.0f, 0.0f)
						[
							SNew(SImage)
								.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
								.ColorAndOpacity(FStyleColors::AccentGreen)
						]

					+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock).Text(LOCTEXT("AddFolderButton", "Add Folder"))
						]
		]		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SBorder)
				.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.RecessedBackground"))
				[
					TreeView.ToSharedRef()
				]
		];

	TSharedRef<SWidget> AssetListWidget = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SNew(SButton)
				.ContentPadding(FMargin(2.0f))
				.OnClicked(this, &SCineAssemblySchemaWindow::OnAddAssetClicked)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(0.0f, 0.0f, 4.0f, 0.0f)
						[
							SNew(SImage)
								.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
								.ColorAndOpacity(FStyleColors::AccentGreen)
						]

					+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock).Text(LOCTEXT("AddAssetButton", "Add Asset"))
						]
		]		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SBorder)
				.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.RecessedBackground"))
				[
					SAssignNew(AssetListView, SListView<TSharedPtr<FString>>)
						.ListItemsSource(&AssetListItems)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SCineAssemblySchemaWindow::OnGenerateAssetRow)
						.OnItemsRebuilt(this, &SCineAssemblySchemaWindow::OnAssetListRebuilt)
						.OnContextMenuOpening(this, &SCineAssemblySchemaWindow::MakeAssetListContextMenu)
						.OnMouseButtonDoubleClick(this, &SCineAssemblySchemaWindow::EnterEditMode)
						.OnKeyDownHandler(this, &SCineAssemblySchemaWindow::OnAssetListKeyDown)
				]
		];

	return SNew(SBorder)
		.Padding(16.0f)
		.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(STextBlock)
						.Text(LOCTEXT("ContentHierarchyTitle", "Content Hierarchy"))
						.Font(FCineAssemblyToolsStyle::Get().GetFontStyle("ProductionWizard.HeadingFont"))
				]

			+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 24.0f)
				[
					SNew(STextBlock)
						.AutoWrapText(true)
						.Text(LOCTEXT("AssetListInstructions", "Add new named subsequences to the list on the left, then drag and drop them to a location in the folder tree on the right. "
							"When a new Cine Assembly is created using this Schema, the subsequences will automatically be created and added as tracks to the Assembly."))
				]

			+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
						.FillWidth(0.5f)
						.Padding(0.0f, 0.0f, 16.0f, 0.0f)
						[
							AssetListWidget
						]

					+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSeparator)
								.Orientation(Orient_Vertical)
								.Thickness(2.0f)
						]

					+ SHorizontalBox::Slot()
						.FillWidth(0.5f)
						.Padding(16.0f, 0.0f, 0.0f, 0.0f)
						[
							ContentHierarhcyWidget
						]
				]
		];
}

FReply SCineAssemblySchemaWindow::OnAddAssetClicked()
{
	// Add a new empty string to the list, which will be renamed by the user
	AssetListItems.Add(MakeShared<FString>(TEXT("")));
	AssetListView->RequestListRefresh();
	return FReply::Handled();
}

FString SCineAssemblySchemaWindow::MakeUniqueFolderPath(TSharedPtr<FSchemaTreeItem> InItem)
{
	// This implementation is based on a similar utility in AssetTools for creating a unique asset name.
	const FString BaseName = InItem->Path / TEXT("NewFolder");

	// Find the index in the string of the last non-numeric character
	int32 CharIndex = BaseName.Len() - 1;
	while (CharIndex >= 0 && BaseName[CharIndex] >= TEXT('0') && BaseName[CharIndex] <= TEXT('9'))
	{
		--CharIndex;
	}

	// Trim the numeric characters off the end of the BaseName string, but remember the integer that was trimmed off to increment and append to the output
	int32 IntSuffix = 1;
	FString TrimmedBaseName = BaseName;
	if (CharIndex >= 0 && CharIndex < BaseName.Len() - 1)
	{
		TrimmedBaseName = BaseName.Left(CharIndex + 1);

		const FString TrailingInteger = BaseName.RightChop(CharIndex + 1);
		IntSuffix = FCString::Atoi(*TrailingInteger) + 1;
	}

	FString WorkingName = TrimmedBaseName;

	while (Algo::ContainsBy(InItem->ChildFolders, WorkingName, &FSchemaTreeItem::Path))
	{
		WorkingName = FString::Printf(TEXT("%s%d"), *TrimmedBaseName, IntSuffix);
		IntSuffix++;
	}

	return WorkingName;
}

FReply SCineAssemblySchemaWindow::OnAddFolderClicked()
{
	TSharedPtr<FSchemaTreeItem> NewFolder = MakeShared<FSchemaTreeItem>();
	NewFolder->Type = FSchemaTreeItem::EItemType::Folder;

	// Get the parent item for the new folder being added (this can be the root folder if no parent is currently selected)
	// The TreeView uses single selection mode, so at most one item can ever be selected by the user
	TSharedPtr<FSchemaTreeItem> SelectedTreeItem = RootItem;

	TArray<TSharedPtr<FSchemaTreeItem>> SelectedNodes = TreeView->GetSelectedItems();
	if (SelectedNodes.Num() == 1)
	{
		SelectedTreeItem = SelectedNodes[0];
	}

	const FString ParentPath = SelectedTreeItem->Path;
	NewFolder->Path = MakeUniqueFolderPath(SelectedTreeItem);
	NewFolder->Parent = SelectedTreeItem;

	SelectedTreeItem->ChildFolders.Add(NewFolder);

	// Sort the children alphabetically to maintain a good ordering with the new folder
	SelectedTreeItem->ChildFolders.Sort(UE::CineAssemblyTools::Private::SortTreeItems);

	// Save a reference to this item so that when the tree is rebuilt, we can immediately start editing its name
	MostRecentlyAddedItem = NewFolder;

	TreeView->SetItemExpansion(SelectedTreeItem, true);
	TreeView->RequestTreeRefresh();

	return FReply::Handled();
}

TSharedRef<ITableRow> SCineAssemblySchemaWindow::OnGenerateAssetRow(TSharedPtr<FString> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedRef<SSchemaAssetTableRow> Row = SNew(SSchemaAssetTableRow, OwnerTable)
		.ShowSelection(true)
		.Padding(FMargin(4.0f, 2.0f))
		.OnDragDetected(this, &SCineAssemblySchemaWindow::OnAssetRowDragDetected);

	// Store a reference to the editable textblock in the row to easily set it to edit mode for renaming
	Row->TextBlock = SNew(SInlineEditableTextBlock)
		.Text_Lambda([InItem]() 
		{ 
			return FText::FromString(*InItem.Get()); 
		})
		.OnVerifyTextChanged(this, &SCineAssemblySchemaWindow::ValidateAssetName)
		.OnTextCommitted_Lambda([this, InItem](const FText& InText, ETextCommit::Type InCommitType) 
		{ 
			*InItem = InText.ToString();
		});

	Row->SetContent(SNew(SBorder)
		.Padding(8.0f)
		.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SImage).Image(FCineAssemblyToolsStyle::Get().GetBrush("Icons.Sequencer"))
				]

			+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					Row->TextBlock.ToSharedRef()
				]

			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage).Image(FCineAssemblyToolsStyle::Get().GetBrush("Icons.DragHandle"))
				]
		]);

	return Row;
}

void SCineAssemblySchemaWindow::OnAssetListRebuilt()
{
	if (AssetListView && AssetListView->GetItems().Num() > 0)
	{
		// Only trigger edit mode on the last item in the asset list, and only if it is an empty string so that it can be renamed
		TSharedPtr<FString> LastItem = AssetListView->GetItems().Last();
		if (LastItem && LastItem->IsEmpty())
		{
			*LastItem = TEXT("NewAsset");
			EnterEditMode(LastItem);
		}
	}
}

TSharedPtr<SWidget> SCineAssemblySchemaWindow::MakeAssetListContextMenu()
{
	// The ListView uses single selection mode, so at most one item can ever be selected by the user
	TArray<TSharedPtr<FString>> SelectedItems = AssetListView->GetSelectedItems();
	if (SelectedItems.Num() == 1)
	{
		constexpr bool bCloseAfterMenuSelection = true;
		FMenuBuilder MenuBuilder(bCloseAfterMenuSelection, nullptr);

		TSharedPtr<FString>& SelectedItem = SelectedItems[0];

		MenuBuilder.AddMenuEntry(
			LOCTEXT("RenameAsset", "Rename"),
			LOCTEXT("RenameAssetToolTip", "Rename"),
			FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.AssetNaming"),
			FUIAction(FExecuteAction::CreateSP(this, &SCineAssemblySchemaWindow::EnterEditMode, SelectedItem)),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("DeleteAssetFromList", "Delete"),
			LOCTEXT("DeleteAssetFromListToolTip", "Delete"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(FExecuteAction::CreateSP(this, &SCineAssemblySchemaWindow::DeleteAssetItem, SelectedItem)),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		return MenuBuilder.MakeWidget();
	}

	return SNullWidget::NullWidget;
}

FReply SCineAssemblySchemaWindow::OnAssetListKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Delete)
	{
		// The list view uses single selection mode, so at most one item can ever be selected by the user
		TArray<TSharedPtr<FString>> SelectedItems = AssetListView->GetSelectedItems();
		if (SelectedItems.Num() == 1)
		{
			const TSharedPtr<FString>& SelectedItem = SelectedItems[0];
			DeleteAssetItem(SelectedItem);
		}
	}

	return FReply::Handled();
}

TSharedRef<ITableRow> SCineAssemblySchemaWindow::OnGenerateTreeRow(TSharedPtr<FSchemaTreeItem> TreeItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedPtr<SImage> Icon = SNew(SImage);

	if (TreeItem->Type == FSchemaTreeItem::EItemType::Folder)
	{
		Icon->SetImage(FCineAssemblyToolsStyle::Get().GetBrush("Icons.Folder"));
		Icon->SetColorAndOpacity(FAppStyle::Get().GetSlateColor("ContentBrowser.DefaultFolderColor"));
	}
	else
	{
		Icon->SetImage(FCineAssemblyToolsStyle::Get().GetBrush("Icons.Sequencer"));
		Icon->SetColorAndOpacity(FLinearColor::White);
	}

	return SNew(STableRow<TSharedPtr<FSchemaTreeItem>>, OwnerTable)
		.ShowSelection(true)
		.Padding(FMargin(8.0f, 2.0f, 8.0f, 0.0f))
		.OnCanAcceptDrop_Lambda([](const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, TSharedPtr<FSchemaTreeItem> InItem)
			{
				// Only folder items can accept drops, and only onto to th item (not above or below)
				return (InItem->Type == FSchemaTreeItem::EItemType::Folder) ? EItemDropZone::OntoItem : TOptional<EItemDropZone>();
			})
		.OnAcceptDrop(this, &SCineAssemblySchemaWindow::OnTreeRowAcceptDrop)
		.OnDragDetected(this, &SCineAssemblySchemaWindow::OnTreeRowDragDetected)
		.Content()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					Icon.ToSharedRef()
				]

			+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				[
					SAssignNew(TreeItem->NameWidget, SInlineEditableTextBlock)
						.Text_Lambda([this, TreeItem]() -> FText
							{
								return (TreeItem == RootItem) ? LOCTEXT("RootPathName", "Root Folder") : FText::FromString(FPaths::GetPathLeaf(TreeItem->Path));
							})
						.IsReadOnly_Lambda([this, TreeItem]() -> bool
							{
								return (TreeItem == RootItem);
							})
						.OnVerifyTextChanged_Lambda([this, TreeItem](const FText& InText, FText& OutErrorMessage) -> bool
							{
								if (TreeItem->Type == FSchemaTreeItem::EItemType::Folder)
								{
									return ValidateFolderName(InText, OutErrorMessage, TreeItem);
								}
								return ValidateAssetName(InText, OutErrorMessage);
							})
						.OnTextCommitted(this, &SCineAssemblySchemaWindow::OnTreeItemTextCommitted, TreeItem)
				]
		];
}

void SCineAssemblySchemaWindow::OnGetChildren(TSharedPtr<FSchemaTreeItem> TreeItem, TArray<TSharedPtr<FSchemaTreeItem>>& OutNodes)
{
	// Display all of the child assets first, followed by all of the child folders
	OutNodes.Append(TreeItem->ChildAssets);
	OutNodes.Append(TreeItem->ChildFolders);
}

void SCineAssemblySchemaWindow::OnTreeItemsRebuilt()
{
	// Upon regenerating the tree view, allow the user to immediately interact with the name widget of the newly added folder in order to rename it
	if (MostRecentlyAddedItem && MostRecentlyAddedItem->NameWidget)
	{
		FSlateApplication::Get().SetKeyboardFocus(MostRecentlyAddedItem->NameWidget.ToSharedRef());
		MostRecentlyAddedItem->NameWidget->EnterEditingMode();
		MostRecentlyAddedItem.Reset();
	}
}

TSharedPtr<SWidget> SCineAssemblySchemaWindow::MakeContentTreeContextMenu()
{
	// The TreeView uses single selection mode, so at most one item can ever be selected by the user
	TArray<TSharedPtr<FSchemaTreeItem>> SelectedNodes = TreeView->GetSelectedItems();
	if (SelectedNodes.Num() == 1)
	{
		constexpr bool bCloseAfterMenuSelection = true;
		FMenuBuilder MenuBuilder(bCloseAfterMenuSelection, nullptr);

		TSharedPtr<FSchemaTreeItem>& SelectedTreeItem = SelectedNodes[0];

		if (SelectedTreeItem->Type == FSchemaTreeItem::EItemType::Folder)
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("AddChildFolderAction", "Add Child Folder"),
				LOCTEXT("AddChildFolderTooltip", "Add Child Folder"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Plus"),
				FUIAction(FExecuteAction::CreateLambda([this]() { OnAddFolderClicked(); })),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}

		if ((SelectedTreeItem != RootItem) && (SelectedTreeItem != TopLevelAssemblyItem))
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("RenameAction", "Rename"),
				LOCTEXT("RenameActionToolTip", "Rename"),
				FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.AssetNaming"),
				FUIAction(
					FExecuteAction::CreateLambda([SelectedTreeItem]()
						{
							FSlateApplication::Get().SetKeyboardFocus(SelectedTreeItem->NameWidget.ToSharedRef());
							SelectedTreeItem->NameWidget->EnterEditingMode();
						})),
				NAME_None,
				EUserInterfaceActionType::Button
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("DeleteAction", "Delete"),
				LOCTEXT("DeleteActionToolTip", "Delete"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
				FUIAction(FExecuteAction::CreateSP(this, &SCineAssemblySchemaWindow::DeleteTreeItem, SelectedTreeItem)),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}

		return MenuBuilder.MakeWidget();
	}

	return SNullWidget::NullWidget;
}

FReply SCineAssemblySchemaWindow::OnTreeViewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Delete)
	{
		// The TreeView uses single selection mode, so at most one item can ever be selected by the user
		TArray<TSharedPtr<FSchemaTreeItem>> SelectedItems = TreeView->GetSelectedItems();
		if (SelectedItems.Num() == 1)
		{
			const TSharedPtr<FSchemaTreeItem>& SelectedItem = SelectedItems[0];
			if ((SelectedItem != RootItem) && (SelectedItem != TopLevelAssemblyItem))
			{
				DeleteTreeItem(SelectedItem);
			}
		}
	}

	return FReply::Handled();
}

void SCineAssemblySchemaWindow::InitializeContentTree()
{
	// Create the content tree root
	RootItem = MakeShared<FSchemaTreeItem>();
	RootItem->Type = FSchemaTreeItem::EItemType::Folder;
	RootItem->Path = TEXT("");

	TreeItems.Add(RootItem);

	auto AddItemsToTree = [this](TArray<FString>& ItemList, FSchemaTreeItem::EItemType ItemType)
		{
			// Sort the list so that paths are added to the tree in the proper order
			ItemList.Sort();

			for (const FString& ItemName : ItemList)
			{
				const FString ParentPath = FPaths::GetPath(ItemName);

				// Walk the tree until we find an item whose path matches the parent path. The new tree item will be created as one of its children
				TSharedPtr<FSchemaTreeItem> ParentItem = FindItemAtPathRecursive(RootItem, ParentPath);
				if (ParentItem)
				{
					TSharedPtr<FSchemaTreeItem> NewItem = MakeShared<FSchemaTreeItem>();
					NewItem->Type = ItemType;
					NewItem->Path = ItemName;
					NewItem->Parent = ParentItem;

					if (ItemType == FSchemaTreeItem::EItemType::Folder)
					{
						ParentItem->ChildFolders.Add(NewItem);
					}
					else
					{
						ParentItem->ChildAssets.Add(NewItem);
					}
				}
			}
		};

	AddItemsToTree(SchemaToConfigure->FoldersToCreate, FSchemaTreeItem::EItemType::Folder);
	AddItemsToTree(SchemaToConfigure->SubsequencesToCreate, FSchemaTreeItem::EItemType::Asset);

	// Add the top-level assembly node
	TSharedPtr<FSchemaTreeItem> ParentItem = FindItemAtPathRecursive(RootItem, SchemaToConfigure->DefaultAssemblyPath);
	if (ParentItem)
	{
		TopLevelAssemblyItem = MakeShared<FSchemaTreeItem>();
		TopLevelAssemblyItem->Type = FSchemaTreeItem::EItemType::Asset;
		TopLevelAssemblyItem->Path = TEXT("{assembly}");
		TopLevelAssemblyItem->Parent = ParentItem;

		ParentItem->ChildAssets.Add(TopLevelAssemblyItem);
	}
}

void SCineAssemblySchemaWindow::ExpandTreeRecursive(TSharedPtr<FSchemaTreeItem> TreeItem) const
{
	TreeView->SetItemExpansion(TreeItem, true);

	for (const TSharedPtr<FSchemaTreeItem>& ChildItem : TreeItem->ChildFolders)
	{
		ExpandTreeRecursive(ChildItem);
	}
}

void SCineAssemblySchemaWindow::GetFolderListRecursive(TSharedPtr<FSchemaTreeItem> TreeItem, TArray<FString>& FolderList) const
{
	for (const TSharedPtr<FSchemaTreeItem>& Child : TreeItem->ChildFolders)
	{
		FolderList.Add(Child->Path);
		GetFolderListRecursive(Child, FolderList);
	}
}

void SCineAssemblySchemaWindow::GetAssetListRecursive(TSharedPtr<FSchemaTreeItem> TreeItem, TArray<FString>& AssetPathList) const
{
	for (const TSharedPtr<FSchemaTreeItem>& Asset : TreeItem->ChildAssets)
	{
		if (Asset != TopLevelAssemblyItem)
		{
			AssetPathList.Add(Asset->Path);
		}
	}

	for (const TSharedPtr<FSchemaTreeItem>& Child : TreeItem->ChildFolders)
	{
		GetAssetListRecursive(Child, AssetPathList);
	}
}

TSharedPtr<FSchemaTreeItem> SCineAssemblySchemaWindow::FindItemAtPathRecursive(TSharedPtr<FSchemaTreeItem> TreeItem, const FString& Path) const
{
	if (TreeItem->Path.Equals(Path))
	{
		return TreeItem;
	}

	for (const TSharedPtr<FSchemaTreeItem>& Child : TreeItem->ChildFolders)
	{
		if (const TSharedPtr<FSchemaTreeItem>& ItemAtPath = FindItemAtPathRecursive(Child, Path))
		{
			return ItemAtPath;
		}
	}

	return nullptr;
}

void SCineAssemblySchemaWindow::SetChildrenPathRecursive(TSharedPtr<FSchemaTreeItem> TreeItem, const FString& NewPath)
{
	for (TSharedPtr<FSchemaTreeItem>& Asset : TreeItem->ChildAssets)
	{
		const FString OldAssetName = FPaths::GetPathLeaf(Asset->Path);

		const FString NewAssetPath = NewPath / OldAssetName;
		Asset->Path = NewAssetPath;
	}

	for (TSharedPtr<FSchemaTreeItem>& Child : TreeItem->ChildFolders)
	{
		const FString OldChildFolderName = FPaths::GetPathLeaf(Child->Path);

		const FString NewChildPath = NewPath / OldChildFolderName;
		Child->Path = NewChildPath;

		SetChildrenPathRecursive(Child, NewChildPath);
	}
}

void SCineAssemblySchemaWindow::EnterEditMode(TSharedPtr<FString> ItemToRename)
{
	// Get the row for the input item and put its textblock in edit mode so the user can rename the item
	if (TSharedPtr<SSchemaAssetTableRow> Widget = StaticCastSharedPtr<SSchemaAssetTableRow>(AssetListView->WidgetFromItem(ItemToRename)))
	{
		if (Widget->TextBlock)
		{
			FSlateApplication::Get().SetKeyboardFocus(Widget->TextBlock.ToSharedRef());
			Widget->TextBlock->EnterEditingMode();
		}
	}
}

void SCineAssemblySchemaWindow::OnTreeItemTextCommitted(const FText& InText, ETextCommit::Type InCommitType, TSharedPtr<FSchemaTreeItem> TreeItem)
{
	// Early-out if the name has not actually changed
	const FString OldPath = TreeItem->Path;
	const FString OldName = FPaths::GetPathLeaf(OldPath);
	if (OldName.Equals(InText.ToString()))
	{
		return;
	}

	const FString NewPath = FPaths::GetPath(OldPath) / InText.ToString();
	TreeItem->Path = NewPath;

	if (TreeItem->Type == FSchemaTreeItem::EItemType::Folder)
	{
		// If this is a folder item, update the path of all of its children (recursively)
		SetChildrenPathRecursive(TreeItem, NewPath);

		TreeItem->Parent->ChildFolders.Sort(UE::CineAssemblyTools::Private::SortTreeItems);
	}
	else
	{
		TreeItem->Parent->ChildAssets.Sort(UE::CineAssemblyTools::Private::SortTreeItems);
	}

	TreeView->RequestTreeRefresh();
}

bool SCineAssemblySchemaWindow::ValidateAssetName(const FText& InText, FText& OutErrorMessage) const
{
	// An empty name is invalid
	if (InText.IsEmpty())
	{
		OutErrorMessage = LOCTEXT("EmptyAssetNameErrorMessage", "Please provide a name for the asset");
		return false;
	}

	// Ensure that the name does not contain any characters that would be invalid for an asset name
	// This matches the validation that would happen if the user was renaming an asset in the content browser
	FString InvalidCharacters = INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS;

	// These characters are actually valid, because we want to support naming tokens
	InvalidCharacters = InvalidCharacters.Replace(TEXT("{}"), TEXT(""));
	InvalidCharacters = InvalidCharacters.Replace(TEXT(":"), TEXT(""));

	return FName::IsValidXName(InText.ToString(), InvalidCharacters, &OutErrorMessage);
}

bool SCineAssemblySchemaWindow::ValidateFolderName(const FText& InText, FText& OutErrorMessage, TSharedPtr<FSchemaTreeItem> TreeItem) const
{
	// Check for empty text string
	if (InText.IsEmpty())
	{
		OutErrorMessage = LOCTEXT("EmptyFolderNameErrorMessage", "Please provide a name for this folder");
		return false;
	}

	// These characters are actually valid, because we want to support naming tokens
	const FString FolderNameWithoutTokenChars = InText.ToString().Replace(TEXT(":"), TEXT(""));

	// Check for invalid characters
	if (!AssetViewUtils::IsValidFolderName(FolderNameWithoutTokenChars, OutErrorMessage))
	{
		return false;
	}

	// Check for duplicate folder names
	const FString ParentPath = FPaths::GetPath(TreeItem->Path);
	TSharedPtr<FSchemaTreeItem> FoundItem = FindItemAtPathRecursive(RootItem, ParentPath / InText.ToString());

	if (FoundItem && FoundItem != TreeItem)
	{
		OutErrorMessage = LOCTEXT("DuplicateNameErrorMessage", "A folder already exists at this location with this name");
		return false;
	}

	return true;
}

void SCineAssemblySchemaWindow::DeleteAssetItem(TSharedPtr<FString> InItem)
{
	const int32 IndexToRemove = AssetListItems.IndexOfByKey(InItem);
	if (AssetListItems.IsValidIndex(IndexToRemove))
	{
		AssetListItems.RemoveAt(IndexToRemove);
	}
	AssetListView->RequestListRefresh();
}

void SCineAssemblySchemaWindow::DeleteTreeItem(TSharedPtr<FSchemaTreeItem> TreeItem)
{
	if (TreeItem->Type == FSchemaTreeItem::EItemType::Folder)
	{
		if (ContainsRecursive(TreeItem, TopLevelAssemblyItem))
		{
			TreeItem->Parent->ChildAssets.Add(TopLevelAssemblyItem);
		}

		TreeItem->Parent->ChildFolders.Remove(TreeItem);
	}
	else
	{
		TreeItem->Parent->ChildAssets.Remove(TreeItem);
	}
	TreeView->RequestTreeRefresh();
}

bool SCineAssemblySchemaWindow::ContainsRecursive(TSharedPtr<FSchemaTreeItem> InParent, TSharedPtr<FSchemaTreeItem> InItem)
{
	if (InParent->ChildAssets.Contains(InItem))
	{
		return true;
	}

	bool bFoundRecursively = false;
	for (TSharedPtr<FSchemaTreeItem> ChildFolder : InParent->ChildFolders)
	{
		bFoundRecursively |= ContainsRecursive(ChildFolder, InItem);
	}

	return bFoundRecursively;
}

void SCineAssemblySchemaWindow::OnSchemaPropertiesChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UCineAssemblySchema, SchemaName))
	{
		if (Mode == ESchemaConfigMode::Edit)
		{
			bPendingRename = true;
		}
	}
}

FReply SCineAssemblySchemaWindow::OnCreateAssetClicked()
{
	UCineAssemblySchemaFactory::CreateConfiguredSchema(SchemaToConfigure.Get(), CreateAssetPath);

	RequestDestroyWindow();
	return FReply::Handled();
}

FReply SCineAssemblySchemaWindow::OnCancelClicked()
{
	RequestDestroyWindow();
	return FReply::Handled();
}

void SCineAssemblySchemaWindow::OnSchemaWindowClosed(const TSharedRef<SWindow>& InWindow)
{
	if (bPendingRename)
	{
		SchemaToConfigure->RenameAsset();
	}

	// Add each metadata key to the list of supported naming tokens
	UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	UCineAssemblyNamingTokens* CineAssemblyNamingTokens = Cast<UCineAssemblyNamingTokens>(NamingTokensSubsystem->GetNamingTokens(UCineAssemblyNamingTokens::TokenNamespace));

	for (const FAssemblyMetadataDesc& MetadataDesc : SchemaToConfigure->AssemblyMetadata)
	{
		CineAssemblyNamingTokens->AddMetadataToken(MetadataDesc.Key);
	}

	// Set the path of the top-level assembly
	SchemaToConfigure->DefaultAssemblyPath = TopLevelAssemblyItem->Parent->Path;

	// Update the schema's folder list
	const TArray<FString> CachedFolderList = SchemaToConfigure->FoldersToCreate;

	TArray<FString> FolderList;
	GetFolderListRecursive(RootItem, FolderList);

	if (FolderList != CachedFolderList)
	{
		SchemaToConfigure->Modify();
		SchemaToConfigure->FoldersToCreate = FolderList;
	}

	// Update the schema's asset list
	const TArray<FString> CachedAssetList = SchemaToConfigure->SubsequencesToCreate;

	TArray<FString> AssetList;
	GetAssetListRecursive(RootItem, AssetList);

	if (AssetList != CachedAssetList)
	{
		SchemaToConfigure->Modify();
		SchemaToConfigure->SubsequencesToCreate = AssetList;
	}

	// Save the UI config settings for whether to display engine/plugin content
	UContentBrowserSettings* ContentBrowserSettings = GetMutableDefault<UContentBrowserSettings>();

	const bool bShowEngineContent = ContentBrowserSettings->GetDisplayEngineFolder();
	const bool bShowPluginContent = ContentBrowserSettings->GetDisplayPluginFolders();

	GConfig->SetBool(TEXT("NewCineAssemblySchemaUI"), TEXT("bShowEngineContent"), bShowEngineContent, GEditorPerProjectIni);
	GConfig->SetBool(TEXT("NewCineAssemblySchemaUI"), TEXT("bShowPluginContent"), bShowPluginContent, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);

	ContentBrowserSettings->SetDisplayEngineFolder(bShowEngineContentCached);
	ContentBrowserSettings->SetDisplayPluginFolders(bShowPluginContentCached);
}

FReply SCineAssemblySchemaWindow::OnAssetRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		// The ListView uses single selection mode, so at most one item can ever be selected by the user
		TArray<TSharedPtr<FString>> SelectedItems = AssetListView->GetSelectedItems();
		if (SelectedItems.Num() == 1)
		{
			const TSharedPtr<FString>& SelectedItem = SelectedItems[0];
			TSharedRef<FSchemaAssetDragDrop> Operation = FSchemaAssetDragDrop::New(*SelectedItem);

			Operation->OnDropNotHandled.BindLambda([this](const FString& AssetName)
				{
					// If the asset item is not dropped in a valid place, restore it to the asset list
					AssetListItems.Add(MakeShared<FString>(AssetName));
					AssetListView->RequestListRefresh();
				});

			// Remove this item from the asset list while it is being dragged
			AssetListItems.Remove(SelectedItems[0]);
			AssetListView->RequestListRefresh();

			return FReply::Handled().BeginDragDrop(Operation);
		}
	}

	return FReply::Unhandled();
}

FReply SCineAssemblySchemaWindow::OnTreeRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		TArray<TSharedPtr<FSchemaTreeItem>> SelectedTreeItems = TreeView->GetSelectedItems();
		if (SelectedTreeItems.Num() == 1)
		{
			TSharedPtr<FSchemaTreeItem> SelectedTreeItem = SelectedTreeItems[0];
		
			if (SelectedTreeItem == RootItem)
			{
				return FReply::Handled();
			}
			
			TSharedRef<FSchemaAssetDragDrop> Operation = FSchemaAssetDragDrop::New(FPaths::GetPathLeaf(SelectedTreeItem->Path));
			Operation->SourceTreeItem = SelectedTreeItem;

			if (SelectedTreeItem->Type == FSchemaTreeItem::EItemType::Asset)
			{
				Operation->OnDropNotHandled.BindLambda([this, SelectedTreeItem](const FString& AssetName)
					{
						// If the tree item is not dropped in a valid place, restore it to its original place in the tree
						SelectedTreeItem->Parent->ChildAssets.Add(SelectedTreeItem);
						TreeView->RequestTreeRefresh();
					});

				// Remove this item from the tree while it is being dragged
				SelectedTreeItem->Parent->ChildAssets.Remove(SelectedTreeItem);
			}
			else
			{
				Operation->OnDropNotHandled.BindLambda([this, SelectedTreeItem](const FString& AssetName)
					{
						// If the tree item is not dropped in a valid place, restore it to its original place in the tree
						SelectedTreeItem->Parent->ChildFolders.Add(SelectedTreeItem);
						TreeView->RequestTreeRefresh();
					});

				// Remove this item from the tree while it is being dragged
				SelectedTreeItem->Parent->ChildFolders.Remove(SelectedTreeItem);
			}

			TreeView->RequestTreeRefresh();
			return FReply::Handled().BeginDragDrop(Operation);
		}
	}

	return FReply::Unhandled();
}

FReply SCineAssemblySchemaWindow::OnTreeRowAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, TSharedPtr<FSchemaTreeItem> InItem)
{
	TSharedPtr<FSchemaAssetDragDrop> Operation = InDragDropEvent.GetOperationAs<FSchemaAssetDragDrop>();
	if (Operation.IsValid())
	{
		TSharedPtr<FSchemaTreeItem> NewItem;
		if (Operation->SourceTreeItem)
		{
			NewItem = Operation->SourceTreeItem;
		}
		else
		{
			// This must be a new item from the asset list, so we need to make a new tree item for it
			NewItem = MakeShared<FSchemaTreeItem>();
			NewItem->Type = FSchemaTreeItem::EItemType::Asset;
		}

		// If an item with the same name already exists in the drop location, do not handle the drop (the dragged item will be reset to its original location)
		if (NewItem->Type == FSchemaTreeItem::EItemType::Asset)
		{
			if (Algo::ContainsBy(InItem->ChildAssets, InItem->Path / Operation->ItemName, &FSchemaTreeItem::Path))
			{
				return FReply::Unhandled();
			}
		}
		else if (NewItem->Type == FSchemaTreeItem::EItemType::Folder)
		{
			if (Algo::ContainsBy(InItem->ChildFolders, InItem->Path / Operation->ItemName, &FSchemaTreeItem::Path))
			{
				return FReply::Unhandled();
			}
		}

		const FString ParentPath = InItem->Path;
		NewItem->Path = ParentPath / Operation->ItemName;

		NewItem->Parent = InItem;

		if (NewItem->Type == FSchemaTreeItem::EItemType::Asset)
		{
			InItem->ChildAssets.Add(NewItem);
			InItem->ChildAssets.Sort(UE::CineAssemblyTools::Private::SortTreeItems);
		}
		else
		{
			InItem->ChildFolders.Add(NewItem);

			SetChildrenPathRecursive(NewItem, NewItem->Path);
			InItem->ChildFolders.Sort(UE::CineAssemblyTools::Private::SortTreeItems);
		}

		TreeView->SetItemExpansion(InItem, true);
		TreeView->RequestTreeRefresh();
	}

	return FReply::Handled();
}

TSharedRef<FSchemaAssetDragDrop> FSchemaAssetDragDrop::New(const FString& InName)
{
	TSharedRef<FSchemaAssetDragDrop> DragDropOp = MakeShared<FSchemaAssetDragDrop>();
	DragDropOp->ItemName = InName;
	DragDropOp->MouseCursor = EMouseCursor::GrabHandClosed;
	DragDropOp->Construct();

	return DragDropOp;
}

TSharedPtr<SWidget> FSchemaAssetDragDrop::GetDefaultDecorator() const
{
	return SNew(SBorder)
		.Padding(8.0f)
		.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SImage).Image(FCineAssemblyToolsStyle::Get().GetBrush("Icons.Sequencer"))
				]

			+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(ItemName))
				]
		];
}

void FSchemaAssetDragDrop::OnDragged(const class FDragDropEvent& DragDropEvent)
{
	if (CursorDecoratorWindow.IsValid())
	{
		CursorDecoratorWindow->MoveWindowTo(DragDropEvent.GetScreenSpacePosition() - (CursorDecoratorWindow->GetSizeInScreen() * FVector2f(0.0f, 0.5f)));
	}
}

void FSchemaAssetDragDrop::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	if (!bDropWasHandled)
	{
		OnDropNotHandled.ExecuteIfBound(ItemName);
	}
}

#undef LOCTEXT_NAMESPACE
