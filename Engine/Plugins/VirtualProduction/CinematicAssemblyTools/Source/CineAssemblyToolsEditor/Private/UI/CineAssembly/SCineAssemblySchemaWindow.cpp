// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCineAssemblySchemaWindow.h"

#include "Algo/Contains.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetViewUtils.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchemaFactory.h"
#include "CineAssemblyToolsStyle.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ISequencerModule.h"
#include "IStructureDetailsView.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneSubAssemblySection.h"
#include "MovieSceneSubAssemblyTrack.h"
#include "NamingTokensEngineSubsystem.h"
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

struct ISchemaContentHierarchyTreeItem : TSharedFromThis<ISchemaContentHierarchyTreeItem>
{
	virtual ~ISchemaContentHierarchyTreeItem() {}

	virtual TSharedPtr<FSchemaContentHierarchyFolder> AsFolder() { return nullptr; }
	virtual TSharedPtr<FSchemaContentHierarchyAsset> AsAsset() { return nullptr; }

	/** Whether this item can accept an item being dropped onto it */
	virtual TOptional<EItemDropZone> CanAcceptDrop() const { return TOptional<EItemDropZone>(); }
	
	/** Return the name of the tree item */
	virtual FString GetName() const = 0;

	/** Set the name of the tree item */
	virtual void SetName(const FString& InName) = 0;

	/** Return the display name of the tree item */
	virtual FText GetDisplayName() const = 0;

	/** Set the display name of the tree item */
	virtual void SetDisplayName(const FText& InDisplayName) = 0;

	/** Return the path of the tree item (relative to the root folder) */
	virtual FString GetPath() const = 0;

	/** Set the path of the tree item (relative to the root folder) */
	virtual void SetPath(const FString& InPath) = 0;

	/** The parent folder of this item */
	TSharedPtr<FSchemaContentHierarchyFolder> ParentFolder;

	/** The text widget that displays this item's name and supports renaming */
	TSharedPtr<SNamingTokensEditableTextBox> NameWidget;
};

struct FSchemaContentHierarchyAsset : ISchemaContentHierarchyTreeItem
{
	//~ Begin ISchemaContentHierarchyTreeItem Interface
	virtual TSharedPtr<FSchemaContentHierarchyAsset> AsAsset() override { return SharedThis(this); }

	virtual FString GetName() const override
	{
		return SubAssemblySection.Get() ? SubAssemblySection.Get()->GetSequenceName().ToString() : TEXT("");
	}

	virtual void SetName(const FString& InName) override
	{
		if (SubAssemblySection.IsValid())
		{
			SubAssemblySection->SetSequenceName(FText::FromString(InName));
		}
	}

	virtual FText GetDisplayName() const override
	{
		return SubAssemblySection.Get() ? SubAssemblySection.Get()->GetSequenceName() : FText::GetEmpty();
	}

	virtual void SetDisplayName(const FText& InDisplayName) override
	{
		if (SubAssemblySection.IsValid())
		{
			SubAssemblySection->SetSequenceName(InDisplayName);
		}
	}

	virtual FString GetPath() const override
	{
		return SubAssemblySection.Get() ? SubAssemblySection.Get()->GetSequencePath() : TEXT("");
	}

	virtual void SetPath(const FString& InPath) override
	{
		if (SubAssemblySection.IsValid())
		{
			SubAssemblySection->SetSequencePath(FPaths::GetPath(InPath));
		}
	}
	//~ End ISchemaContentHierarchyTreeItem Interface

	/** Returns the path name of the item's Template Object */
	FSoftObjectPath GetTemplateObjectPath() const
	{
		if (SubAssemblySection.IsValid() && SubAssemblySection->GetAssemblyTemplate())
		{
			return SubAssemblySection->GetAssemblyTemplate()->GetPathName();
		}
		return FSoftObjectPath();
	}

	/** The MovieScene section represented in the content tree by this asset item */
	TWeakObjectPtr<UMovieSceneSubAssemblySection> SubAssemblySection;
};

struct FSchemaContentHierarchyFolder : ISchemaContentHierarchyTreeItem
{
	//~ Begin ISchemaContentHierarchyTreeItem Interface
	virtual TSharedPtr<FSchemaContentHierarchyFolder> AsFolder() override { return SharedThis(this); }
	virtual TOptional<EItemDropZone> CanAcceptDrop() const override { return EItemDropZone::OntoItem; }

	virtual FString GetName() const override
	{
		return FPaths::GetPathLeaf(FullPath);
	}

	virtual void SetName(const FString& InName) override
	{
		FullPath = FPaths::GetPath(FullPath) / InName;
	}

	virtual FText GetDisplayName() const override
	{
		return FText::FromString(GetName());
	}

	virtual void SetDisplayName(const FText& InDisplayName) override
	{
		FullPath = FPaths::GetPath(FullPath) / InDisplayName.ToString();
	}

	virtual FString GetPath() const override
	{
		return FullPath;
	}

	virtual void SetPath(const FString& InPath) override
	{
		FullPath = InPath;
	}
	//~ End ISchemaContentHierarchyTreeItem Interface

	/** The fully qualified path of this item (relative to the root folder) */
	FString FullPath;

	/** The child assets of this folder item */
	TArray<TSharedPtr<FSchemaContentHierarchyAsset>> ChildAssets;

	/** The child folders of this folder item */
	TArray<TSharedPtr<FSchemaContentHierarchyFolder>> ChildFolders;
};

