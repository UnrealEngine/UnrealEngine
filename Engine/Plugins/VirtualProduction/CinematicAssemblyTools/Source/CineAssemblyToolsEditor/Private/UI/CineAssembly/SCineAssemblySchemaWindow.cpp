// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCineAssemblySchemaWindow.h"

#include "Algo/Contains.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetViewUtils.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchemaFactory.h"
#include "CineAssemblyToolsStyle.h"
#include "Editor.h"
#include "ISequencerModule.h"
#include "IStructureDetailsView.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneSubAssemblySection.h"
#include "MovieSceneSubAssemblyTrack.h"
#include "ProductionSettings.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "Sequencer/CineAssemblySchemaSequencerUtilities.h"
#include "Sequencer/CineAssemblySchemaSpawnRegister.h"
#include "SequencerUtilities.h"
#include "SequencerSettings.h"
#include "Settings/ContentBrowserSettings.h"
#include "Styling/StyleColors.h"
#include "Tracks/MovieSceneCVarTrack.h"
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

void SCineAssemblySchemaWindow::Construct(const FArguments& InArgs, const FString& InCreateAssetPath)
{
	// Create a new transient CineAssemblySchema to configure in the UI.
	// If the configuration is successful, this will turn into the persistent object created by the factory.
	SchemaToConfigure = TStrongObjectPtr<UCineAssemblySchema>(NewObject<UCineAssemblySchema>(GetTransientPackage(), NAME_None, RF_Transient));
	Mode = ESchemaConfigMode::CreateNew;

	CreateAssetPath = InCreateAssetPath;

	ChildSlot [ BuildUI() ];
}

void SCineAssemblySchemaWindow::Construct(const FArguments& InArgs, UCineAssemblySchema* InSchema)
{
	SchemaToConfigure = TStrongObjectPtr<UCineAssemblySchema>(InSchema);
	Mode = ESchemaConfigMode::Edit;

	ChildSlot [ BuildUI() ];
}

void SCineAssemblySchemaWindow::Construct(const FArguments& InArgs, FGuid InSchemaGuid)
{
	Mode = ESchemaConfigMode::Edit;

	// The UI will be temporary because no CineAssemblySchema has been found yet
	ChildSlot [ BuildUI() ];

	// If the asset registry is still scanning assets, add a callback to find the schema asset matching the input GUID and update this widget once the scan is finished.
	// Otherwise, we can find the schema asset and update the UI immediately. 
	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");
	if (AssetRegistryModule.Get().IsLoadingAssets())
	{
		AssetRegistryModule.Get().OnFilesLoaded().AddSP(this, &SCineAssemblySchemaWindow::FindSchema, InSchemaGuid);
	}
	else
	{
		FindSchema(InSchemaGuid);
	}
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::BuildUI()
{
	// Build a temporary UI to display while waiting for the schema to be loaded
	if (!SchemaToConfigure)
	{
		return SNew(SBorder)
			.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("Borders.PanelNoBorder"))
			.Padding(8.0f)
			[
				SNew(STextBlock).Text(LOCTEXT("LoadingSchemaText", "Loading Cine Assembly Schema..."))
			];
	}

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

	// Create the Sequencer that will be displayed on the Timeline tab for editing the template sequence
	TSharedRef<FCineAssemblySchemaSpawnRegister> SpawnRegister = MakeShared<FCineAssemblySchemaSpawnRegister>();

	FSequencerInitParams SequencerInitParams;
	SequencerInitParams.RootSequence = SchemaToConfigure->TemplateSequence;
	SequencerInitParams.bEditWithinLevelEditor = false;
	SequencerInitParams.SpawnRegister = SpawnRegister;

	SequencerInitParams.ViewParams.UniqueName = TEXT("CineAssemblySchemaTemplateSequencer");

	SequencerInitParams.ViewParams.ToolbarExtender = MakeShared<FExtender>();
	SequencerInitParams.ViewParams.ToolbarExtender->AddToolBarExtension("BaseCommands", EExtensionHook::First, nullptr, FToolBarExtensionDelegate::CreateRaw(this, &SCineAssemblySchemaWindow::ExtendSequencerToolbarBaseCommands));
	SequencerInitParams.ViewParams.ToolbarExtender->AddToolBarExtension("Snapping", EExtensionHook::After, nullptr, FToolBarExtensionDelegate::CreateSP(this, &SCineAssemblySchemaWindow::AddSequencerToolbarExtension));

	SequencerInitParams.HostCapabilities.bSupportsAddFromContentBrowser = true;
	SequencerInitParams.HostCapabilities.bSupportsDragAndDrop = true;
	SequencerInitParams.HostCapabilities.bSupportsSidebar = true;

	Sequencer = FModuleManager::LoadModuleChecked<ISequencerModule>("Sequencer").CreateSequencer(SequencerInitParams);
	Sequencer->OnActorAddedToSequencer().AddSP(this, &SCineAssemblySchemaWindow::OnActorAddedToSequencer);
	Sequencer->OnMovieSceneDataChanged().AddSP(this, &SCineAssemblySchemaWindow::OnMovieSceneDataChanged);

	return SNew(SBorder)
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
		];
}

