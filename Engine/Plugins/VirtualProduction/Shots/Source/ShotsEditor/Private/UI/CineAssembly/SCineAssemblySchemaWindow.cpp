// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCineAssemblySchemaWindow.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ShotsEditorStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCineAssemblySchemaWindow"

void SCineAssemblySchemaWindow::Construct(const FArguments& InArgs, UCineAssemblySchema* InSchema, ESchemaConfigMode InConfigMode)
{
	SchemaToConfigure = InSchema;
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

	GetOnWindowClosedEvent().AddSP(this, &SCineAssemblySchemaWindow::OnSchemaWindowClosed);

	// Initialize the asset list with the current list saved in the schema
	for (const FString& Subsequence : SchemaToConfigure->Subsequences)
	{
		AssetList.Add(MakeShared<FString>(Subsequence));
	}

	SWindow::Construct(SWindow::FArguments()
		.Title(WindowTitle)
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(DefaultWindowSize)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			SNew(SBorder)
				.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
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
		.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.RecessedBackground"))
		.Padding(8.0f)
		.VAlign(VAlign_Top)
		[
			SNew(SSegmentedControl<int32>)
				.Style(&FShotsEditorStyle::Get().GetWidgetStyle<FSegmentedControlStyle>("PrimarySegmentedControl"))
				.MaxSegmentsPerLine(1)
				.Value_Lambda([this]()
				{ 
					return TabSwitcher->GetActiveWidgetIndex(); 
				})
				.OnValueChanged_Lambda([this](int32 NewValue)
				{
					TabSwitcher->SetActiveWidgetIndex(NewValue);
				})

				+ SSegmentedControl<int32>::Slot(0)
				.Text(LOCTEXT("AssetTab", "Asset"))
				.Icon(FSlateIcon(FShotsEditorStyle::StyleName, "Icons.Shot").GetIcon())
				.HAlign(HAlign_Left)

				+ SSegmentedControl<int32>::Slot(1)
				.Text(LOCTEXT("TimelineTab", "Timeline Template"))
				.Icon(FSlateIcon(FShotsEditorStyle::StyleName, "Icons.Sequencer").GetIcon())
				.HAlign(HAlign_Left)

				+ SSegmentedControl<int32>::Slot(2)
				.Text(LOCTEXT("HierarchyTab", "Hierarchy"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderClosed").GetIcon())
				.HAlign(HAlign_Left)
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeContentPanel()
{
	// TODO: Remove this when all of the tab content has been implemented
	auto BuildStubWidget = [](const FString& StubText) -> TSharedRef<SWidget>
		{
			return SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(StubText))
				];
		};

	TabSwitcher = SNew(SWidgetSwitcher)
		+ SWidgetSwitcher::Slot()
		[
			MakeAssetTabContent()
		]

		+ SWidgetSwitcher::Slot()
		[
			BuildStubWidget("TIMELINE TAB CONTENT")
		]

		+ SWidgetSwitcher::Slot()
		[
			MakeHierarchyTabContent()
		];

	return TabSwitcher.ToSharedRef();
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
	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;

	TSharedRef<IDetailsView> DetailsView = PropertyEditor.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(SchemaToConfigure, true);

	DetailsView->OnFinishedChangingProperties().AddSP(this, &SCineAssemblySchemaWindow::OnSchemaPropertiesChanged);

	return DetailsView;
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeHierarchyTabContent()
{
	TSharedRef<SWidget> ContentHierarhcyWidget = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
				.Text(LOCTEXT("ContentHierarchyTitle", "Content Hierarchy"))
				.Font(FShotsEditorStyle::Get().GetFontStyle("ProductionWizard.HeadingFont"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SNew(STextBlock)
				.AutoWrapText(true)
				.Text(LOCTEXT("ContentHierarchyText1", "Create a content hierarchy for your shot type. "
					"This hierarchy will be automatically created when creating shots from this shot type."))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 16.0f)
		[
			SNew(STextBlock)
				.AutoWrapText(true)
				.Text(LOCTEXT("ContentHierarchyText2", "Assets being created or imported with this shot can be found to the right. "
					"Any assets being created based on your timeline template must be assigned a save location before this shot type can be created."))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			// TODO: Implement this add button to build out an actual tree view to drag assets from the asset list onto
			SNew(SButton)
				.ContentPadding(FMargin(2.0f))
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
							SNew(STextBlock).Text(LOCTEXT("AddFolderButton", "Add"))
						]
		]		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			// TODO: Implement the tree view widget here for the folder hierarchy
			SNew(SBorder)
				.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.RecessedBackground"))
		];

	TSharedRef<SWidget> AssetListWidget = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 16.0f)
		[
			SNew(STextBlock)
				.AutoWrapText(true)
				.Text(LOCTEXT("AssetListInstructions", "The following assets will be created based on your Timeline Template. "
				"Drag and drop them to a location in the hierarchy to determine where they should be saved when a new shot is created from this shot type"))
		]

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
							SNew(STextBlock).Text(LOCTEXT("AddAssetButton", "Add"))
						]
		]		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SBorder)
				.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.RecessedBackground"))
				[
					SAssignNew(AssetListView, SListView<TSharedPtr<FString>>)
						.ListItemsSource(&AssetList)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SCineAssemblySchemaWindow::OnGenerateAssetRow)
						.OnItemsRebuilt(this, &SCineAssemblySchemaWindow::OnAssetListRebuilt)
						.OnContextMenuOpening(this, &SCineAssemblySchemaWindow::MakeAssetListContextMenu)
						.OnMouseButtonDoubleClick(this, &SCineAssemblySchemaWindow::StartRename)
				]
		];

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(0.5f)
		.Padding(16.0f)
		[
			ContentHierarhcyWidget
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
		.Padding(16.0f)
		[
			AssetListWidget
		];
}

