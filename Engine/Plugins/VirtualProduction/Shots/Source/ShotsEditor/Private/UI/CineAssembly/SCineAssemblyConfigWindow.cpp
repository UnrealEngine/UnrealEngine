// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCineAssemblyConfigWindow.h"

#include "CineAssemblyNamingTokens.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "IContentBrowserSingleton.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "NamingTokensEngineSubsystem.h"
#include "PropertyEditorModule.h"
#include "ShotsEditorStyle.h"
#include "STemplateStringEditableTextBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCineAssemblyConfigWindow"

void SCineAssemblyConfigWindow::Construct(const FArguments& InArgs, UCineAssembly* InCineAssembly, ECineAssemblyConfigMode InConfigMode)
{
	CineAssemblyToConfigure = InCineAssembly;
	Mode = InConfigMode;

	// When creating a new CineAssembly, initialize its Level to the currently open level
	if (Mode == ECineAssemblyConfigMode::CreateNew)
	{
		UWorld* CurrentWorld = GEditor->GetEditorWorldContext().World();
		CineAssemblyToConfigure->Level = FSoftObjectPath(CurrentWorld);
	}

	const FVector2D DefaultWindowSize = FVector2D(1400, 750);

	GetOnWindowClosedEvent().AddSP(this, &SCineAssemblyConfigWindow::OnWindowClosed);

	// Set the assembly being configured as the default assembly to use when evaluating naming tokens to avoid passing a context object every time we evaluate
	UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	UCineAssemblyNamingTokens* CineAssemblyNamingTokens = Cast<UCineAssemblyNamingTokens>(NamingTokensSubsystem->GetNamingTokens(UCineAssemblyNamingTokens::TokenNamespace));
	CineAssemblyNamingTokens->SetDefaultCineAssembly(CineAssemblyToConfigure);

	FText WindowTitle;
	if (Mode == ECineAssemblyConfigMode::CreateNew)
	{
		WindowTitle = LOCTEXT("WindowTitleCreateNew", "Create Cine Assembly");
	}
	else if (Mode == ECineAssemblyConfigMode::Edit)
	{
		WindowTitle = LOCTEXT("WindowTitleEdit", "Edit Cine Assembly");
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
								.Value(0.7f)
								[
									MakeCineTemplatePanel()
								]

								+ SSplitter::Slot()
								.Value(0.3f)
								[
									MakeInfoPanel()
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

void SCineAssemblyConfigWindow::OnWindowClosed(const TSharedRef<SWindow>& InWindow)
{
	// Set the assembly being configured as the default assembly to use when evaluating naming tokens to avoid passing a context object every time we evaluate
	UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	UCineAssemblyNamingTokens* CineAssemblyNamingTokens = Cast<UCineAssemblyNamingTokens>(NamingTokensSubsystem->GetNamingTokens(UCineAssemblyNamingTokens::TokenNamespace));
	CineAssemblyNamingTokens->SetDefaultCineAssembly(nullptr);
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeCineTemplatePanel()
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

	// The asset picker will only display Cine Assembly Schema assets
	FAssetPickerConfig Config;
	Config.Filter.ClassPaths.Add(UCineAssemblySchema::StaticClass()->GetClassPathName());
	Config.SelectionMode = ESelectionMode::Single;
	Config.InitialAssetViewType = EAssetViewType::Tile;
	Config.bFocusSearchBoxWhenOpened = false;
	Config.bShowBottomToolbar = false;
	Config.bAllowDragging = false;
	Config.bAllowRename = false;
	Config.bCanShowClasses = false;
	Config.bCanShowFolders = false;
	Config.bForceShowEngineContent = true;
	Config.bForceShowPluginContent = true;
	Config.bAddFilterUI = false;
	Config.bShowPathInColumnView = true;
	Config.OnAssetSelected = FOnAssetSelected::CreateSP(this, &SCineAssemblyConfigWindow::OnSchemaSelected);

	const FName NoSchemaName = "No Schema";
	FAssetData NoSchemaAssetData = FAssetData("/", "", NoSchemaName, FTopLevelAssetPath(""));

	// Add a fake asset to the list (so that it appears as a tile in the asset picker) that represents a selection of no schema
	Config.OnGetCustomSourceAssets = FOnGetCustomSourceAssets::CreateLambda([NoSchemaAssetData](const FARFilter& Filter, TArray<FAssetData>& OutAssets)
		{
			OutAssets.Add(NoSchemaAssetData);
		});

	Config.InitialAssetSelection = NoSchemaAssetData;

	// The fake NoSchema asset should not display the normal asset tooltip, just a plain text-based tooltip describing what it is
	Config.OnIsAssetValidForCustomToolTip = FOnIsAssetValidForCustomToolTip::CreateLambda([NoSchemaAssetData](FAssetData& AssetData)
		{
			return (AssetData == NoSchemaAssetData) ? true : false;
		});

	Config.OnGetCustomAssetToolTip = FOnGetCustomAssetToolTip::CreateLambda([](FAssetData& AssetData) -> TSharedRef<SToolTip>
		{
			return SNew(SToolTip).Text(LOCTEXT("NoSchemaToolTip", "Create a new assembly with no schema"));
		});

	return SNew(SBorder)
		.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
		.Padding(16.0f)
		[
			ContentBrowserModule.Get().CreateAssetPicker(Config)
		];
}

void SCineAssemblyConfigWindow::OnSchemaSelected(const FAssetData& AssetData)
{
	if (UCineAssemblySchema* CineAssemblySchema = Cast<UCineAssemblySchema>(AssetData.GetAsset()))
	{
		SelectedSchema = CineAssemblySchema;
		CineAssemblyToConfigure->AssemblyName.Template = SelectedSchema->DefaultAssemblyName;
	}
	else
	{
		SelectedSchema = nullptr;
		CineAssemblyToConfigure->AssemblyName.Template = TEXT("");
	}

	CineAssemblyToConfigure->ChangeSchema(SelectedSchema);

	// The details view needs to be redrawn to show the new metadata fields from the selected schema
	DetailsView->ForceRefresh();
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeInfoPanel()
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
			[ MakeOverviewWidget() ]

		+ SWidgetSwitcher::Slot()
			[ MakeDetailsWidget() ]

		+ SWidgetSwitcher::Slot()
			[ BuildStubWidget("HIERARCHY TAB CONTENT") ]

		+ SWidgetSwitcher::Slot()
			[ MakeNotesWidget() ];

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSegmentedControl<int32>)
				.Value(0)
				.OnValueChanged_Lambda([Switcher = TabSwitcher](int32 NewValue)
				{
					Switcher->SetActiveWidgetIndex(NewValue);
				})

				+ SSegmentedControl<int32>::Slot(0)
				.Text(LOCTEXT("OverviewTab", "Overview"))
				.Icon(FSlateIcon(FShotsEditorStyle::StyleName, "Icons.Animation").GetIcon())

				+ SSegmentedControl<int32>::Slot(1)
				.Text(LOCTEXT("DetailsTab", "Details"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Details").GetIcon())

				+ SSegmentedControl<int32>::Slot(2)
				.Text(LOCTEXT("HierarchyTab", "Hierarchy"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderClosed").GetIcon())

				+ SSegmentedControl<int32>::Slot(3)
				.Text(LOCTEXT("NotesTab", "Notes"))
				.Icon(FSlateIcon(FShotsEditorStyle::StyleName, "Icons.Notes").GetIcon())
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.HAlign(HAlign_Fill)
		[
			TabSwitcher.ToSharedRef()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
			.Padding(16.0f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 8.0f, 0.0f)
						[
							SNew(STextBlock).Text(LOCTEXT("AssemblyNameField", "Assembly Name"))
						]

					+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(STemplateStringEditableTextBox)
								.Text_Lambda([this]() -> FText 
									{
										return FText::FromString(CineAssemblyToConfigure->AssemblyName.Template);
									})
								.ResolvedText_Lambda([this]() 
									{ 
										EvaluateTokenString(CineAssemblyToConfigure->AssemblyName);
										return CineAssemblyToConfigure->AssemblyName.Resolved;
									})
								.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type InCommitType)
									{
										CineAssemblyToConfigure->Modify();
										CineAssemblyToConfigure->AssemblyName.Template = InText.ToString();
									})
						]
				]
		];
}

void SCineAssemblyConfigWindow::EvaluateTokenString(FTemplateString& StringToEvaluate)
{
	FDateTime CurrentTime = FDateTime::Now();
	if ((CurrentTime - LastTokenUpdateTime).GetSeconds() >= 1.0f)
	{
		UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
		FNamingTokenResultData Result = NamingTokensSubsystem->EvaluateTokenString(CineAssemblyToConfigure->AssemblyName.Template, FNamingTokenFilterArgs({ UCineAssemblyNamingTokens::TokenNamespace }));

		CineAssemblyToConfigure->AssemblyName.Resolved = Result.EvaluatedText;
		LastTokenUpdateTime = CurrentTime;
	}
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeOverviewWidget()
{
	return SNew(SBorder)
		.BorderImage(FShotsEditorStyle::Get().GetBrush("ProductionWizard.PanelBackground"))
		.Padding(16.0f)
		[
			SNew(SVerticalBox)

			// TODO: Populate this with an actual preview image sourced from the schema
			+ SVerticalBox::Slot()
				.Padding(0.0f, 0.0f, 0.0f, 16.0f)
				.MinHeight(300.0f)
				.MaxHeight(300.0f)
				[
					SNew(SBorder)
						.BorderImage(FShotsEditorStyle::Get().GetBrush("Borders.Background"))
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(LOCTEXT("PreviewImageText", "PREVIEW IMAGE"))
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
							const FText NoSchemaText = LOCTEXT("SchemaInstructions", "Choose a schema to use as the base for configuring your Cine Assembly, or proceed with no schema.");
							return SelectedSchema ? FText::FromString(SelectedSchema->SchemaName) : NoSchemaText;
						})
				]

			+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(STextBlock)
						.Text(LOCTEXT("SchemClassName", "Cine Assembly Schema"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Visibility_Lambda([this]() -> EVisibility 
						{
							return SelectedSchema ? EVisibility::Visible : EVisibility::Collapsed;
						})
				]

			+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
						.Text_Lambda([this]() -> FText
						{
							if (SelectedSchema)
							{
								return !SelectedSchema->Description.IsEmpty() ? FText::FromString(SelectedSchema->Description) : LOCTEXT("EmptyDescription", "No description");
							}
							return FText::GetEmpty();
						})
						.Visibility_Lambda([this]() -> EVisibility
						{
							return SelectedSchema ? EVisibility::Visible : EVisibility::Collapsed;
						})

				]
		];
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeDetailsWidget()
{
	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;

	DetailsView = PropertyEditor.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(CineAssemblyToConfigure, true);

	return DetailsView.ToSharedRef();
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeNotesWidget()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.Padding(16.0f)
		.AutoHeight()
		[
			SNew(STextBlock)
				.Text(LOCTEXT("NoteInstructions", "The following notes will be stored on the shot. This can also be edited later."))
				.AutoWrapText(true)
		]

		+ SVerticalBox::Slot()
		[
			SNew(SBorder)
				.BorderImage(FShotsEditorStyle::Get().GetBrush("Borders.Background"))
				.Padding(16.0f)
				[
					SNew(SMultiLineEditableText)
						.HintText(LOCTEXT("NoteHintText", "What initial notes do you have about this shot?\nYou can always add more later."))
						.Text_Lambda([this]()
						{ 
							return FText::FromString(CineAssemblyToConfigure->AssemblyNote); 
						})
						.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type InCommitType)
						{
							CineAssemblyToConfigure->Modify();
							CineAssemblyToConfigure->AssemblyNote = InText.ToString();
						})
				]
		];
}

TSharedRef<SWidget> SCineAssemblyConfigWindow::MakeButtonsPanel()
{
	if (Mode == ECineAssemblyConfigMode::CreateNew)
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
							.OnClicked(this, &SCineAssemblyConfigWindow::OnCreateAssetClicked)
					]

				+ SHorizontalBox::Slot()
					.MinWidth(118.0f)
					.MaxWidth(118.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SButton)
							.Text(LOCTEXT("CancelButton", "Cancel"))
							.HAlign(HAlign_Center)
							.OnClicked(this, &SCineAssemblyConfigWindow::OnCancelClicked)
					]
			];
	}

	return SNullWidget::NullWidget;
}

FReply SCineAssemblyConfigWindow::OnCreateAssetClicked()
{
	bShouldCreateNewAsset = true;
	RequestDestroyWindow();
	return FReply::Handled();
}

FReply SCineAssemblyConfigWindow::OnCancelClicked()
{
	bShouldCreateNewAsset = false;
	RequestDestroyWindow();
	return FReply::Handled();
}


#undef LOCTEXT_NAMESPACE