SCineAssemblySchemaWindow::~SCineAssemblySchemaWindow()
{
	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>("AssetRegistry"))
	{
		AssetRegistryModule->Get().OnFilesLoaded().RemoveAll(this);
	}

	// Save the UI config settings for whether to display engine/plugin content
	if (UContentBrowserSettings* ContentBrowserSettings = GetMutableDefault<UContentBrowserSettings>())
	{
		const bool bShowEngineContent = ContentBrowserSettings->GetDisplayEngineFolder();
		const bool bShowPluginContent = ContentBrowserSettings->GetDisplayPluginFolders();
		
		if (GConfig)
		{
			GConfig->SetBool(TEXT("NewCineAssemblySchemaUI"), TEXT("bShowEngineContent"), bShowEngineContent, GEditorPerProjectIni);
			GConfig->SetBool(TEXT("NewCineAssemblySchemaUI"), TEXT("bShowPluginContent"), bShowPluginContent, GEditorPerProjectIni);
		}

		ContentBrowserSettings->SetDisplayEngineFolder(bShowEngineContentCached);
		ContentBrowserSettings->SetDisplayPluginFolders(bShowPluginContentCached);
	}
}

void SCineAssemblySchemaWindow::FindSchema(FGuid SchemaID)
{
	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");

	// The only search criterion for the asset search is for an asset with an SchemaID matching the input GUID
	const TMultiMap<FName, FString> TagValues = { { UCineAssemblySchema::SchemaGuidPropertyName, SchemaID.ToString() } };

	TArray<FAssetData> SchemaAssets;
	AssetRegistryModule.Get().GetAssetsByTagValues(TagValues, SchemaAssets);

	// The Schema ID is unique, so at most one asset should ever be found
	if (SchemaAssets.Num() > 0)
	{
		SchemaToConfigure = TStrongObjectPtr<UCineAssemblySchema>(Cast<UCineAssemblySchema>(SchemaAssets[0].GetAsset()));

		// Update the widget's UI
		ChildSlot.DetachWidget();
		ChildSlot.AttachWidget(BuildUI());
	}
}

FString SCineAssemblySchemaWindow::GetSchemaName()
{
	if (SchemaToConfigure)
	{
		FString SchemaName;
		SchemaToConfigure->GetName(SchemaName);
		return SchemaName;
	}
	return TEXT("CineAssemblySchema");
}

void SCineAssemblySchemaWindow::OnWindowClosed(const TSharedRef<SWindow>& InWindow)
{
	if (Sequencer)
	{
		Sequencer->Close();
	}
}

bool SCineAssemblySchemaWindow::DoesSchemaExistWithName(const FString& SchemaName) const
{
	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");
	TArray<FAssetData> SchemaAssets;
	AssetRegistryModule.Get().GetAssetsByClass(UCineAssemblySchema::StaticClass()->GetClassPathName(), SchemaAssets);

	return Algo::ContainsBy(SchemaAssets, *SchemaName, &FAssetData::AssetName);
}