namespace UE::CineAssemblyTools::Private
{
	auto SortTreeItems = [](const TSharedPtr<ISchemaContentHierarchyTreeItem>& A, const TSharedPtr<ISchemaContentHierarchyTreeItem>& B) { return A->GetPath() < B->GetPath(); };
};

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
				.Text(LOCTEXT("HierarchyTab", "Content Hierarchy"))
				.Icon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderClosed").GetIcon())
				.HAlign(HAlign_Left)

				+ SSegmentedControl<int32>::Slot(3)
				.Text(LOCTEXT("TimelineTab", "Timeline Template"))
				.Icon(FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.Sequencer").GetIcon())
				.HAlign(HAlign_Left)
				.Visibility_Lambda([this]() { return SchemaToConfigure->bIsDataOnly ? EVisibility::Collapsed : EVisibility::Visible; })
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
			MakeHierarchyTabContent()
		]

		+ SWidgetSwitcher::Slot()
		[
			Sequencer->GetSequencerWidget()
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
	TreeView = SNew(STreeView<TSharedPtr<ISchemaContentHierarchyTreeItem>>)
		.TreeItemsSource(&TreeItems)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow(this, &SCineAssemblySchemaWindow::OnGenerateTreeRow)
		.OnGetChildren(this, &SCineAssemblySchemaWindow::OnGetChildren)
		.OnItemsRebuilt(this, &SCineAssemblySchemaWindow::OnTreeItemsRebuilt)
		.OnContextMenuOpening(this, &SCineAssemblySchemaWindow::MakeContentTreeContextMenu)
		.OnMouseButtonDoubleClick(this, &SCineAssemblySchemaWindow::OnTreeViewDoubleClick)
		.OnKeyDownHandler(this, &SCineAssemblySchemaWindow::OnTreeViewKeyDown);

	ExpandTreeRecursive(RootFolder);

	TSharedRef<SWidget> ContentHierarchyWidget = SNew(SVerticalBox)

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
					SAssignNew(AssetListView, SListView<TSharedPtr<FSchemaAssetParameters>>)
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
							ContentHierarchyWidget
						]
				]
		];
}

FReply SCineAssemblySchemaWindow::OnAddAssetClicked()
{
	// TODO: Add support for adding any asset type to the schema definition (not just subsequences)
	// TODO: When adding subsequence assets, they will also be added as new tracks to the TemplateSequence MovieScene
	return FReply::Handled();
}

FString SCineAssemblySchemaWindow::MakeUniqueFolderPath(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem)
{
	// This implementation is based on a similar utility in AssetTools for creating a unique asset name.
	const FString BaseName = FolderItem->GetPath() / TEXT("NewFolder");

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

	while (Algo::ContainsBy(FolderItem->ChildFolders, WorkingName, &FSchemaContentHierarchyFolder::FullPath))
	{
		WorkingName = FString::Printf(TEXT("%s%d"), *TrimmedBaseName, IntSuffix);
		IntSuffix++;
	}

	return WorkingName;
}

FReply SCineAssemblySchemaWindow::OnAddFolderClicked()
{
	TSharedPtr<FSchemaContentHierarchyFolder> NewFolder = MakeShared<FSchemaContentHierarchyFolder>();

	// Get the parent item for the new folder being added (this can be the root folder if no parent is currently selected)
	// The TreeView uses single selection mode, so at most one item can ever be selected by the user
	TSharedPtr<FSchemaContentHierarchyFolder> ParentFolder = RootFolder;

	TArray<TSharedPtr<ISchemaContentHierarchyTreeItem>> SelectedItems = TreeView->GetSelectedItems();
	if (SelectedItems.Num() == 1)
	{
		ParentFolder = SelectedItems[0]->AsFolder() ? SelectedItems[0]->AsFolder() : SelectedItems[0]->ParentFolder;
	}

	NewFolder->SetPath(MakeUniqueFolderPath(ParentFolder));
	NewFolder->ParentFolder = ParentFolder;

	ParentFolder->ChildFolders.Add(NewFolder);

	// Sort the children alphabetically to maintain a good ordering with the new folder
	ParentFolder->ChildFolders.Sort(UE::CineAssemblyTools::Private::SortTreeItems);

	// Save a reference to this item so that when the tree is rebuilt, we can immediately start editing its name
	MostRecentlyAddedItem = NewFolder;

	UpdateFolderList();

	TreeView->SetItemExpansion(ParentFolder, true);
	TreeView->RequestTreeRefresh();

	return FReply::Handled();
}