FReply SCineAssemblySchemaWindow::OnAddAssetClicked()
{
	// Add a new empty string to the list, which will be renamed by the user
	AssetList.Add(MakeShared<FString>(TEXT("")));
	AssetListView->RequestListRefresh();
	return FReply::Handled();
}

TSharedRef<ITableRow> SCineAssemblySchemaWindow::OnGenerateAssetRow(TSharedPtr<FString> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedRef<SSchemaAssetTableRow> Row = SNew(SSchemaAssetTableRow, OwnerTable)
		.ShowSelection(true)
		.Padding(FMargin(4.0f, 2.0f));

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
		.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SImage).Image(FShotsEditorStyle::Get().GetBrush("Icons.Sequencer"))
				]

			+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					Row->TextBlock.ToSharedRef()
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
		if (LastItem->IsEmpty())
		{
			*LastItem = TEXT("NewAsset");
			StartRename(LastItem);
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
			FSlateIcon(FShotsEditorStyle::StyleName, "Icons.AssetNaming"),
			FUIAction(FExecuteAction::CreateLambda([this, SelectedItem]()
				{
					StartRename(SelectedItem);
				})
			),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("DeleteAssetFromList", "Delete"),
			LOCTEXT("DeleteAssetFromListToolTip", "Delete"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(FExecuteAction::CreateLambda([this, SelectedItem]()
				{
					const int32 IndexToRemove = AssetList.IndexOfByKey(SelectedItem);
					if (AssetList.IsValidIndex(IndexToRemove))
					{
						AssetList.RemoveAt(IndexToRemove);
					}
					AssetListView->RequestListRefresh();
				})
			),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		return MenuBuilder.MakeWidget();
	}

	return SNullWidget::NullWidget;
}

void SCineAssemblySchemaWindow::StartRename(TSharedPtr<FString> ItemToRename)
{
	// Get the row for the input item and put its textblock in edit mode so the user can rename the item
	TSharedPtr<SSchemaAssetTableRow> Widget = StaticCastSharedPtr<SSchemaAssetTableRow>(AssetListView->WidgetFromItem(ItemToRename));

	FSlateApplication::Get().SetKeyboardFocus(Widget->TextBlock.ToSharedRef());
	Widget->TextBlock->EnterEditingMode();
}

bool SCineAssemblySchemaWindow::ValidateAssetName(const FText& InText, FText& OutErrorMessage)
{
	// An empty name is invalid
	if (InText.IsEmpty())
	{
		OutErrorMessage = LOCTEXT("EmptyNameErrorMessage", "Please provide a name for the asset");
		return false;
	}

	// Ensure that the name does not contain any characters that would be invalid for an asset name
	// This matches the validation that would happen if the user was renaming an asset in the content browser
	return FName::IsValidXName(InText.ToString(), INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS, &OutErrorMessage);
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
	bShouldCreateNewAsset = true;
	RequestDestroyWindow();
	return FReply::Handled();
}

FReply SCineAssemblySchemaWindow::OnCancelClicked()
{
	bShouldCreateNewAsset = false;
	RequestDestroyWindow();
	return FReply::Handled();
}

void SCineAssemblySchemaWindow::OnSchemaWindowClosed(const TSharedRef<SWindow>& InWindow)
{
	if (bPendingRename)
	{
		SchemaToConfigure->RenameAsset();
	}

	// Reset the schema's subsequence list to the current state of the asset list
	SchemaToConfigure->Subsequences.Empty();
	for (const TSharedPtr<FString>& AssetItem : AssetList)
	{
		SchemaToConfigure->Subsequences.Add(*AssetItem);
	}
}

#undef LOCTEXT_NAMESPACE