bool SCineAssemblySchemaWindow::ValidateSchemaName(const FText& InText, FText& OutErrorMessage) const
{
	if (InText.IsEmpty())
	{
		OutErrorMessage = LOCTEXT("EmptyNameErrorMessage", "Please provide a name for the schema");
		return false;
	}

	const FString DesiredPackageName = !CreateAssetPath.IsEmpty()
		? CreateAssetPath / InText.ToString()
		: FPackageName::GetLongPackagePath(SchemaToConfigure->GetPackage()->GetPathName()) / InText.ToString();

	if (!AssetViewUtils::IsValidPackageForCooking(DesiredPackageName, OutErrorMessage))
	{
		return false;
	}

	// It is valid if the input text matches the schema's current name
	if (SchemaToConfigure->SchemaName == InText.ToString())
	{
		return true;
	}

	if (DoesSchemaExistWithName(InText.ToString()))
	{
		OutErrorMessage = LOCTEXT("DuplicateNameErrorMessage", "A schema with that name already exists");
		return false;
	}

	return FName::IsValidXName(InText.ToString(), INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS, &OutErrorMessage);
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
				.Text(LOCTEXT("DetailsTab", "Details"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Details").GetIcon())
				.HAlign(HAlign_Left)

				+ SSegmentedControl<int32>::Slot(1)
				.Text(LOCTEXT("MetadataTab", "Metadata"))
				.Icon(FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.DataAsset").GetIcon())
				.HAlign(HAlign_Left)

				+ SSegmentedControl<int32>::Slot(2)
				.Text(LOCTEXT("TimelineTab", "Timeline Template"))
				.Icon(FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.Sequencer").GetIcon())
				.HAlign(HAlign_Left)
				.Visibility_Lambda([this]() { return SchemaToConfigure->bIsDataOnly ? EVisibility::Collapsed : EVisibility::Visible; })

				+ SSegmentedControl<int32>::Slot(3)
				.Text(LOCTEXT("HierarchyTab", "Content Hierarchy"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderClosed").GetIcon())
				.HAlign(HAlign_Left)
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeContentPanel()
{
	MenuTabSwitcher = SNew(SWidgetSwitcher)
		+ SWidgetSwitcher::Slot()
		[
			MakeDetailsTabContent()
		]

		+ SWidgetSwitcher::Slot()
		[
			MakeMetadataTabContent()
		]

		+ SWidgetSwitcher::Slot()
		[
			Sequencer->GetSequencerWidget()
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
								.OnVerifyTextChanged(this, &SCineAssemblySchemaWindow::ValidateSchemaName)
								.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type InCommitType)
									{
										SchemaToConfigure->RenameAsset(InText.ToString());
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
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 8.0f, 0.0f)
					[
						SNew(SButton)
							.Text(LOCTEXT("CreateAssetButton", "Create Schema"))
							.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
							.HAlign(HAlign_Center)
							.OnClicked(this, &SCineAssemblySchemaWindow::OnCreateAssetClicked)
							.IsEnabled_Lambda([this]() -> bool
								{
									FText OutErrorMessage;
									const FString SchemaPackageName = CreateAssetPath / SchemaToConfigure.Get()->SchemaName;
									return AssetViewUtils::IsValidPackageForCooking(SchemaPackageName, OutErrorMessage);
								})
							.ToolTipText_Lambda([this]() -> FText
								{
									FText OutErrorMessage;
									const FString SchemaPackageName = CreateAssetPath / SchemaToConfigure.Get()->SchemaName;
									return !AssetViewUtils::IsValidPackageForCooking(SchemaPackageName, OutErrorMessage) ? OutErrorMessage : FText();
								})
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

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeDetailsTabContent()
{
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
						.Text(LOCTEXT("DetailsTitle", "Schema Details"))
						.Font(FCineAssemblyToolsStyle::Get().GetFontStyle("ProductionWizard.HeadingFont"))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 24.0f)
				[
					SNew(STextBlock)
						.AutoWrapText(true)
						.Text(LOCTEXT("SchemaDetailsInstruction", "Configure the properties which will be inherited by every Cine Assembly asset created from this schema."))
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					MakeDetailsWidget(false)
				]
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeMetadataTabContent()
{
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
						.Text(LOCTEXT("MetadataTitle", "Schema Metadata"))
						.Font(FCineAssemblyToolsStyle::Get().GetFontStyle("ProductionWizard.HeadingFont"))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 24.0f)
				[
					SNew(STextBlock)
						.AutoWrapText(true)
						.Text(LOCTEXT("SchemaMetadataInstruction", "Configure the metadata that should be associated with Cine Assemblies created from this schema. "
							"For each metadata field, choose the value type, metadata key, and optionally a default value."))
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					MakeDetailsWidget(true)
				]
		];
}

TSharedRef<SWidget> SCineAssemblySchemaWindow::MakeHierarchyTabContent()
{
	TreeView = SNew(SCineAssemblyAssetTreeView, SchemaToConfigure->TemplateSequence)
		.SelectionMode(ESelectionMode::Single)
		.ShouldEvaluateTokens(false)
		.OnItemRemoved_Lambda([this]() { Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemRemoved); });

	TSharedRef<SWidget> ContentHierarchyWidget = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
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
						]
				]

				+ SHorizontalBox::Slot()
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
						]
				]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SBorder)
				.BorderImage(FCineAssemblyToolsStyle::Get().GetBrush("ProductionWizard.RecessedBackground"))
				[
					TreeView.ToSharedRef()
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
						.Text(LOCTEXT("AssetListInstructions", "The assets and folders displayed in this content tree will be created each time a new Cine Assembly is created using this Schema."))
				]

			+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					ContentHierarchyWidget
				]
		];
}