TSharedRef<ITableRow> SCineAssemblySchemaWindow::OnGenerateAssetRow(TSharedPtr<FSchemaAssetParameters> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedRef<SSchemaAssetTableRow> Row = SNew(SSchemaAssetTableRow, OwnerTable)
		.ShowSelection(true)
		.Padding(FMargin(4.0f, 2.0f))
		.OnDragDetected(this, &SCineAssemblySchemaWindow::OnAssetRowDragDetected)
		.ToolTipText(LOCTEXT("AssetRowTooltip", "Set the name and template subsequence (optional) for this subsequence, then add it to the content tree on the right."));

	// Store a reference to the editable textblock in the row to easily set it to edit mode for renaming
	Row->TextBlock = SNew(SNamingTokensEditableTextBox)
		.SupportInlineEdit(true)
		.ShouldEvaluateTokens(false)
		.Text_Lambda([InItem]()
		{ 
			return FText::FromString(InItem->Name); 
		})
		.OnTextCommitted_Lambda([this, InItem](const FText& InText, ETextCommit::Type InCommitType)
		{
			InItem->Name = InText.ToString();
		})
		.OnValidateTokenizedText(this, &SCineAssemblySchemaWindow::ValidateAssetName);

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
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SObjectPropertyEntryBox)
						.AllowCreate(false)
						.AllowClear(true)
						.DisplayThumbnail(false)
						.DisplayCompactSize(true)
						.AllowedClass(ULevelSequence::StaticClass())
						.ToolTipText(LOCTEXT("SchemaAssetTemplateSelectionTooltip", "(Optional) Select an existing level sequence to use as a template for this subsequence."))
						.ObjectPath_Lambda([WeakInItem = TWeakPtr<FSchemaAssetParameters>(InItem)]() -> FString
						{
							if (TSharedPtr<FSchemaAssetParameters> ItemPtr = WeakInItem.Pin())
							{
								return ItemPtr->Template.ToString();
							}
							return FString();
						})
						.OnObjectChanged_Lambda([WeakInItem = TWeakPtr<FSchemaAssetParameters>(InItem)](const FAssetData& InAssetData)
						{
							if (TSharedPtr<FSchemaAssetParameters> ItemPtr = WeakInItem.Pin())
							{
								ItemPtr->Template = InAssetData.GetSoftObjectPath();
							}
						})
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
		TSharedPtr<FSchemaAssetParameters> LastItem = AssetListView->GetItems().Last();
		if (LastItem && LastItem->Name.IsEmpty())
		{
			LastItem->Name = TEXT("NewAsset");
			EnterEditMode(LastItem);
		}
	}
}

TSharedPtr<SWidget> SCineAssemblySchemaWindow::MakeAssetListContextMenu()
{
	// The ListView uses single selection mode, so at most one item can ever be selected by the user
	TArray<TSharedPtr<FSchemaAssetParameters>> SelectedItems = AssetListView->GetSelectedItems();
	if (SelectedItems.Num() == 1)
	{
		constexpr bool bCloseAfterMenuSelection = true;
		FMenuBuilder MenuBuilder(bCloseAfterMenuSelection, nullptr);

		TSharedPtr<FSchemaAssetParameters>& SelectedItem = SelectedItems[0];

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
		TArray<TSharedPtr<FSchemaAssetParameters>> SelectedItems = AssetListView->GetSelectedItems();
		if (SelectedItems.Num() == 1)
		{
			const TSharedPtr<FSchemaAssetParameters>& SelectedItem = SelectedItems[0];
			DeleteAssetItem(SelectedItem);
		}
	}

	return FReply::Handled();
}

TSharedRef<ITableRow> SCineAssemblySchemaWindow::OnGenerateTreeRow(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedPtr<SImage> Icon = SNew(SImage);

	if (TreeItem->AsFolder())
	{
		Icon->SetImage(FCineAssemblyToolsStyle::Get().GetBrush("Icons.Folder"));
		Icon->SetColorAndOpacity(FAppStyle::Get().GetSlateColor("ContentBrowser.DefaultFolderColor"));
	}
	else
	{
		Icon->SetImage(FCineAssemblyToolsStyle::Get().GetBrush("Icons.Sequencer"));
		Icon->SetColorAndOpacity(FLinearColor::White);
	}

	const bool bIsRootItem = (TreeItem == RootFolder);

	return SNew(STableRow<TSharedPtr<ISchemaContentHierarchyTreeItem>>, OwnerTable)
		.ShowSelection(true)
		.Padding(FMargin(8.0f, 0.0f, 8.0f, 0.0f))
		.OnCanAcceptDrop_Lambda([](const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, TSharedPtr<ISchemaContentHierarchyTreeItem> InItem) { return InItem->CanAcceptDrop(); })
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
					SAssignNew(TreeItem->NameWidget, SNamingTokensEditableTextBox)
						.SupportInlineEdit(true)
						.ShouldEvaluateTokens(false)
						.TextBoxPadding(FMargin(4, 2, 0, 2))
						.IsReadOnly(bIsRootItem)
						.DisplayTokenIcon(false)
						.DisplayBorderImage(false)
						.DisplayErrorMessage(!bIsRootItem)
						.Text(this, &SCineAssemblySchemaWindow::GetTreeItemDisplayName, TreeItem)
						.OnValidateTokenizedText_Lambda([this, TreeItem](const FText& InText, FText& OutErrorMessage) -> bool
							{
								return TreeItem->AsFolder() ? ValidateFolderName(InText, OutErrorMessage, TreeItem->AsFolder()) : ValidateAssetName(InText, OutErrorMessage);
							})
						.OnTextCommitted(this, &SCineAssemblySchemaWindow::OnTreeItemTextCommitted, TreeItem)
				]

			+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				[
					SNew(SObjectPropertyEntryBox)
						.AllowCreate(false)
						.AllowClear(true)
						.DisplayThumbnail(false)
						.DisplayCompactSize(true)
						.AllowedClass(ULevelSequence::StaticClass())
						.ToolTipText(LOCTEXT("SchemaAssetTemplateSelectionTooltip", "(Optional) Select an existing level sequence to use as a template for this subsequence."))
						.Visibility(TreeItem->AsAsset() && TreeItem != TopLevelAssemblyItem ? EVisibility::Visible : EVisibility::Collapsed)
						.ObjectPath(this, &SCineAssemblySchemaWindow::GetTemplateObjectPath, TreeItem->AsAsset())
						.OnObjectChanged(this, &SCineAssemblySchemaWindow::OnTreeItemTemplateChanged, TreeItem->AsAsset())
				]
		];
}