FReply SCineAssemblySchemaWindow::OnAddAssetClicked()
{
	// TODO: Add support for adding any asset type to the schema definition (not just subsequences)
	// TODO: When adding subsequence assets, they will also be added as new tracks to the TemplateSequence MovieScene
	return FReply::Handled();
}

FReply SCineAssemblySchemaWindow::OnAddFolderClicked()
{
	TreeView->AddFolder();
	return FReply::Handled();
}

void SCineAssemblySchemaWindow::OnSchemaPropertiesChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(FAssemblyMetadataDesc, Key))
	{
		UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
		UCineAssemblyNamingTokens* CineAssemblyNamingTokens = Cast<UCineAssemblyNamingTokens>(NamingTokensSubsystem->GetNamingTokens(UCineAssemblyNamingTokens::TokenNamespace));

		for (const FAssemblyMetadataDesc& MetadataDesc : SchemaToConfigure->AssemblyMetadata)
		{
			CineAssemblyNamingTokens->AddMetadataToken(MetadataDesc.Key);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCineAssemblySchema, ThumbnailImage))
	{
		// Update the schema's thumbnail brush in the style set to use the new thumbnail image
		FCineAssemblyToolsStyle::Get().SetThumbnailBrushTextureForSchema(SchemaToConfigure->SchemaName, SchemaToConfigure->ThumbnailImage);
	}
}

FReply SCineAssemblySchemaWindow::OnCreateAssetClicked()
{
	UCineAssemblySchemaFactory::CreateConfiguredSchema(SchemaToConfigure.Get(), CreateAssetPath);

	TSharedPtr<SWindow> ContainingWindow = FSlateApplication::Get().FindWidgetWindow(AsShared());
	if (ContainingWindow.IsValid())
	{
		ContainingWindow->RequestDestroyWindow();
	}

	return FReply::Handled();
}

FReply SCineAssemblySchemaWindow::OnCancelClicked()
{
	TSharedPtr<SWindow> ContainingWindow = FSlateApplication::Get().FindWidgetWindow(AsShared());
	if (ContainingWindow.IsValid())
	{
		ContainingWindow->RequestDestroyWindow();
	}

	return FReply::Handled();
}

void SCineAssemblySchemaWindow::OnMovieSceneDataChanged(EMovieSceneDataChangeType InChangeType)
{
	// In order to mute specific tracks, we only care about changes when a track is added or when a track value changes (which includes the user trying to unmute the track)
	if ((InChangeType == EMovieSceneDataChangeType::MovieSceneStructureItemAdded) 
		|| (InChangeType == EMovieSceneDataChangeType::MovieSceneStructureItemRemoved)
		|| (InChangeType == EMovieSceneDataChangeType::TrackValueChanged))
	{
		if (UMovieScene* MovieScene = SchemaToConfigure->TemplateSequence->GetMovieScene())
		{
			// Because we do not have any additional information about what the actual MovieScene change was, we just loop through every track and force all relevant tracks to be muted
			for (UMovieSceneTrack* Track : MovieScene->GetTracks())
			{
				// Mute CVar tracks and Subsequence Tracks to prevent their evaluation from affecting the world
				if (UMovieSceneCVarTrack* CVarTrack = Cast<UMovieSceneCVarTrack>(Track))
				{
					CVarTrack->SetLocalEvalDisabled(true);
				}
				else if (UMovieSceneSubAssemblyTrack* SchemaSubTrack = Cast<UMovieSceneSubAssemblyTrack>(Track))
				{
					SchemaSubTrack->SetLocalEvalDisabled(true);
				}
			}
		}

		if (TreeView)
		{
			TreeView->Reinitialize();
		}
	}
}

void SCineAssemblySchemaWindow::OnActorAddedToSequencer(AActor* InActor, const FGuid InBinding)
{
	// Possessables in our template sequence may not actually bind to any actors in the world
	if (InActor && InBinding.IsValid())
	{
		FMovieSceneBindingProxy Proxy = FMovieSceneBindingProxy(InBinding, SchemaToConfigure->TemplateSequence);

		// There are likely other delegates that are bound to OnActorAddedToSequencer, but we cannot control the order in which they execute.
		// It might be dangerous to remove the actor from the newly created binding too early, before other delegates have a chance to do something with that binding.
		// Therefore, we delay our action until the next tick to ensure that this do execute AFTER any other bound delegates. 
		GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateLambda([this, Proxy]()
			{
				FSequencerUtilities::RemoveAllBindings(Sequencer.ToSharedRef(), Proxy);
			}));
	}
}

void SCineAssemblySchemaWindow::ExtendSequencerToolbarBaseCommands(FToolBarBuilder& Builder)
{
	Builder.BeginStyleOverride("SequencerToolbar");

	Builder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateLambda([this]() 
			{
				FCineAssemblySchemaSequencerUtilities::CreateCamera(Sequencer.ToSharedRef());
			})),
		"CreateCamera",
		FText::GetEmpty(),
		LOCTEXT("CreateCameraTooltipText", "Create a new camera and set it as the current camera cut"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Sequencer.CreateCamera"),
		EUserInterfaceActionType::Button
	);

	Builder.AddSeparator();

	Builder.EndStyleOverride();
}

void SCineAssemblySchemaWindow::AddSequencerToolbarExtension(FToolBarBuilder& Builder)
{
	constexpr bool bShouldHaveSeparator = false;
	Builder.BeginSection("CineAssemblySchemaExtensions", bShouldHaveSeparator);

	TSharedPtr<SWidget> DisplayRateWarningWidget = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.ToolTipText(LOCTEXT("DisplayRateWarning", "New Cine Assemblies will be initialized with the Active Production's display rate, not the display rate of this template."))
		.Visibility(this, &SCineAssemblySchemaWindow::GetDisplayRateWarningVisibility)
		[
			SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Warning"))
				.ColorAndOpacity(FStyleColors::Warning)
		];

	Builder.AddWidget(DisplayRateWarningWidget.ToSharedRef());
	Builder.EndSection();
}

EVisibility SCineAssemblySchemaWindow::GetDisplayRateWarningVisibility() const
{
	if (const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>())
	{
		TOptional<const FCinematicProduction> ActiveProduction = ProductionSettings->GetActiveProduction();
		if (ActiveProduction.IsSet() && SchemaToConfigure && SchemaToConfigure->TemplateSequence && SchemaToConfigure->TemplateSequence->MovieScene)
		{
			const FFrameRate TemplateDisplayRate = SchemaToConfigure->TemplateSequence->MovieScene->GetDisplayRate();
			const FFrameRate ActiveProductionDisplayRate = ActiveProduction.GetValue().DefaultDisplayRate;

			if (TemplateDisplayRate != ActiveProductionDisplayRate)
			{
				return EVisibility::Visible;
			}
		}
	}

	return EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