FText SCineAssemblySchemaWindow::GetTreeItemDisplayName(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem) const
{
	if (TreeItem == RootFolder)
	{
		return LOCTEXT("RootPathName", "Root Folder");
	}
	else if (TreeItem == TopLevelAssemblyItem)
	{
		return FText::FromString(TEXT("{assembly}"));
	}
	else
	{
		return TreeItem->GetDisplayName();
	}
}

FString SCineAssemblySchemaWindow::GetTemplateObjectPath(TSharedPtr<FSchemaContentHierarchyAsset> AssetItem) const
{
	if (!AssetItem || AssetItem == TopLevelAssemblyItem)
	{
		return FString();
	}

	return AssetItem->GetTemplateObjectPath().ToString();
}

void SCineAssemblySchemaWindow::OnGetChildren(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem, TArray<TSharedPtr<ISchemaContentHierarchyTreeItem>>& OutNodes)
{
	// Display all of the child assets first, followed by all of the child folders
	if (TSharedPtr<FSchemaContentHierarchyFolder> FolderItem = TreeItem->AsFolder())
	{
		OutNodes.Append(FolderItem->ChildAssets);
		OutNodes.Append(FolderItem->ChildFolders);
	}
}

void SCineAssemblySchemaWindow::OnTreeItemsRebuilt()
{
	// Upon regenerating the tree view, allow the user to immediately interact with the name widget of the newly added folder in order to rename it
	if (MostRecentlyAddedItem && MostRecentlyAddedItem->NameWidget)
	{
		MostRecentlyAddedItem->NameWidget->EnterEditingMode();
		MostRecentlyAddedItem.Reset();
	}
}

TSharedPtr<SWidget> SCineAssemblySchemaWindow::MakeContentTreeContextMenu()
{
	// The TreeView uses single selection mode, so at most one item can ever be selected by the user
	TArray<TSharedPtr<ISchemaContentHierarchyTreeItem>> SelectedItems = TreeView->GetSelectedItems();
	if (SelectedItems.Num() == 1)
	{
		constexpr bool bCloseAfterMenuSelection = true;
		FMenuBuilder MenuBuilder(bCloseAfterMenuSelection, nullptr);

		TSharedPtr<ISchemaContentHierarchyTreeItem>& SelectedTreeItem = SelectedItems[0];

		if (TSharedPtr<FSchemaContentHierarchyFolder> FolderItem = SelectedTreeItem->AsFolder())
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

		if ((SelectedTreeItem != RootFolder) && (SelectedTreeItem != TopLevelAssemblyItem)) 
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("RenameAction", "Rename"),
				LOCTEXT("RenameActionToolTip", "Rename"),
				FSlateIcon(FCineAssemblyToolsStyle::StyleName, "Icons.AssetNaming"),
				FUIAction(FExecuteAction::CreateLambda([SelectedTreeItem]() { SelectedTreeItem->NameWidget->EnterEditingMode(); })),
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

void SCineAssemblySchemaWindow::OnTreeViewDoubleClick(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem)
{
	// Get the row for the input item and put its textblock in edit mode so the user can rename the item
	if (TreeItem && TreeItem->NameWidget)
	{
		if (TreeItem != RootFolder && TreeItem != TopLevelAssemblyItem)
		{
			TreeItem->NameWidget->EnterEditingMode();
		}
	}
}

FReply SCineAssemblySchemaWindow::OnTreeViewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Delete)
	{
		// The TreeView uses single selection mode, so at most one item can ever be selected by the user
		TArray<TSharedPtr<ISchemaContentHierarchyTreeItem>> SelectedItems = TreeView->GetSelectedItems();
		if (SelectedItems.Num() == 1)
		{
			const TSharedPtr<ISchemaContentHierarchyTreeItem>& SelectedItem = SelectedItems[0];
			if ((SelectedItem != RootFolder) && (SelectedItem != TopLevelAssemblyItem))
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
	RootFolder = MakeShared<FSchemaContentHierarchyFolder>();
	RootFolder->SetPath(TEXT(""));

	TreeItems.Add(RootFolder);

	// Sort the list of folders so that paths are added to the tree in the proper order
	SchemaToConfigure->FoldersToCreate.Sort();

	for (const FString& FolderPath : SchemaToConfigure->FoldersToCreate)
	{
		const FString ParentPath = FPaths::GetPath(FolderPath);

		// Walk the tree until we find an item whose path matches the parent path. The new tree item will be created as one of its children
		TSharedPtr<FSchemaContentHierarchyFolder> ParentFolder = FindFolderByPathRecursive(RootFolder, ParentPath);
		if (ParentFolder)
		{
			TSharedPtr<FSchemaContentHierarchyFolder> NewItem = MakeShared<FSchemaContentHierarchyFolder>();
			NewItem->SetPath(FolderPath);
			NewItem->ParentFolder = ParentFolder;

			ParentFolder->ChildFolders.Add(NewItem);
		}
	}

	UpdateContentHierarchyAssets();

	// Add the top-level assembly node
	TSharedPtr<FSchemaContentHierarchyFolder> ParentFolder = FindFolderByPathRecursive(RootFolder, SchemaToConfigure->DefaultAssemblyPath);
	if (ParentFolder)
	{
		TopLevelAssemblyItem = MakeShared<FSchemaContentHierarchyAsset>();
		TopLevelAssemblyItem->ParentFolder = ParentFolder;

		ParentFolder->ChildAssets.Add(TopLevelAssemblyItem);
	}
}

void SCineAssemblySchemaWindow::ExpandTreeRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem) const
{
	TreeView->SetItemExpansion(FolderItem, true);

	for (const TSharedPtr<FSchemaContentHierarchyFolder>& ChildFolder : FolderItem->ChildFolders)
	{
		ExpandTreeRecursive(ChildFolder);
	}
}

void SCineAssemblySchemaWindow::GetFolderListRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, TArray<FString>& OutFolderList) const
{
	for (const TSharedPtr<FSchemaContentHierarchyFolder>& ChildFolder : FolderItem->ChildFolders)
	{
		OutFolderList.Add(ChildFolder->GetPath());
		GetFolderListRecursive(ChildFolder, OutFolderList);
	}
}

void SCineAssemblySchemaWindow::GetAssetListRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, TArray<TSharedPtr<FSchemaContentHierarchyAsset>>& OutAssetList) const
{
	OutAssetList.Append(FolderItem->ChildAssets);

	for (const TSharedPtr<FSchemaContentHierarchyFolder>& ChildFolder : FolderItem->ChildFolders)
	{
		GetAssetListRecursive(ChildFolder, OutAssetList);
	}
}

TSharedPtr<FSchemaContentHierarchyFolder> SCineAssemblySchemaWindow::FindFolderByPathRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, const FString& FolderPath) const
{
	if (FolderItem->GetPath().Equals(FolderPath))
	{
		return FolderItem;
	}

	for (const TSharedPtr<FSchemaContentHierarchyFolder>& ChildFolder : FolderItem->ChildFolders)
	{
		if (const TSharedPtr<FSchemaContentHierarchyFolder>& MatchingFolder = FindFolderByPathRecursive(ChildFolder, FolderPath))
		{
			return MatchingFolder;
		}
	}

	return nullptr;
}

void SCineAssemblySchemaWindow::SetChildrenPathRecursive(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem, const FString& NewPath)
{
	for (const TSharedPtr<FSchemaContentHierarchyAsset>& AssetItem : FolderItem->ChildAssets)
	{
		AssetItem->SetPath(NewPath / AssetItem->GetName());
	}

	for (const TSharedPtr<FSchemaContentHierarchyFolder>& ChildFolder : FolderItem->ChildFolders)
	{
		const FString NewChildPath = NewPath / ChildFolder->GetName();
		ChildFolder->SetPath(NewChildPath);

		SetChildrenPathRecursive(ChildFolder, NewChildPath);
	}
}

void SCineAssemblySchemaWindow::EnterEditMode(TSharedPtr<FSchemaAssetParameters> ItemToRename)
{
	// Get the row for the input item and put its textblock in edit mode so the user can rename the item
	if (TSharedPtr<SSchemaAssetTableRow> Widget = StaticCastSharedPtr<SSchemaAssetTableRow>(AssetListView->WidgetFromItem(ItemToRename)))
	{
		if (Widget->TextBlock)
		{
			Widget->TextBlock->EnterEditingMode();
		}
	}
}

void SCineAssemblySchemaWindow::OnTreeItemTextCommitted(const FText& InText, ETextCommit::Type InCommitType, TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem)
{
	// Early-out if the name has not actually changed
	const FString OldName = TreeItem->GetName();
	if (OldName.Equals(InText.ToString()))
	{
		return;
	}

	TreeItem->SetDisplayName(InText);

	if (TSharedPtr<FSchemaContentHierarchyFolder> FolderItem = TreeItem->AsFolder())
	{
		// If this is a folder item, update the path of all of its children (recursively)
		SetChildrenPathRecursive(FolderItem, FolderItem->GetPath());

		FolderItem->ParentFolder->ChildFolders.Sort(UE::CineAssemblyTools::Private::SortTreeItems);
		UpdateFolderList();
	}
	else
	{
		TreeItem->ParentFolder->ChildAssets.Sort(UE::CineAssemblyTools::Private::SortTreeItems);
	}

	TreeView->RequestTreeRefresh();
}

void SCineAssemblySchemaWindow::OnTreeItemTemplateChanged(const FAssetData& InAssetData, TSharedPtr<FSchemaContentHierarchyAsset> AssetItem)
{
	if (!AssetItem || AssetItem == TopLevelAssemblyItem)
	{
		return;
	}

	if (AssetItem->SubAssemblySection.IsValid())
	{
		AssetItem->SubAssemblySection->SetAssemblyTemplate(InAssetData.GetAsset());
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

bool SCineAssemblySchemaWindow::ValidateFolderName(const FText& InText, FText& OutErrorMessage, TSharedPtr<FSchemaContentHierarchyFolder> FolderItem) const
{
	// Check for empty text string
	if (InText.IsEmpty())
	{
		OutErrorMessage = LOCTEXT("EmptyFolderNameErrorMessage", "Please provide a name for this folder");
		return false;
	}

	// Check for invalid characters
	FString InvalidCharacters = INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS;

	// These characters are actually valid, because we want to support naming tokens
	InvalidCharacters = InvalidCharacters.Replace(TEXT("{}"), TEXT(""));
	InvalidCharacters = InvalidCharacters.Replace(TEXT(":"), TEXT(""));

	if (!FName::IsValidXName(InText.ToString(), InvalidCharacters, &OutErrorMessage))
	{
		return false;
	}

	// Check for duplicate folder names
	const FString ParentPath = FPaths::GetPath(FolderItem->GetPath());
	TSharedPtr<FSchemaContentHierarchyFolder> MatchingFolder = FindFolderByPathRecursive(RootFolder, ParentPath / InText.ToString());

	if (MatchingFolder && MatchingFolder != FolderItem)
	{
		OutErrorMessage = LOCTEXT("DuplicateFolderErrorMessage", "A folder already exists at this location with this name");
		return false;
	}

	return true;
}

void SCineAssemblySchemaWindow::DeleteAssetItem(TSharedPtr<FSchemaAssetParameters> InItem)
{
	const int32 IndexToRemove = AssetListItems.IndexOfByKey(InItem);
	if (AssetListItems.IsValidIndex(IndexToRemove))
	{
		AssetListItems.RemoveAt(IndexToRemove);
	}
	AssetListView->RequestListRefresh();
}

void SCineAssemblySchemaWindow::DeleteTreeItem(TSharedPtr<ISchemaContentHierarchyTreeItem> TreeItem)
{
	if (TSharedPtr<FSchemaContentHierarchyFolder> FolderItem = TreeItem->AsFolder())
	{
		DeleteFolderItem(FolderItem);
	}
	else if (TSharedPtr<FSchemaContentHierarchyAsset> AssetItem = TreeItem->AsAsset())
	{
		DeleteAssetItem(AssetItem);
	}

	if (TSharedPtr<FSchemaContentHierarchyFolder> FolderItem = TreeItem->AsFolder())
	{
		TreeItem->ParentFolder->ChildFolders.Remove(FolderItem);
	}
	else if (TSharedPtr<FSchemaContentHierarchyAsset> AssetItem = TreeItem->AsAsset())
	{
		TreeItem->ParentFolder->ChildAssets.Remove(AssetItem);
	}

	UpdateFolderList();

	TreeView->RequestTreeRefresh();

	Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemRemoved);
}

void SCineAssemblySchemaWindow::DeleteFolderItem(TSharedPtr<FSchemaContentHierarchyFolder> FolderItem)
{
	// If the folder being deleted contains the TopLevelAssembly (which cannot be deleted), reparent the TopLevelAssembly first
	if (ContainsRecursive(FolderItem, TopLevelAssemblyItem))
	{
		TopLevelAssemblyItem->ParentFolder = FolderItem->ParentFolder;
		FolderItem->ParentFolder->ChildAssets.Add(TopLevelAssemblyItem);

		FolderItem->ChildAssets.Remove(TopLevelAssemblyItem);

		SchemaToConfigure->DefaultAssemblyPath = TopLevelAssemblyItem->ParentFolder->GetPath();
	}

	for (const TSharedPtr<FSchemaContentHierarchyAsset>& ChildAsset : FolderItem->ChildAssets)
	{
		DeleteAssetItem(ChildAsset);
	}
	FolderItem->ChildAssets.Empty();

	for (const TSharedPtr<FSchemaContentHierarchyFolder>& ChildFolder : FolderItem->ChildFolders)
	{
		DeleteFolderItem(ChildFolder);
	}
	FolderItem->ChildFolders.Empty();
}

void SCineAssemblySchemaWindow::DeleteAssetItem(TSharedPtr<FSchemaContentHierarchyAsset> AssetItem)
{
	if (AssetItem == TopLevelAssemblyItem)
	{
		return;
	}

	if (UMovieSceneSubAssemblySection* Section = AssetItem->SubAssemblySection.Get())
	{
		// Find the track that this section belongs to, and remove the section from that track. 
		// IF the track has no other sections after deleting the section, then remove the whole track.
		if (UMovieSceneSubAssemblyTrack* Track = Section->GetTypedOuter<UMovieSceneSubAssemblyTrack>())
		{
			Track->RemoveSection(*Section);
			if (Track->GetAllSections().IsEmpty())
			{
				SchemaToConfigure->TemplateSequence->GetMovieScene()->RemoveTrack(*Track);
			}
		}
	}
}

bool SCineAssemblySchemaWindow::ContainsRecursive(TSharedPtr<FSchemaContentHierarchyFolder> InParentFolder, TSharedPtr<FSchemaContentHierarchyAsset> InAssetItem)
{
	if (InParentFolder->ChildAssets.Contains(InAssetItem))
	{
		return true;
	}

	bool bFoundRecursively = false;
	for (const TSharedPtr<FSchemaContentHierarchyFolder>& ChildFolder : InParentFolder->ChildFolders)
	{
		bFoundRecursively |= ContainsRecursive(ChildFolder, InAssetItem);
	}

	return bFoundRecursively;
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
	// Prevent the user from finishing creating the schema if there are still assets in the list view that have not been placed in the content hierarchy
	if (AssetListItems.Num() > 0)
	{
		const FText DialogMessage = LOCTEXT("RemainingAssetDialog", "The Content Hierarchy tab contains named subsequences that have not yet been placed in the folder tree. "
			"Please drag and drop the remaining subsequences, or delete them from the asset list if they are not needed.");
		FMessageDialog::Open(EAppMsgType::Ok, DialogMessage);

		return FReply::Unhandled();
	}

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

void SCineAssemblySchemaWindow::UpdateFolderList()
{
	// Update the schema's folder list
	const TArray<FString> CachedFolderList = SchemaToConfigure->FoldersToCreate;

	TArray<FString> FolderList;
	GetFolderListRecursive(RootFolder, FolderList);

	if (FolderList != CachedFolderList)
	{
		SchemaToConfigure->Modify();
		SchemaToConfigure->FoldersToCreate = FolderList;
	}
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

		// It is possible that a new Subsequence or Shot was just added or removed, so we update the subsequence items in the content tree
		UpdateContentHierarchyAssets();

		TreeView->RequestTreeRefresh();
		ExpandTreeRecursive(RootFolder);
	}
}

void SCineAssemblySchemaWindow::UpdateContentHierarchyAssets()
{
	// Cache the list of asset items that are already in the tree. Items who subsections are no longer in the template movie scene will be removed later.
	TArray<TSharedPtr<FSchemaContentHierarchyAsset>> AssetItemsNotFound;
	GetAssetListRecursive(RootFolder, AssetItemsNotFound);
	AssetItemsNotFound.Remove(TopLevelAssemblyItem);

	// Get the list of SubAssembly sections in the template movie scene
	TArray<UMovieSceneSubAssemblySection*> SubAssemblySections;
	if (UMovieScene* SchemaTemplateMovieScene = SchemaToConfigure->TemplateSequence->GetMovieScene())
	{
		for (UMovieSceneTrack* Track : SchemaTemplateMovieScene->GetTracks())
		{
			if (UMovieSceneSubAssemblyTrack* SubAssemblyTrack = Cast<UMovieSceneSubAssemblyTrack>(Track))
			{
				for (UMovieSceneSection* Section : SubAssemblyTrack->GetAllSections())
				{
					if (UMovieSceneSubAssemblySection* SubAssemblySection = Cast<UMovieSceneSubAssemblySection>(Section))
					{
						SubAssemblySections.Add(SubAssemblySection);
					}
				}
			}
		}
	}

	for (UMovieSceneSubAssemblySection* SubAssemblySection : SubAssemblySections)
	{
		if (SubAssemblySection->IsTemplateSection())
		{
			// Walk the tree until we find a parent folder whose path matches the path of the SubAssembly section
			if (TSharedPtr<FSchemaContentHierarchyFolder> ParentFolder = FindFolderByPathRecursive(RootFolder, SubAssemblySection->GetSequencePath()))
			{
				// Try to find a child asset item that already represents this SubAssembly section
				TSharedPtr<FSchemaContentHierarchyAsset>* AssetItemPtr = ParentFolder->ChildAssets.FindByPredicate([SubAssemblySection](const TSharedPtr<FSchemaContentHierarchyAsset>& AssetItem) { return AssetItem->SubAssemblySection == SubAssemblySection; });
				if (AssetItemPtr)
				{
					// If the asset item exists, then it is still valid (it matches one of the existing SubAssembly sections)
					AssetItemsNotFound.Remove(*AssetItemPtr);
				}
				else
				{
					// If the asset item does not yet exist, make a new one and add it into the tree
					TSharedPtr<FSchemaContentHierarchyAsset> NewItem = MakeShared<FSchemaContentHierarchyAsset>();
					NewItem->ParentFolder = ParentFolder;
					NewItem->SubAssemblySection = SubAssemblySection;
					ParentFolder->ChildAssets.Add(NewItem);
				}
			}
		}
	}

	// Any asset items that didn't match current SubAssembly sections need to be removed from the tree. 
	// This could happen if a SubAssembly section is removed from the Schema Sequencer, for example.
	for (const TSharedPtr<FSchemaContentHierarchyAsset>& AssetItem : AssetItemsNotFound)
	{
		AssetItem->ParentFolder->ChildAssets.Remove(AssetItem);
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

FReply SCineAssemblySchemaWindow::OnAssetRowDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		// The ListView uses single selection mode, so at most one item can ever be selected by the user
		TArray<TSharedPtr<FSchemaAssetParameters>> SelectedItems = AssetListView->GetSelectedItems();
		if (SelectedItems.Num() == 1)
		{
			const TSharedPtr<FSchemaAssetParameters>& SelectedItem = SelectedItems[0];
			TSharedRef<FSchemaAssetDragDrop> Operation = FSchemaAssetDragDrop::New(*SelectedItem);

			Operation->OnDropNotHandled.BindLambda([this, WeakSelectedItem = TWeakPtr<FSchemaAssetParameters>(SelectedItem)](const FString& AssetName)
				{
					FSoftObjectPath RevertTemplate;
					if (TSharedPtr<FSchemaAssetParameters> SelectedItemPtr = WeakSelectedItem.Pin())
					{
						RevertTemplate = SelectedItemPtr->Template;
					}
					// If the asset item is not dropped in a valid place, restore it to the asset list
					AssetListItems.Add(MakeShared<FSchemaAssetParameters>(AssetName, RevertTemplate));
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
		TArray<TSharedPtr<ISchemaContentHierarchyTreeItem>> SelectedItems = TreeView->GetSelectedItems();
		if (SelectedItems.Num() == 1)
		{
			TSharedPtr<ISchemaContentHierarchyTreeItem> SelectedTreeItem = SelectedItems[0];
		
			if (SelectedTreeItem == RootFolder)
			{
				return FReply::Handled();
			}
			
			FSoftObjectPath TemplatePath = SelectedTreeItem->AsAsset() ? SelectedTreeItem->AsAsset()->GetTemplateObjectPath() : FSoftObjectPath();
			TSharedRef<FSchemaAssetDragDrop> Operation = FSchemaAssetDragDrop::New(FSchemaAssetParameters(SelectedTreeItem->GetName(), TemplatePath));
			Operation->SourceTreeItem = SelectedTreeItem;

			if (TSharedPtr<FSchemaContentHierarchyAsset> AssetItem = SelectedTreeItem->AsAsset())
			{
				Operation->OnDropNotHandled.BindLambda([this, AssetItem](const FString& AssetName)
					{
						// If the tree item is not dropped in a valid place, restore it to its original place in the tree
						AssetItem->ParentFolder->ChildAssets.Add(AssetItem);
						TreeView->RequestTreeRefresh();
					});

				// Remove this item from the tree while it is being dragged
				SelectedTreeItem->ParentFolder->ChildAssets.Remove(AssetItem);
			}
			else if (TSharedPtr<FSchemaContentHierarchyFolder> FolderItem = SelectedTreeItem->AsFolder())
			{
				Operation->OnDropNotHandled.BindLambda([this, FolderItem](const FString& AssetName)
					{
						// If the tree item is not dropped in a valid place, restore it to its original place in the tree
						FolderItem->ParentFolder->ChildFolders.Add(FolderItem);
						TreeView->RequestTreeRefresh();
					});

				// Remove this item from the tree while it is being dragged
				FolderItem->ParentFolder->ChildFolders.Remove(FolderItem);
			}

			TreeView->RequestTreeRefresh();
			return FReply::Handled().BeginDragDrop(Operation);
		}
	}

	return FReply::Unhandled();
}

FReply SCineAssemblySchemaWindow::OnTreeRowAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, TSharedPtr<ISchemaContentHierarchyTreeItem> InItem)
{
	// Only Folder Items are valid drop targets
	TSharedPtr<FSchemaContentHierarchyFolder> TargetFolder = InItem->AsFolder();
	if (!TargetFolder)
	{
		return FReply::Unhandled();
	}

	TSharedPtr<FSchemaAssetDragDrop> Operation = InDragDropEvent.GetOperationAs<FSchemaAssetDragDrop>();
	if (Operation.IsValid())
	{
		TSharedPtr<ISchemaContentHierarchyTreeItem> DroppedItem;
		if (Operation->SourceTreeItem)
		{
			DroppedItem = Operation->SourceTreeItem;
		}
		else
		{
			// This must be a new item from the asset list, so we need to make a new tree item for it
			DroppedItem = MakeShared<FSchemaContentHierarchyAsset>();
		}

		// If the dropped item is a folder, but the target folder already contains a subfolder with the same name, do not handle the drop (the dragged item will be reset to its original location)
		const FString DroppedItemPath = TargetFolder->GetPath() / Operation->ItemName;
		if (DroppedItem->AsFolder())
		{
			if (Algo::AnyOf(TargetFolder->ChildFolders, [DroppedItemPath](const TSharedPtr<FSchemaContentHierarchyFolder>& FolderPtr) { return FolderPtr && FolderPtr->GetPath() == DroppedItemPath; }))
			{
				return FReply::Unhandled();
			}
		}

		DroppedItem->SetPath(DroppedItemPath);
		DroppedItem->ParentFolder = TargetFolder;

		if (TSharedPtr<FSchemaContentHierarchyAsset> DroppedAsset = DroppedItem->AsAsset())
		{
			TargetFolder->ChildAssets.Add(DroppedAsset);
			TargetFolder->ChildAssets.Sort(UE::CineAssemblyTools::Private::SortTreeItems);

			if (DroppedAsset == TopLevelAssemblyItem)
			{
				SchemaToConfigure->DefaultAssemblyPath = TopLevelAssemblyItem->ParentFolder->GetPath();
			}
		}
		else if (TSharedPtr<FSchemaContentHierarchyFolder> DroppedFolder = DroppedItem->AsFolder())
		{
			TargetFolder->ChildFolders.Add(DroppedFolder);

			SetChildrenPathRecursive(DroppedFolder, DroppedFolder->GetPath());
			TargetFolder->ChildFolders.Sort(UE::CineAssemblyTools::Private::SortTreeItems);

			if (ContainsRecursive(DroppedFolder, TopLevelAssemblyItem))
			{
				SchemaToConfigure->DefaultAssemblyPath = TopLevelAssemblyItem->ParentFolder->GetPath();
			}
		}

		UpdateFolderList();

		ExpandTreeRecursive(TargetFolder);
		TreeView->RequestTreeRefresh();
	}

	return FReply::Handled();
}

TSharedRef<FSchemaAssetDragDrop> FSchemaAssetDragDrop::New(const FSchemaAssetParameters& InParameters)
{
	TSharedRef<FSchemaAssetDragDrop> DragDropOp = MakeShared<FSchemaAssetDragDrop>();
	DragDropOp->ItemName = InParameters.Name;
	DragDropOp->Template = InParameters.Template;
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
