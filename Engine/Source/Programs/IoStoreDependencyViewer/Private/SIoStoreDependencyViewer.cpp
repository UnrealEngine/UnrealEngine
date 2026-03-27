// Copyright Epic Games, Inc. All Rights Reserved.

#include "SIoStoreDependencyViewer.h"
#include "IoStoreDependencyViewer.h"
#include "SDependencyGraphPanel.h"
#include "SCloudDownloadDialog.h"
#include "IoStoreReaderAdapter.h"
#include "IoStoreReaderZenBuild.h"
#include "Containers/Ticker.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Misc/MessageDialog.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/LargeMemoryReader.h"
#include "IO/IoStore.h"
#include "IO/IoDispatcher.h"
#include "IO/IoContainerMeta.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Tasks/Task.h"

#define LOCTEXT_NAMESPACE "IoStoreDependencyViewer"

void SIoStoreDependencyViewer::Construct(const FArguments& InArgs)
{
	FString InitialPath = InArgs._InitialPath;

	// Initialize graph view mode options
	GraphViewModeOptions.Add(MakeShared<FString>(TEXT("Selected Asset Dependencies")));
	GraphViewModeOptions.Add(MakeShared<FString>(TEXT("All Assets")));
	GraphViewModeOptions.Add(MakeShared<FString>(TEXT("Container Dependencies")));

	ChildSlot
	[
		SNew(SVerticalBox)

		// Menu bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("LoadDirectory", "Load Directory"))
				.ToolTipText(LOCTEXT("LoadDirectoryTooltip", "Load IoStore containers from a cooked build directory"))
				.OnClicked(this, &SIoStoreDependencyViewer::OnLoadDirectoryClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Refresh", "Refresh"))
				.OnClicked(this, &SIoStoreDependencyViewer::OnRefreshClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Clear", "Clear"))
				.OnClicked(this, &SIoStoreDependencyViewer::OnClearClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("CloudDownload", "Cloud Download"))
				.ToolTipText(LOCTEXT("CloudDownloadTooltip", "Download builds from cloud storage"))
				.OnClicked(this, &SIoStoreDependencyViewer::OnCloudDownloadClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(16.0f, 2.0f, 2.0f, 2.0f)  // Extra left padding for separation
			[
				SNew(SButton)
				.Text(LOCTEXT("NavigateBack", "<"))
				.ToolTipText(LOCTEXT("NavigateBackTooltip", "Go to previous asset"))
				.OnClicked(this, &SIoStoreDependencyViewer::OnNavigateBackClicked)
				.IsEnabled(this, &SIoStoreDependencyViewer::CanNavigateBack)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("NavigateForward", ">"))
				.ToolTipText(LOCTEXT("NavigateForwardTooltip", "Go to next asset"))
				.OnClicked(this, &SIoStoreDependencyViewer::OnNavigateForwardClicked)
				.IsEnabled(this, &SIoStoreDependencyViewer::CanNavigateForward)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Right)
			.Padding(2.0f)
			[
				SAssignNew(StatusText, STextBlock)
				.Text(LOCTEXT("ReadyStatus", "Ready - Load a directory containing .utoc/.uondemandtoc files"))
			]
		]

		// Main content area
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)

			// Left panel: Asset list with search
			+ SSplitter::Slot()
			.Value(0.25f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SAssignNew(SearchBox, SSearchBox)
						.HintText(LOCTEXT("SearchHint", "Search by name, chunk ID, or package ID..."))
						.OnTextChanged(this, &SIoStoreDependencyViewer::OnSearchTextChanged)
					]
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(4.0f)
					[
						SAssignNew(AssetListView, SListView<TSharedPtr<FIoStoreAssetInfo>>)
						.ListItemsSource(&FilteredAssets)
						.OnGenerateRow(this, &SIoStoreDependencyViewer::OnGenerateRowForAssetList)
						.OnSelectionChanged(this, &SIoStoreDependencyViewer::OnAssetListSelectionChanged)
						.SelectionMode(ESelectionMode::Single)
					]
				]
			]

			// Middle panel: Asset info and dependencies
			+ SSplitter::Slot()
			.Value(0.35f)
			[
				SNew(SVerticalBox)

				// Asset info section
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(8.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(LOCTEXT("AssetInfoHeader", "Asset Information"))
							.Font(FAppStyle::GetFontStyle("BoldFont"))
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(0.0f, 4.0f, 0.0f, 0.0f)
						[
							SAssignNew(AssetInfoText, STextBlock)
							.Text(LOCTEXT("NoAssetSelected", "Select an asset to view details"))
							.AutoWrapText(true)
						]
					]
				]

				// Referencers section
				+ SVerticalBox::Slot()
				.FillHeight(0.33f)
				.Padding(4.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(4.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(4.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ReferencersHeader", "Referencers (Assets that depend on this)"))
							.Font(FAppStyle::GetFontStyle("BoldFont"))
						]
						+ SVerticalBox::Slot()
						.FillHeight(1.0f)
						[
							SAssignNew(ReferencersListView, SListView<TSharedPtr<FAssetDependency>>)
							.ListItemsSource(&CurrentReferencers)
							.OnGenerateRow(this, &SIoStoreDependencyViewer::OnGenerateRowForDependencyList)
							.OnSelectionChanged(this, &SIoStoreDependencyViewer::OnDependencyListSelectionChanged)
							.SelectionMode(ESelectionMode::Single)
							.OnContextMenuOpening(this, &SIoStoreDependencyViewer::OnReferencersContextMenuOpening)
						]
					]
				]

				// Hard dependencies section
				+ SVerticalBox::Slot()
				.FillHeight(0.33f)
				.Padding(4.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(4.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(4.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("HardDepsHeader", "Hard Dependencies"))
							.Font(FAppStyle::GetFontStyle("BoldFont"))
						]
						+ SVerticalBox::Slot()
						.FillHeight(1.0f)
						[
							SAssignNew(HardDependenciesListView, SListView<TSharedPtr<FAssetDependency>>)
							.ListItemsSource(&CurrentHardDependencies)
							.OnGenerateRow(this, &SIoStoreDependencyViewer::OnGenerateRowForDependencyList)
							.OnSelectionChanged(this, &SIoStoreDependencyViewer::OnDependencyListSelectionChanged)
							.SelectionMode(ESelectionMode::Single)
							.OnContextMenuOpening(this, &SIoStoreDependencyViewer::OnHardDepsContextMenuOpening)
						]
					]
				]

				// Soft dependencies section
				+ SVerticalBox::Slot()
				.FillHeight(0.33f)
				.Padding(4.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(4.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(4.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("SoftDepsHeader", "Soft Dependencies"))
							.Font(FAppStyle::GetFontStyle("BoldFont"))
						]
						+ SVerticalBox::Slot()
						.FillHeight(1.0f)
						[
							SAssignNew(SoftDependenciesListView, SListView<TSharedPtr<FAssetDependency>>)
							.ListItemsSource(&CurrentSoftDependencies)
							.OnGenerateRow(this, &SIoStoreDependencyViewer::OnGenerateRowForDependencyList)
							.OnSelectionChanged(this, &SIoStoreDependencyViewer::OnDependencyListSelectionChanged)
							.SelectionMode(ESelectionMode::Single)
							.OnContextMenuOpening(this, &SIoStoreDependencyViewer::OnSoftDepsContextMenuOpening)
						]
					]
				]
			]

			// Right panel: Dependency graph with depth control
			+ SSplitter::Slot()
			.Value(0.4f)
			[
				SNew(SVerticalBox)

				// Graph depth control and toolbar - first row
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f, 4.0f, 4.0f, 2.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ViewModeLabel", "View:"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.0f, 0.0f)
					[
						SAssignNew(GraphViewModeComboBox, SComboBox<TSharedPtr<FString>>)
						.OptionsSource(&GraphViewModeOptions)
						.OnGenerateWidget(this, &SIoStoreDependencyViewer::OnGenerateGraphViewModeWidget)
						.OnSelectionChanged(this, &SIoStoreDependencyViewer::OnGraphViewModeChanged)
						.Content()
						[
							SNew(STextBlock)
							.Text(this, &SIoStoreDependencyViewer::GetCurrentGraphViewModeText)
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(10.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("DepthLabel", "Graph Depth:"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.0f, 0.0f)
					[
						SNew(SSpinBox<int32>)
						.MinValue(1)
						.MaxValue(10)
						.Value(this, &SIoStoreDependencyViewer::GetCurrentDepth)
						.OnValueChanged(this, &SIoStoreDependencyViewer::OnDepthChanged)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(10.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ReferencerDepthLabel", "Referencer Depth:"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(4.0f, 0.0f)
					[
						SNew(SSpinBox<int32>)
						.MinValue(0)
						.MaxValue(10)
						.Value(this, &SIoStoreDependencyViewer::GetCurrentReferencerDepth)
						.OnValueChanged(this, &SIoStoreDependencyViewer::OnReferencerDepthChanged)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(10.0f, 0.0f)
					[
						SNew(SButton)
						.Text(LOCTEXT("ZoomToFit", "Zoom to Fit"))
						.OnClicked(this, &SIoStoreDependencyViewer::OnZoomToFitClicked)
					]
				]

				// Graph search - second row
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f, 2.0f, 4.0f, 4.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("GraphSearchLabel", "Search:"))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.Padding(4.0f, 0.0f)
					[
						SNew(SSearchBox)
						.HintText(LOCTEXT("GraphSearchHint", "Regex pattern..."))
						.OnTextChanged(this, &SIoStoreDependencyViewer::OnGraphSearchTextChanged)
					]
				]

				// Dependency graph (node-based visualization)
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				.Padding(4.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					.Padding(0.0f)
					[
						SAssignNew(GraphPanel, SDependencyGraphPanel)
					]
				]
			]
		]
	];

	// Auto-load if path specified
	if (!InitialPath.IsEmpty())
	{
		RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateLambda(
			[this, InitialPath](double, float) -> EActiveTimerReturnType
			{
				// Clear all data before initial load
				ClearAllData();

				if (LoadFromDirectory(InitialPath))
				{
					UpdateAssetList();
					StatusText->SetText(FText::FromString(FString::Printf(TEXT("Loaded: %s (%d assets)"),
						*FPaths::GetCleanFilename(InitialPath), AllAssets.Num())));
				}
				return EActiveTimerReturnType::Stop;
			}));
	}
}

SIoStoreDependencyViewer::~SIoStoreDependencyViewer()
{
	// Clear text widgets FIRST to prevent ICU shutdown crash
	if (StatusText.IsValid())
	{
		StatusText->SetText(FText::GetEmpty());
	}
	if (AssetInfoText.IsValid())
	{
		AssetInfoText->SetText(FText::GetEmpty());
	}

	// Clear list views
	if (AssetListView.IsValid())
	{
		AssetListView->ClearSelection();
	}
	if (HardDependenciesListView.IsValid())
	{
		HardDependenciesListView->ClearSelection();
	}
	if (SoftDependenciesListView.IsValid())
	{
		SoftDependenciesListView->ClearSelection();
	}
	if (GraphPanel.IsValid())
	{
		GraphPanel->RebuildGraph(nullptr, TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>(), 0);
	}

	// Clean up resources explicitly before Slate cleanup
	AllAssets.Empty();
	FilteredAssets.Empty();
	CurrentHardDependencies.Empty();
	CurrentSoftDependencies.Empty();
	ChunkIdToAsset.Empty();
	PackageIdToAsset.Empty();
	CurrentSelectedAsset.Reset();

	// Release IoStore readers
	IoStoreReaders.Empty();
	MetaReader.Reset();

	// Clear widget references
	StatusText.Reset();
	AssetInfoText.Reset();
	AssetListView.Reset();
	HardDependenciesListView.Reset();
	SoftDependenciesListView.Reset();
	SearchBox.Reset();
	GraphPanel.Reset();
}

FReply SIoStoreDependencyViewer::OnLoadDirectoryClicked()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		return FReply::Handled();
	}

	FString SelectedDirectory;
	const bool bOpened = DesktopPlatform->OpenDirectoryDialog(
		FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
		TEXT("Select Cooked Build Directory (e.g., .../WindowsClient/FortniteGame/Content/Paks)"),
		TEXT(""),
		SelectedDirectory
	);

	if (bOpened)
	{
		// Clear all data including stale cloud parameters before loading local directory
		ClearAllData();

		// LoadFromDirectory is synchronous with modal progress dialog
		if (LoadFromDirectory(SelectedDirectory))
		{
			UpdateAssetList();
			StatusText->SetText(FText::FromString(FString::Printf(TEXT("Loaded: %s (%d assets)"),
				*FPaths::GetCleanFilename(SelectedDirectory), AllAssets.Num())));
		}
		else
		{
			StatusText->SetText(LOCTEXT("LoadFailed", "Failed to load IoStore containers"));
		}
	}

	return FReply::Handled();
}

FReply SIoStoreDependencyViewer::OnRefreshClicked()
{
	UpdateAssetList();
	StatusText->SetText(FText::FromString(FString::Printf(TEXT("Refreshed - %d assets displayed"), FilteredAssets.Num())));
	return FReply::Handled();
}

FReply SIoStoreDependencyViewer::OnClearClicked()
{
	ClearAllData();
	StatusText->SetText(LOCTEXT("Cleared", "Cleared all data"));
	return FReply::Handled();
}

FReply SIoStoreDependencyViewer::OnCloudDownloadClicked()
{
	// Clear all data BEFORE opening dialog to release file handles
	// This prevents file locking errors when downloading a second build
	ClearAllData();

	// Create cloud download dialog
	TSharedRef<SWindow> CloudDownloadWindow = SNew(SWindow)
		.Title(LOCTEXT("CloudDownloadTitle", "Cloud Download"))
		.ClientSize(FVector2D(800, 600))
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	TSharedRef<SCloudDownloadDialog> CloudDownloadDialog = SNew(SCloudDownloadDialog, CloudDownloadWindow);
	CloudDownloadWindow->SetContent(CloudDownloadDialog);

	FSlateApplication::Get().AddModalWindow(CloudDownloadWindow, FSlateApplication::Get().GetActiveTopLevelWindow());

	// If download was initiated and completed, auto-load the downloaded files
	if (CloudDownloadDialog->WasDownloadInitiated())
	{
		FString DownloadDir = CloudDownloadDialog->GetDownloadDirectory();
		if (!DownloadDir.IsEmpty() && FPaths::DirectoryExists(DownloadDir))
		{
			// Configure cloud build parameters based on whether partial downloads were used
			if (CloudDownloadDialog->WasPartialDownloadUsed())
			{
				UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Configuring zen reader for partial downloads"));
				SetCloudBuildParameters(
					CloudDownloadDialog->GetZenExePath(),
					CloudDownloadDialog->GetOidcExePath(),
					CloudDownloadDialog->GetCloudNamespace(),
					CloudDownloadDialog->GetCloudBucket(),
					CloudDownloadDialog->GetCloudBuildId(),
					CloudDownloadDialog->GetProxyUrl(),
					DownloadDir,  // Base download directory for calculating relative paths
					true  // bUsePartialDownloads
				);
			}
			else
			{
				// Full download - disable partial downloads to use standard FIoStoreReader
				UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Full download - using standard IoStore reader"));
				bUsePartialDownloads = false;
				ZenExePath.Empty();
				OidcExePath.Empty();
			}

			// Give zen.exe time to finish background operations before scanning for files
			// Prevents file sharing violations when zen is moving files to cache
			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Waiting for file system to stabilize..."));
			FPlatformProcess::Sleep(1.0f);

			// Find the directory containing .utoc files (may be in subdirectory)
			FString ActualDir = FindDirectoryWithTocFiles(DownloadDir);
			if (!ActualDir.IsEmpty())
			{
				UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Auto-loading downloaded files from: %s"), *ActualDir);

				// LoadFromDirectory is synchronous with modal progress dialog
				if (LoadFromDirectory(ActualDir))
				{
					UpdateAssetList();
					StatusText->SetText(FText::FromString(FString::Printf(TEXT("Loaded: %s (%d assets)"),
						*FPaths::GetCleanFilename(ActualDir), AllAssets.Num())));
				}
				else
				{
					StatusText->SetText(LOCTEXT("LoadFailed", "Failed to load IoStore containers"));
				}
			}
			else
			{
				UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("No .utoc files found in download directory: %s"), *DownloadDir);
				StatusText->SetText(LOCTEXT("NoTocFiles", "No .utoc files found in download directory"));
			}
		}
	}

	return FReply::Handled();
}

void SIoStoreDependencyViewer::ClearAllData()
{
	// Clear all data arrays
	AllAssets.Empty();
	FilteredAssets.Empty();
	CurrentHardDependencies.Empty();
	CurrentSoftDependencies.Empty();
	CurrentReferencers.Empty();
	CurrentSelectedAsset.Reset();
	ChunkIdToAsset.Empty();
	PackageIdToAsset.Empty();
	PackageIdToReferencers.Empty();
	CurrentSearchText.Empty();

	// Clear navigation history
	NavigationHistory.Empty();
	NavigationHistoryIndex = -1;

	// Close all file handles to release locks
	IoStoreReaders.Empty();
	IoStoreAdapters.Empty();
	MetaReader.Reset();

	// Reset cloud/partial download parameters to prevent stale state
	bUsePartialDownloads = false;
	ZenExePath.Empty();
	OidcExePath.Empty();
	CloudNamespace.Empty();
	CloudBucket.Empty();
	CloudBuildId.Empty();
	CloudProxyUrl.Empty();
	BaseDownloadDirectory.Empty();

	// Clear all UI widgets
	if (AssetListView.IsValid())
	{
		AssetListView->RequestListRefresh();
	}
	if (HardDependenciesListView.IsValid())
	{
		HardDependenciesListView->RequestListRefresh();
	}
	if (SoftDependenciesListView.IsValid())
	{
		SoftDependenciesListView->RequestListRefresh();
	}
	if (ReferencersListView.IsValid())
	{
		ReferencersListView->RequestListRefresh();
	}
	if (SearchBox.IsValid())
	{
		SearchBox->SetText(FText::GetEmpty());
	}
	if (GraphPanel.IsValid())
	{
		GraphPanel->RebuildGraph(nullptr, TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>(), 0);
	}
}

bool SIoStoreDependencyViewer::LoadFromDirectory(const FString& DirectoryPath)
{
	if (!FPaths::DirectoryExists(DirectoryPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Directory does not exist: %s"), *DirectoryPath);
		return false;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading IoStore containers from: %s"), *DirectoryPath);

	// Note: ClearAllData() is called by each caller before LoadFromDirectory()
	// This allows cloud download path to set parameters before loading

	// Load .umeta files first for filename resolution
	LoadMetaData(DirectoryPath);

	// Load standard .utoc containers (shows progress dialog internally)
	LoadStandardContainers(DirectoryPath);

	// Load on-demand .uondemandtoc containers
	LoadOnDemandContainers(DirectoryPath);

	// Resolve dependency names now that all containers are loaded
	ResolveDependencyNames();

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loaded %d total assets/chunks"), AllAssets.Num());

	return AllAssets.Num() > 0;
}

bool SIoStoreDependencyViewer::LoadMetaData(const FString& DirectoryPath)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// Find all .umeta files
	TArray<FString> MetaFiles;
	PlatformFile.FindFilesRecursively(MetaFiles, *DirectoryPath, TEXT(".umeta"));

	if (MetaFiles.Num() == 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("No .umeta files found in %s"), *DirectoryPath);
		return false;
	}

	// Load the first .umeta file found (they usually contain all mappings)
	for (const FString& MetaFile : MetaFiles)
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading metadata from: %s"), *MetaFile);

		TIoStatusOr<FIoContainerMetaReader> MetaResult = FIoContainerMetaReader::Load(MetaFile);
		if (MetaResult.IsOk())
		{
			MetaReader = MakeShared<FIoContainerMetaReader>(MetaResult.ConsumeValueOrDie());
			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Successfully loaded metadata"));
			return true;
		}
		else
		{
			UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("Failed to load metadata from %s: %s"),
				*MetaFile, *MetaResult.Status().ToString());
		}
	}

	return false;
}

bool SIoStoreDependencyViewer::LoadStandardContainers(const FString& DirectoryPath)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// Find all .utoc files
	TArray<FString> TocFiles;
	PlatformFile.FindFilesRecursively(TocFiles, *DirectoryPath, TEXT(".utoc"));

	if (TocFiles.Num() == 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("No .utoc files found in %s"), *DirectoryPath);
		return false;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d .utoc files"), TocFiles.Num());

	// Detect if this is a partial download directory (has .utoc but no .ucas files)
	// If user is trying to load a partial download via "Load Directory" instead of "Cloud Download",
	// show a helpful error instead of crashing
	if (!bUsePartialDownloads || ZenExePath.IsEmpty())
	{
		// Check if any .ucas files exist
		TArray<FString> UcasFiles;
		PlatformFile.FindFilesRecursively(UcasFiles, *DirectoryPath, TEXT(".ucas"));

		// Exclude PartCache directory from the count
		int32 RealUcasFiles = 0;
		for (const FString& UcasFile : UcasFiles)
		{
			if (!UcasFile.Contains(TEXT("PartCache")))
			{
				RealUcasFiles++;
			}
		}

		// If we have .utoc files but no .ucas files (excluding PartCache), this is a partial download
		if (RealUcasFiles == 0 && TocFiles.Num() > 0)
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("This directory appears to contain a partial cloud download (no .ucas files found)."));
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Partial downloads cannot be loaded via 'Load Directory'."));
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Please use 'Cloud Download' to reload this build, or download the full build (uncheck 'Use partial downloads')."));

			// Show error dialog to user
			FText ErrorTitle = FText::FromString(TEXT("Cannot Load Partial Download"));
			FText ErrorMessage = FText::FromString(
				TEXT("This directory contains a partial cloud download (metadata only, no .ucas files).\n\n")
				TEXT("Partial downloads cannot be loaded via 'Load Directory'.\n\n")
				TEXT("Please use 'Cloud Download' to reload this build, or download the full build (uncheck 'Use partial downloads').")
			);
			FMessageDialog::Open(EAppMsgType::Ok, ErrorMessage, ErrorTitle);

			return false;
		}
	}

	// Launch all containers in parallel for massive speedup
	TArray<UE::Tasks::FTask> ContainerTasks;
	FCriticalSection AdaptersLock;  // Protect shared IoStoreAdapters array

	for (const FString& TocFile : TocFiles)
	{
		// Skip this .utoc if a corresponding .uondemandtoc exists (game client behavior)
		FString OnDemandTocPath = FPaths::ChangeExtension(TocFile, TEXT(".uondemandtoc"));
		if (PlatformFile.FileExists(*OnDemandTocPath))
		{
			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Skipping %s (on-demand TOC exists: %s)"),
				*FPaths::GetCleanFilename(TocFile), *FPaths::GetCleanFilename(OnDemandTocPath));
			continue;
		}

		// Launch container loading as async task
		UE::Tasks::FTask Task = UE::Tasks::Launch(TEXT("LoadContainer"), [this, TocFile, DirectoryPath, &AdaptersLock]()
		{
			IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading container: %s"), *TocFile);

			// First, validate the TOC version before attempting to load
			FIoStoreTocResource TocResource;
			FIoStatus TocStatus = FIoStoreTocResource::Read(*TocFile, EIoStoreTocReadOptions::Default, TocResource);

			if (!TocStatus.IsOk())
			{
				UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to read TOC header from %s: %s"),
					*TocFile, *TocStatus.ToString());
				return;
			}

			// Check if the version is compatible
			const uint8 TocVersion = TocResource.Header.Version;
			const uint8 LatestVersion = static_cast<uint8>(EIoStoreTocVersion::Latest);

			if (TocVersion > LatestVersion)
			{
				UE_LOG(LogIoStoreDependencyViewer, Error,
					TEXT("Incompatible IoStore version in %s:\n")
					TEXT("  Container version: %d\n")
					TEXT("  Latest supported version: %d\n")
					TEXT("  This file was created with a newer version of the engine.\n")
					TEXT("  Please use a build from the same or newer branch."),
					*TocFile, TocVersion, LatestVersion);
				return;
			}
			else if (TocVersion < static_cast<uint8>(EIoStoreTocVersion::Initial))
			{
				UE_LOG(LogIoStoreDependencyViewer, Error,
					TEXT("Invalid IoStore version in %s: %d"),
					*TocFile, TocVersion);
				return;
			}

			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  TOC Version: %d (Latest: %d)"), TocVersion, LatestVersion);

			// Version is compatible, proceed with loading
			FString ContainerPath = FPaths::ChangeExtension(TocFile, TEXT(""));
			FString ContainerName = FPaths::GetBaseFilename(TocFile);

			TSharedPtr<FIoStoreReaderAdapter> Adapter;

			if (bUsePartialDownloads && !ZenExePath.IsEmpty())
			{
				// Use zen build reader for on-demand downloads
				// Create a unique PartCache directory for this container
				FString PartCacheDir = FPaths::Combine(DirectoryPath, TEXT("PartCache"), ContainerName);

				UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Using partial downloads (zen build reader)"));
				UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  PartCache: %s"), *PartCacheDir);

				TUniquePtr<FIoStoreReaderZenBuild> ZenReader = MakeUnique<FIoStoreReaderZenBuild>();
				FIoStatus Status = ZenReader->Initialize(
					ContainerPath,
					TMap<FGuid, FAES::FAESKey>(),
					ZenExePath,
					OidcExePath,
					CloudNamespace,
					CloudBucket,
					CloudBuildId,
					CloudProxyUrl,
					BaseDownloadDirectory,
					PartCacheDir
				);

				if (!Status.IsOk())
				{
					// Check if this is an encryption error (expected for DLC/encrypted content without keys)
					if (Status.ToString().Contains(TEXT("Missing decryption key")))
					{
						UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Skipping encrypted container %s (no decryption key available)"),
							*FPaths::GetCleanFilename(TocFile));
					}
					else
					{
						UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("Failed to initialize zen build reader for %s: %s"),
							*TocFile, *Status.ToString());
					}
					return;
				}

				Adapter = MakeShared<FIoStoreReaderAdapter>(MoveTemp(ZenReader));
			}
			else
			{
				// Standard file-based reader
				TUniquePtr<FIoStoreReader> StandardReader = MakeUnique<FIoStoreReader>();
				FIoStatus Status = StandardReader->Initialize(*ContainerPath, TMap<FGuid, FAES::FAESKey>());

				if (!Status.IsOk())
				{
					// Check if this is an encryption error (expected for DLC/encrypted content without keys)
					if (Status.ToString().Contains(TEXT("Missing decryption key")))
					{
						UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Skipping encrypted container %s (no decryption key available)"),
							*FPaths::GetCleanFilename(TocFile));
					}
					else
					{
						UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("Failed to load container %s: %s"),
							*TocFile, *Status.ToString());
					}
					return;
				}

				Adapter = MakeShared<FIoStoreReaderAdapter>(MoveTemp(StandardReader));
			}

			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Container: %s, Chunks: %d"),
				*ContainerName, Adapter->GetChunkCount());

			// Enumerate all chunks in this container
			Adapter->EnumerateChunks([this, &ContainerName](FIoStoreTocChunkInfo&& ChunkInfo)
			{
				TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
				Asset->ChunkId = ChunkInfo.Id;
				Asset->ContainerName = ContainerName;
				Asset->Size = ChunkInfo.Size;
				Asset->CompressedSize = ChunkInfo.CompressedSize;
				Asset->bIsCompressed = ChunkInfo.bIsCompressed;
				Asset->PartitionIndex = ChunkInfo.PartitionIndex;

				// Filename resolution:
				// - Package chunks: resolved later in ResolveDependencyNames() via PackageId lookup
				// - Non-package chunks (bulk data, shaders): use ChunkInfo.FileName or fallback to chunk ID
				// If no filename available, use chunk ID as filename
				if (Asset->FileName.IsEmpty())
				{
					Asset->FileName = ChunkInfo.FileName;
					if (Asset->FileName.IsEmpty())
					{
						Asset->FileName = FString::Printf(TEXT("Chunk_%s"), *LexToString(ChunkInfo.Id));
					}
				}

				// Thread-safe add to shared asset arrays
				{
					FScopeLock Lock(&SharedDataLock);
					AllAssets.Add(Asset);
					ChunkIdToAsset.Add(Asset->ChunkId, Asset);
				}

				return true; // Continue enumeration
			});

		// Try to load and parse the container header for package dependencies
		FIoChunkId ContainerHeaderChunkId = CreateIoChunkId(Adapter->GetContainerId().Value(), 0, EIoChunkType::ContainerHeader);
		TIoStatusOr<FIoBuffer> HeaderBuffer = Adapter->Read(ContainerHeaderChunkId, FIoReadOptions());
		if (HeaderBuffer.IsOk())
		{
			FIoContainerHeader Header;
			FMemoryReaderView HeaderReader(HeaderBuffer.ValueOrDie().GetView());
			HeaderReader << Header;

			// Load soft package references if they exist
			// The default serialization skips them, so we need to manually seek and load
			if (!HeaderReader.IsError() && !HeaderReader.IsCriticalError() && Header.SoftPackageReferencesSerialInfo.Size > 0)
			{
				// Check for integer overflow in offset + size calculation
				const int64 Offset64 = Header.SoftPackageReferencesSerialInfo.Offset;
				const int64 Size64 = Header.SoftPackageReferencesSerialInfo.Size;
				const int64 EndOffset = Offset64 + Size64;
				if (Offset64 >= 0 && Size64 > 0 && EndOffset >= Offset64 && EndOffset <= HeaderReader.TotalSize())
				{
					HeaderReader.Seek(Header.SoftPackageReferencesSerialInfo.Offset);
					HeaderReader << Header.SoftPackageReferences;

					if (!HeaderReader.IsError() && !HeaderReader.IsCriticalError())
					{
						UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Loaded soft package references: %d packages"),
							Header.SoftPackageReferences.PackageIds.Num());
					}
				}
			}

			// Only process header if serialization succeeded
			if (!HeaderReader.IsError() && !HeaderReader.IsCriticalError())
			{
				// Thread-safe processing (modifies PackageIdToAsset and dependency maps)
				FScopeLock Lock(&SharedDataLock);
				ProcessContainerHeader(Header, ContainerName);
				UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("    Container header loaded: %d packages"), Header.PackageIds.Num());
			}
			else
			{
				UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("    Failed to deserialize container header for %s"), *ContainerName);
			}
		}
		else
		{
			UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("    Failed to read container header for %s: %s"),
				*ContainerName, *HeaderBuffer.Status().ToString());
		}

		// Thread-safe add to shared adapters array
		{
			FScopeLock Lock(&AdaptersLock);
			IoStoreAdapters.Add(MoveTemp(Adapter));
		}
		}); // End of lambda

		ContainerTasks.Add(Task);
	} // End of for loop

	// Show modal progress dialog while containers load in parallel
	if (ContainerTasks.Num() > 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading %d containers in parallel..."), ContainerTasks.Num());

		// Create modal progress window
		TSharedRef<SWindow> ProgressWindow = SNew(SWindow)
			.Title(FText::FromString(TEXT("Loading Containers")))
			.ClientSize(FVector2D(400, 100))
			.SupportsMaximize(false)
			.SupportsMinimize(false)
			.IsTopmostWindow(true);

		TSharedPtr<STextBlock> ProgressText;
		ProgressWindow->SetContent(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(20.0f)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			[
				SAssignNew(ProgressText, STextBlock)
				.Text(FText::FromString(FString::Printf(TEXT("Loading containers: 0/%d..."), ContainerTasks.Num())))
			]
		);

		FSlateApplication::Get().AddWindow(ProgressWindow, true);

		// Force window to front and initial paint
		ProgressWindow->BringToFront();
		FSlateApplication::Get().Tick();

		// Pump messages while waiting for tasks to complete
		const int32 TotalTasks = ContainerTasks.Num();
		while (true)
		{
			// Check if all tasks are complete
			bool bAllComplete = true;
			int32 CompletedCount = 0;
			for (const UE::Tasks::FTask& Task : ContainerTasks)
			{
				if (Task.IsCompleted())
				{
					CompletedCount++;
				}
				else
				{
					bAllComplete = false;
				}
			}

			// Update progress text
			if (ProgressText.IsValid())
			{
				ProgressText->SetText(FText::FromString(FString::Printf(
					TEXT("Loading containers: %d/%d..."), CompletedCount, TotalTasks)));
			}

			if (bAllComplete)
			{
				break;
			}

			// Full Slate frame update to keep UI responsive and painted
			const float DeltaTime = 0.016f;  // ~60 FPS

			// Tick core ticker (handles any timers)
			FTSTicker::GetCoreTicker().Tick(DeltaTime);

			// Process OS messages
			FSlateApplication::Get().PumpMessages();

			// Tick and draw Slate (internally calls DrawWindows)
			FSlateApplication::Get().Tick();

			FPlatformProcess::Sleep(DeltaTime);
		}

		// Close progress window
		FSlateApplication::Get().RequestDestroyWindow(ProgressWindow);

		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("All containers loaded"));
	}

	return true;
}

bool SIoStoreDependencyViewer::LoadOnDemandContainers(const FString& DirectoryPath)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V1;
	using FChunkEntry = UE::IoStore::Serialization::V1::FOnDemandChunkEntry;

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// Find all .uondemandtoc files
	TArray<FString> OnDemandTocFiles;
	PlatformFile.FindFilesRecursively(OnDemandTocFiles, *DirectoryPath, TEXT(".uondemandtoc"));

	if (OnDemandTocFiles.Num() == 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("No .uondemandtoc files found"));
		return false;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Found %d .uondemandtoc files"), OnDemandTocFiles.Num());

	// Launch all on-demand TOCs in parallel
	TArray<UE::Tasks::FTask> OnDemandTasks;

	for (const FString& TocFile : OnDemandTocFiles)
	{
		UE::Tasks::FTask Task = UE::Tasks::Launch(TEXT("LoadOnDemandTOC"), [this, TocFile, DirectoryPath]()
		{
			IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading on-demand TOC: %s"), *TocFile);

		// Use FOnDemandTocReader which handles the new serialization format
		TIoStatusOr<FOnDemandTocReader> MaybeReader = FOnDemandTocReader::Read(TocFile);
		if (!MaybeReader.IsOk())
		{
			UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("Failed to load on-demand TOC %s: %s"),
				*TocFile, *MaybeReader.Status().ToString());
			return;
		}

		FOnDemandTocReader Reader = MaybeReader.ConsumeValueOrDie();
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("On-demand TOC loaded: %d containers"), Reader.Containers().Num());

		// Process each container in the TOC
		for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
		{
			FOnDemandTocStorage Storage;
			TIoStatusOr<FOnDemandContainerTocView> MaybeContainerView =
				Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);

			if (!MaybeContainerView.IsOk())
			{
				UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("Failed to read container: %s"),
					*MaybeContainerView.Status().ToString());
				continue;
			}

			FOnDemandContainerTocView ContainerView = MaybeContainerView.ConsumeValueOrDie();
			FString ContainerName = FString(ContainerView.Header.ContainerName());

			UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  Container: %s (chunks: %d)"),
				*ContainerName, ContainerView.ChunkIds.Num());

			// Validate parallel arrays before iteration
			if (ContainerView.ChunkIds.Num() != ContainerView.ChunkEntries.Num())
			{
				UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("  Container %s has mismatched ChunkIds (%d) and ChunkEntries (%d) counts"),
					*ContainerName, ContainerView.ChunkIds.Num(), ContainerView.ChunkEntries.Num());
				continue;
			}

			// Add chunks from this container FIRST
			for (int32 Idx = 0; Idx < ContainerView.ChunkIds.Num(); ++Idx)
			{
				const FIoChunkId& ChunkId = ContainerView.ChunkIds[Idx];
				const FChunkEntry& ChunkEntry = ContainerView.ChunkEntries[Idx];

				TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
				Asset->ChunkId = ChunkId;
				Asset->ContainerName = ContainerName;
				Asset->Size = ChunkEntry.RawSize;
				Asset->CompressedSize = ChunkEntry.EncodedSize;
				Asset->bIsCompressed = (ChunkEntry.RawSize != ChunkEntry.EncodedSize);

				// Try to resolve filename from metadata
				if (MetaReader.IsValid())
				{
					TUtf8StringBuilder<256> FilenameBuilder;
					FUtf8StringView ResolvedContainerName;
					FUtf8StringView Filename = MetaReader->GetFilename(ChunkId, FilenameBuilder, ResolvedContainerName);
					if (!Filename.IsEmpty())
					{
						Asset->FileName = FString(Filename);
					}
				}

				// Fallback to chunk ID
				if (Asset->FileName.IsEmpty())
				{
					Asset->FileName = FString::Printf(TEXT("Chunk_%s"), *LexToString(ChunkId));
				}

				// Thread-safe add to shared asset arrays
				{
					FScopeLock Lock(&SharedDataLock);
					AllAssets.Add(Asset);
					ChunkIdToAsset.Add(Asset->ChunkId, Asset);
				}
			}

			// THEN deserialize the container header to get dependency information
			FIoBuffer ContainerHeaderData;

			if (ContainerView.ContainerHeaderChunk.GetSize() > 0)
			{
				// Container header is embedded in the TOC
				ContainerHeaderData = ContainerView.ContainerHeaderChunk;
			}
			else if (bUsePartialDownloads && !ZenExePath.IsEmpty())
			{
				// Container header not embedded - try to fetch it as a chunk using zen reader
				// Check if there's a corresponding .utoc file for this on-demand container
				FString ContainerTocPath = FPaths::Combine(DirectoryPath, ContainerName + TEXT(".utoc"));
				if (PlatformFile.FileExists(*ContainerTocPath))
				{
					UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("    Fetching container header chunk from zen for %s"), *ContainerName);

					// Create a temporary zen reader to fetch the container header
					FString ContainerPath = FPaths::ChangeExtension(ContainerTocPath, TEXT(""));
					FString TempPartCacheDir = FPaths::Combine(DirectoryPath, TEXT("PartCache"), ContainerName);

					TUniquePtr<FIoStoreReaderZenBuild> TempZenReader = MakeUnique<FIoStoreReaderZenBuild>();
					FIoStatus TempStatus = TempZenReader->Initialize(
						ContainerPath,
						TMap<FGuid, FAES::FAESKey>(),
						ZenExePath,
						OidcExePath,
						CloudNamespace,
						CloudBucket,
						CloudBuildId,
						CloudProxyUrl,
						BaseDownloadDirectory,
						TempPartCacheDir
					);

					if (TempStatus.IsOk())
					{
						FIoChunkId ContainerHeaderChunkId = CreateIoChunkId(ContainerView.Header.ContainerId().Value(), 0, EIoChunkType::ContainerHeader);
						TIoStatusOr<FIoBuffer> HeaderBuffer = TempZenReader->Read(ContainerHeaderChunkId, FIoReadOptions());

						if (HeaderBuffer.IsOk())
						{
							ContainerHeaderData = HeaderBuffer.ConsumeValueOrDie();
							UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("    Successfully fetched container header (%llu bytes)"), ContainerHeaderData.GetSize());
						}
						else
						{
							UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("    Failed to fetch container header: %s"), *HeaderBuffer.Status().ToString());
						}
					}
				}
			}

			if (ContainerHeaderData.GetSize() > 0)
			{
				FLargeMemoryReader Ar(
					ContainerHeaderData.GetData(),
					ContainerHeaderData.GetSize());

				FIoContainerHeader ContainerHeader;
				Ar << ContainerHeader;

				// Load soft package references if they exist
				// The default serialization skips them, so we need to manually seek and load
				if (!Ar.IsError() && !Ar.IsCriticalError() && ContainerHeader.SoftPackageReferencesSerialInfo.Size > 0)
				{
					// Check for integer overflow in offset + size calculation
					const int64 Offset64 = ContainerHeader.SoftPackageReferencesSerialInfo.Offset;
					const int64 Size64 = ContainerHeader.SoftPackageReferencesSerialInfo.Size;
					const int64 EndOffset = Offset64 + Size64;
					if (Offset64 >= 0 && Size64 > 0 && EndOffset >= Offset64 && EndOffset <= Ar.TotalSize())
					{
						Ar.Seek(ContainerHeader.SoftPackageReferencesSerialInfo.Offset);
						Ar << ContainerHeader.SoftPackageReferences;

						if (!Ar.IsError() && !Ar.IsCriticalError())
						{
							UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("    Loaded soft package references: %d packages"),
								ContainerHeader.SoftPackageReferences.PackageIds.Num());
						}
					}
					else
					{
						UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("    Invalid soft package reference offset or size"));
					}
				}

				if (!Ar.IsError() && !Ar.IsCriticalError())
				{
					UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("    Container header loaded: %d packages"),
						ContainerHeader.PackageIds.Num());

					// Process the container header to build package dependencies (thread-safe)
					{
						FScopeLock Lock(&SharedDataLock);
						ProcessContainerHeader(ContainerHeader, ContainerName);
					}
				}
				else
				{
					UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("    Failed to deserialize container header"));
				}
			}
		}
		}); // End of lambda

		OnDemandTasks.Add(Task);
	} // End of for loop

	// Wait for all on-demand TOCs to finish loading in parallel
	if (OnDemandTasks.Num() > 0)
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Waiting for %d on-demand TOCs to load in parallel..."), OnDemandTasks.Num());
		UE::Tasks::Wait(OnDemandTasks);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("All on-demand TOCs loaded"));
	}

	return true;
}

void SIoStoreDependencyViewer::ProcessContainerHeader(const FIoContainerHeader& Header, const FString& ContainerName)
{
	// Build package ID to chunk ID mapping
	for (int32 PackageIndex = 0; PackageIndex < Header.PackageIds.Num(); ++PackageIndex)
	{
		FPackageId PackageId = Header.PackageIds[PackageIndex];

		// Create chunk ID for this package
		FIoChunkId PackageChunkId = CreatePackageDataChunkId(PackageId);

		// Find corresponding asset
		TSharedPtr<FIoStoreAssetInfo>* AssetPtr = ChunkIdToAsset.Find(PackageChunkId);
		if (AssetPtr && AssetPtr->IsValid())
		{
			// Store package ID
			(*AssetPtr)->PackageId = PackageId;

			// Resolve package filename from metadata
			if (MetaReader.IsValid())
			{
				TUtf8StringBuilder<256> FilenameBuilder;
				FUtf8StringView ResolvedContainerName;
				FUtf8StringView Filename = MetaReader->GetFilename(PackageChunkId, FilenameBuilder, ResolvedContainerName);
				if (!Filename.IsEmpty())
				{
					(*AssetPtr)->FileName = FString(Filename);
					(*AssetPtr)->PackageName = FString(Filename);
				}
				else
				{
					// Fallback to PackageId hex string if filename not in metadata
					FString PackageIdString = LexToString(PackageId);
					(*AssetPtr)->FileName = PackageIdString;
					(*AssetPtr)->PackageName = PackageIdString;
				}
			}
			else
			{
				// No metadata available, use PackageId hex string
				FString PackageIdString = LexToString(PackageId);
				(*AssetPtr)->FileName = PackageIdString;
				(*AssetPtr)->PackageName = PackageIdString;
			}

			PackageIdToAsset.Add(PackageId, *AssetPtr);

			// Extract hard dependencies (imported packages) from store entries
			// Bounds check: ensure entire FFilePackageStoreEntry fits in buffer, not just the start offset
			// Avoid integer overflow by checking bounds before multiplication
			const int32 EntrySize = sizeof(FFilePackageStoreEntry);
			if (PackageIndex < INT32_MAX / EntrySize &&
				Header.StoreEntries.Num() >= (PackageIndex + 1) * EntrySize)
			{
				// FFilePackageStoreEntry uses self-relative pointers (TFilePackageStoreEntryCArrayView)
				// so it MUST be accessed in-place via pointer cast, not copied with memcpy
				// The IoStore reader ensures this buffer is properly structured and aligned
				const uint8* EntryPtr = Header.StoreEntries.GetData() + PackageIndex * EntrySize;

				// Verify alignment (FFilePackageStoreEntry requires proper alignment for safe reinterpret_cast)
				// Skip this entry if alignment is incorrect to avoid UB (works in all build configurations)
				if (!IsAligned(EntryPtr, alignof(FFilePackageStoreEntry)))
				{
					UE_LOG(LogIoStoreDependencyViewer, Warning,
						TEXT("Skipping misaligned FFilePackageStoreEntry at %p (expected %d-byte alignment) for package %s"),
						EntryPtr, alignof(FFilePackageStoreEntry), *(*AssetPtr)->PackageName);
					continue;
				}

				const FFilePackageStoreEntry* StoreEntry = reinterpret_cast<const FFilePackageStoreEntry*>(EntryPtr);

				// Add imported packages as hard dependencies
				for (const FPackageId& ImportedPackage : StoreEntry->ImportedPackages)
				{
					FAssetDependency HardDep(ImportedPackage, false);
					// PackageName will be resolved later by ResolveDependencyNames()
					(*AssetPtr)->HardDependencies.Add(HardDep);

					// Build reverse dependency map (referencers)
					FAssetDependency ReverseHardDep(PackageId, false);
					// PackageName will be resolved later by ResolveDependencyNames()
					PackageIdToReferencers.FindOrAdd(ImportedPackage).Add(ReverseHardDep);
				}
			}
		}
	}

	// Extract soft dependencies from soft package references
	if (Header.SoftPackageReferences.bContainsSoftPackageReferences && Header.SoftPackageReferences.PackageIds.Num() > 0)
	{
		// The PackageIndices array contains indices into PackageIds for each package
		// This is stored as a serialized array view for each package
		const uint8* IndicesData = Header.SoftPackageReferences.PackageIndices.GetData();
		int32 CurrentOffset = 0;

		for (int32 PackageIndex = 0; PackageIndex < Header.PackageIds.Num() && CurrentOffset < Header.SoftPackageReferences.PackageIndices.Num(); ++PackageIndex)
		{
			FPackageId PackageId = Header.PackageIds[PackageIndex];
			FIoChunkId PackageChunkId = CreatePackageDataChunkId(PackageId);

			// Read the array view header (num + offset) for this package
			// CRITICAL: Must advance CurrentOffset for EVERY package, not just packages we have assets for
			// Otherwise offset becomes desynchronized and we read wrong data for subsequent packages
			// Check for integer overflow before addition
			const int32 HeaderSize = sizeof(uint32) * 2;
			if (CurrentOffset <= Header.SoftPackageReferences.PackageIndices.Num() - HeaderSize)
			{
				// Use memcpy to avoid alignment/aliasing undefined behavior
				uint32 ArrayHeader[2];
				FMemory::Memcpy(ArrayHeader, IndicesData + CurrentOffset, sizeof(uint32) * 2);
				uint32 NumSoftRefs = ArrayHeader[0];
				uint32 OffsetToData = ArrayHeader[1];

				// Only process soft refs if we have an asset for this package
				TSharedPtr<FIoStoreAssetInfo>* AssetPtr = ChunkIdToAsset.Find(PackageChunkId);
				if (AssetPtr && AssetPtr->IsValid())
				{
					// Check for integer overflow before addition
					const int64 RequiredSize = (int64)OffsetToData + (int64)NumSoftRefs * sizeof(uint32);
					if (NumSoftRefs > 0 && RequiredSize >= 0 && CurrentOffset <= Header.SoftPackageReferences.PackageIndices.Num() - RequiredSize)
					{
						// Read soft ref indices using memcpy for alignment safety
						for (uint32 i = 0; i < NumSoftRefs; ++i)
						{
							uint32 RefIndex;
							FMemory::Memcpy(&RefIndex, IndicesData + CurrentOffset + OffsetToData + i * sizeof(uint32), sizeof(uint32));

							if (RefIndex < (uint32)Header.SoftPackageReferences.PackageIds.Num())
							{
								FPackageId SoftRefPackageId = Header.SoftPackageReferences.PackageIds[RefIndex];
								FAssetDependency SoftDep(SoftRefPackageId, true);
								// PackageName will be resolved later by ResolveDependencyNames()
								(*AssetPtr)->SoftDependencies.Add(SoftDep);

								// Build reverse dependency map (referencers)
								FAssetDependency ReverseSoftDep(PackageId, true);
								// PackageName will be resolved later by ResolveDependencyNames()
								PackageIdToReferencers.FindOrAdd(SoftRefPackageId).Add(ReverseSoftDep);
							}
						}
					}
				}

				// CRITICAL: Always advance offset, even if we don't have an asset for this package
				// Each package has a header in the packed data that must be skipped
				CurrentOffset += sizeof(uint32) * 2;
			}
		}
	}
}

void SIoStoreDependencyViewer::ResolveDependencyNames()
{
	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Resolving dependency names..."));

	int32 ResolvedCount = 0;
	int32 TotalDeps = 0;

	// Iterate through all assets and resolve their dependency names
	for (TSharedPtr<FIoStoreAssetInfo>& Asset : AllAssets)
	{
		// Resolve hard dependency names
		for (FAssetDependency& HardDep : Asset->HardDependencies)
		{
			TotalDeps++;

			// Try to find the dependency in PackageIdToAsset
			TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = PackageIdToAsset.Find(HardDep.PackageId);
			if (DepAssetPtr && DepAssetPtr->IsValid())
			{
				HardDep.PackageName = (*DepAssetPtr)->FileName;
				ResolvedCount++;
			}
			else if (MetaReader.IsValid())
			{
				// Try to get filename from metadata
				TUtf8StringBuilder<256> FilenameBuilder;
				FUtf8StringView ResolvedContainerName;
				FIoChunkId PackageChunkId = CreatePackageDataChunkId(HardDep.PackageId);
				FUtf8StringView Filename = MetaReader->GetFilename(PackageChunkId, FilenameBuilder, ResolvedContainerName);
				if (!Filename.IsEmpty())
				{
					HardDep.PackageName = FString(Filename);
					ResolvedCount++;
				}
				else
				{
					// Fallback: use hex PackageId string for unresolved dependencies
					HardDep.PackageName = LexToString(HardDep.PackageId);
				}
			}
			else
			{
				// Fallback: use hex PackageId string for unresolved dependencies
				HardDep.PackageName = LexToString(HardDep.PackageId);
			}
		}

		// Resolve soft dependency names
		for (FAssetDependency& SoftDep : Asset->SoftDependencies)
		{
			TotalDeps++;

			// Try to find the dependency in PackageIdToAsset
			TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = PackageIdToAsset.Find(SoftDep.PackageId);
			if (DepAssetPtr && DepAssetPtr->IsValid())
			{
				SoftDep.PackageName = (*DepAssetPtr)->FileName;
				ResolvedCount++;
			}
			else if (MetaReader.IsValid())
			{
				// Try to get filename from metadata
				TUtf8StringBuilder<256> FilenameBuilder;
				FUtf8StringView ResolvedContainerName;
				FIoChunkId PackageChunkId = CreatePackageDataChunkId(SoftDep.PackageId);
				FUtf8StringView Filename = MetaReader->GetFilename(PackageChunkId, FilenameBuilder, ResolvedContainerName);
				if (!Filename.IsEmpty())
				{
					SoftDep.PackageName = FString(Filename);
					ResolvedCount++;
				}
				else
				{
					// Fallback: use hex PackageId string for unresolved dependencies
					SoftDep.PackageName = LexToString(SoftDep.PackageId);
				}
			}
			else
			{
				// Fallback: use hex PackageId string for unresolved dependencies
				SoftDep.PackageName = LexToString(SoftDep.PackageId);
			}
		}
	}

	// Also resolve names in the reverse dependency map (referencers)
	for (auto& Pair : PackageIdToReferencers)
	{
		for (FAssetDependency& Referencer : Pair.Value)
		{
			TSharedPtr<FIoStoreAssetInfo>* RefAssetPtr = PackageIdToAsset.Find(Referencer.PackageId);
			if (RefAssetPtr && RefAssetPtr->IsValid())
			{
				Referencer.PackageName = (*RefAssetPtr)->FileName;
			}
			else if (MetaReader.IsValid())
			{
				TUtf8StringBuilder<256> FilenameBuilder;
				FUtf8StringView ResolvedContainerName;
				FIoChunkId PackageChunkId = CreatePackageDataChunkId(Referencer.PackageId);
				FUtf8StringView Filename = MetaReader->GetFilename(PackageChunkId, FilenameBuilder, ResolvedContainerName);
				if (!Filename.IsEmpty())
				{
					Referencer.PackageName = FString(Filename);
				}
				else
				{
					// Fallback: use hex PackageId string for unresolved referencers
					Referencer.PackageName = LexToString(Referencer.PackageId);
				}
			}
			else
			{
				// Fallback: use hex PackageId string for unresolved referencers
				Referencer.PackageName = LexToString(Referencer.PackageId);
			}
		}
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Resolved %d out of %d dependency names (%.1f%%)"),
		ResolvedCount, TotalDeps, TotalDeps > 0 ? (100.0f * ResolvedCount / TotalDeps) : 0.0f);
}

void SIoStoreDependencyViewer::UpdateAssetList()
{
	FilteredAssets.Empty();

	if (CurrentSearchText.IsEmpty())
	{
		FilteredAssets = AllAssets;
	}
	else
	{
		for (const TSharedPtr<FIoStoreAssetInfo>& Asset : AllAssets)
		{
			bool bMatches = false;

			// Search by filename
			if (Asset->FileName.Contains(CurrentSearchText))
			{
				bMatches = true;
			}
			// Search by container name
			else if (Asset->ContainerName.Contains(CurrentSearchText))
			{
				bMatches = true;
			}
			// Search by chunk ID
			else if (LexToString(Asset->ChunkId).Contains(CurrentSearchText))
			{
				bMatches = true;
			}
			// Search by package ID
			else if (Asset->PackageId.IsValid() && LexToString(Asset->PackageId).Contains(CurrentSearchText))
			{
				bMatches = true;
			}
			// Search by package name
			else if (!Asset->PackageName.IsEmpty() && Asset->PackageName.Contains(CurrentSearchText))
			{
				bMatches = true;
			}
			// Search by tags
			else
			{
				for (const FString& AssetTag : Asset->Tags)
				{
					if (AssetTag.Contains(CurrentSearchText))
					{
						bMatches = true;
						break;
					}
				}
			}

			if (bMatches)
			{
				FilteredAssets.Add(Asset);
			}
		}
	}

	if (AssetListView.IsValid())
	{
		AssetListView->RequestListRefresh();
	}
}

void SIoStoreDependencyViewer::UpdateAssetInfoPanel(TSharedPtr<FIoStoreAssetInfo> AssetInfo)
{
	if (!AssetInfo.IsValid())
	{
		AssetInfoText->SetText(LOCTEXT("NoAssetSelected", "Select an asset to view details"));
		CurrentHardDependencies.Empty();
		CurrentSoftDependencies.Empty();
		CurrentReferencers.Empty();

		if (HardDependenciesListView.IsValid())
		{
			HardDependenciesListView->RequestListRefresh();
		}
		if (SoftDependenciesListView.IsValid())
		{
			SoftDependenciesListView->RequestListRefresh();
		}
		if (ReferencersListView.IsValid())
		{
			ReferencersListView->RequestListRefresh();
		}
		return;
	}

	// Get referencers count
	int32 ReferencersCount = 0;
	if (AssetInfo->PackageId.IsValid())
	{
		if (const TArray<FAssetDependency>* Referencers = PackageIdToReferencers.Find(AssetInfo->PackageId))
		{
			ReferencersCount = Referencers->Num();
		}
	}

	// Build info text
	FString InfoString = FString::Printf(
		TEXT("File: %s\n")
		TEXT("Container: %s\n")
		TEXT("Package ID: %s\n")
		TEXT("Chunk ID: %s\n")
		TEXT("Size: %llu bytes (%.2f MB)\n")
		TEXT("Compressed: %llu bytes (%.2f MB)\n")
		TEXT("Compression: %s\n")
		TEXT("Partition: %d\n")
		TEXT("Hard Dependencies: %d\n")
		TEXT("Soft Dependencies: %d\n")
		TEXT("Referencers: %d"),
		*AssetInfo->FileName,
		*AssetInfo->ContainerName,
		AssetInfo->PackageId.IsValid() ? *LexToString(AssetInfo->PackageId) : TEXT("N/A"),
		*LexToString(AssetInfo->ChunkId),
		AssetInfo->Size,
		AssetInfo->Size / (1024.0 * 1024.0),
		AssetInfo->CompressedSize,
		AssetInfo->CompressedSize / (1024.0 * 1024.0),
		AssetInfo->bIsCompressed ? TEXT("Yes") : TEXT("No"),
		AssetInfo->PartitionIndex,
		AssetInfo->HardDependencies.Num(),
		AssetInfo->SoftDependencies.Num(),
		ReferencersCount
	);

	AssetInfoText->SetText(FText::FromString(InfoString));

	// Update dependency lists (convert to shared pointers)
	CurrentHardDependencies.Empty();
	for (const FAssetDependency& Dep : AssetInfo->HardDependencies)
	{
		CurrentHardDependencies.Add(MakeShared<FAssetDependency>(Dep));
	}

	CurrentSoftDependencies.Empty();
	for (const FAssetDependency& Dep : AssetInfo->SoftDependencies)
	{
		CurrentSoftDependencies.Add(MakeShared<FAssetDependency>(Dep));
	}

	// Update referencers list
	CurrentReferencers.Empty();
	if (AssetInfo->PackageId.IsValid())
	{
		if (const TArray<FAssetDependency>* Referencers = PackageIdToReferencers.Find(AssetInfo->PackageId))
		{
			for (const FAssetDependency& Ref : *Referencers)
			{
				CurrentReferencers.Add(MakeShared<FAssetDependency>(Ref));
			}
		}
	}

	if (HardDependenciesListView.IsValid())
	{
		HardDependenciesListView->RequestListRefresh();
	}
	if (SoftDependenciesListView.IsValid())
	{
		SoftDependenciesListView->RequestListRefresh();
	}
	if (ReferencersListView.IsValid())
	{
		ReferencersListView->RequestListRefresh();
	}
}

void SIoStoreDependencyViewer::BuildDependencyGraph(TSharedPtr<FIoStoreAssetInfo> RootAsset)
{
	if (!GraphPanel.IsValid())
	{
		return;
	}

	switch (CurrentGraphViewMode)
	{
	case EGraphViewMode::SelectedAssetDependencies:
		if (RootAsset.IsValid())
		{
			// Set referencer map BEFORE RebuildGraph so CreateReferencerNodes() can use it
			GraphPanel->SetReferencerMap(PackageIdToReferencers);
			GraphPanel->RebuildGraph(RootAsset, PackageIdToAsset, CurrentTreeDepth, CurrentReferencerDepth);
		}
		break;

	case EGraphViewMode::AllAssets:
		GraphPanel->RebuildGraphAllAssets(FilteredAssets, CurrentSelectedAsset);
		break;

	case EGraphViewMode::ContainerDependencies:
		GraphPanel->RebuildGraphContainers(AllAssets);
		break;
	}
}


TSharedPtr<FIoStoreAssetInfo> SIoStoreDependencyViewer::FindAssetByPackageId(const FPackageId& PackageId)
{
	TSharedPtr<FIoStoreAssetInfo>* Found = PackageIdToAsset.Find(PackageId);
	return Found ? *Found : nullptr;
}

TSharedPtr<FIoStoreAssetInfo> SIoStoreDependencyViewer::FindAssetByChunkId(const FIoChunkId& ChunkId)
{
	TSharedPtr<FIoStoreAssetInfo>* Found = ChunkIdToAsset.Find(ChunkId);
	return Found ? *Found : nullptr;
}

TSharedPtr<SWidget> SIoStoreDependencyViewer::OnReferencersContextMenuOpening()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyReferencers", "Copy"),
		LOCTEXT("CopyReferencersTooltip", "Copy referencers to clipboard"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SIoStoreDependencyViewer::CopyReferencersToClipboard))
	);

	return MenuBuilder.MakeWidget();
}

TSharedPtr<SWidget> SIoStoreDependencyViewer::OnHardDepsContextMenuOpening()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyHardDeps", "Copy"),
		LOCTEXT("CopyHardDepsTooltip", "Copy hard dependencies to clipboard"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SIoStoreDependencyViewer::CopyHardDepsToClipboard))
	);

	return MenuBuilder.MakeWidget();
}

TSharedPtr<SWidget> SIoStoreDependencyViewer::OnSoftDepsContextMenuOpening()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopySoftDeps", "Copy"),
		LOCTEXT("CopySoftDepsTooltip", "Copy soft dependencies to clipboard"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SIoStoreDependencyViewer::CopySoftDepsToClipboard))
	);

	return MenuBuilder.MakeWidget();
}

void SIoStoreDependencyViewer::CopyReferencersToClipboard()
{
	FString TextToCopy;
	for (const TSharedPtr<FAssetDependency>& Dep : CurrentReferencers)
	{
		if (Dep.IsValid())
		{
			TextToCopy += FString::Printf(TEXT("%s (%s)%s\n"),
				*Dep->PackageName,
				Dep->bIsSoftReference ? TEXT("Soft") : TEXT("Hard"),
				TEXT(""));
		}
	}

	if (!TextToCopy.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*TextToCopy);
	}
}

void SIoStoreDependencyViewer::CopyHardDepsToClipboard()
{
	FString TextToCopy;
	for (const TSharedPtr<FAssetDependency>& Dep : CurrentHardDependencies)
	{
		if (Dep.IsValid())
		{
			TextToCopy += FString::Printf(TEXT("%s\n"), *Dep->PackageName);
		}
	}

	if (!TextToCopy.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*TextToCopy);
	}
}

void SIoStoreDependencyViewer::CopySoftDepsToClipboard()
{
	FString TextToCopy;
	for (const TSharedPtr<FAssetDependency>& Dep : CurrentSoftDependencies)
	{
		if (Dep.IsValid())
		{
			TextToCopy += FString::Printf(TEXT("%s\n"), *Dep->PackageName);
		}
	}

	if (!TextToCopy.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*TextToCopy);
	}
}

FString SIoStoreDependencyViewer::FindDirectoryWithTocFiles(const FString& RootDirectory)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// First check if the root directory itself contains .utoc files
	TArray<FString> TocFiles;
	PlatformFile.FindFilesRecursively(TocFiles, *RootDirectory, TEXT(".utoc"));

	if (TocFiles.Num() > 0)
	{
		// Return the directory of the first .utoc file found
		return FPaths::GetPath(TocFiles[0]);
	}

	// If no .utoc files found, check for .uondemandtoc files
	TArray<FString> OnDemandTocFiles;
	PlatformFile.FindFilesRecursively(OnDemandTocFiles, *RootDirectory, TEXT(".uondemandtoc"));

	if (OnDemandTocFiles.Num() > 0)
	{
		// Return the directory of the first .uondemandtoc file found
		return FPaths::GetPath(OnDemandTocFiles[0]);
	}

	// No TOC files found
	return FString();
}


TSharedRef<ITableRow> SIoStoreDependencyViewer::OnGenerateRowForAssetList(TSharedPtr<FIoStoreAssetInfo> AssetInfo, const TSharedRef<STableViewBase>& OwnerTable)
{
	FString SizeStr = FString::Printf(TEXT("%.2f MB"), AssetInfo->Size / (1024.0 * 1024.0));

	return SNew(STableRow<TSharedPtr<FIoStoreAssetInfo>>, OwnerTable)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(FText::FromString(AssetInfo->FileName))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(FText::FromString(FString::Printf(TEXT("%s | %s"), *AssetInfo->ContainerName, *SizeStr)))
				.Font(FAppStyle::GetFontStyle("SmallFont"))
				.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f))
			]
		];
}

void SIoStoreDependencyViewer::OnAssetListSelectionChanged(TSharedPtr<FIoStoreAssetInfo> AssetInfo, ESelectInfo::Type SelectInfo)
{
	CurrentSelectedAsset = AssetInfo;

	// Add to navigation history if this is a user-initiated selection (not during back/forward navigation)
	if (AssetInfo.IsValid() && SelectInfo != ESelectInfo::Direct && !bIsNavigating)
	{
		// Remove any forward history
		if (NavigationHistoryIndex >= 0 && NavigationHistoryIndex < NavigationHistory.Num() - 1)
		{
			NavigationHistory.RemoveAt(NavigationHistoryIndex + 1, NavigationHistory.Num() - NavigationHistoryIndex - 1);
		}

		// Add to history
		NavigationHistory.Add(AssetInfo);
		NavigationHistoryIndex = NavigationHistory.Num() - 1;

		// Limit history size to 50 items
		if (NavigationHistory.Num() > 50)
		{
			NavigationHistory.RemoveAt(0);
			NavigationHistoryIndex--;
		}
	}

	if (AssetInfo.IsValid())
	{
		UpdateAssetInfoPanel(AssetInfo);
		BuildDependencyGraph(AssetInfo);
		StatusText->SetText(FText::FromString(FString::Printf(TEXT("Selected: %s"), *AssetInfo->FileName)));
	}
	else
	{
		UpdateAssetInfoPanel(nullptr);
		if (GraphPanel.IsValid())
		{
			GraphPanel->RebuildGraph(nullptr, TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>(), 0);
		}
	}
}

TSharedRef<ITableRow> SIoStoreDependencyViewer::OnGenerateRowForDependencyList(TSharedPtr<FAssetDependency> Dependency, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (!Dependency.IsValid())
	{
		return SNew(STableRow<TSharedPtr<FAssetDependency>>, OwnerTable)
			[
				SNew(STextBlock).Text(LOCTEXT("InvalidDep", "Invalid Dependency"))
			];
	}

	TSharedPtr<FIoStoreAssetInfo> DepAsset = FindAssetByPackageId(Dependency->PackageId);
	FString DisplayName = DepAsset.IsValid() ? DepAsset->FileName : Dependency->PackageName;

	return SNew(STableRow<TSharedPtr<FAssetDependency>>, OwnerTable)
		[
			SNew(STextBlock)
			.Text(FText::FromString(DisplayName))
			.ToolTipText(FText::FromString(FString::Printf(TEXT("Package ID: %s"), *Dependency->PackageName)))
		];
}

void SIoStoreDependencyViewer::OnDependencyListSelectionChanged(TSharedPtr<FAssetDependency> Dependency, ESelectInfo::Type SelectInfo)
{
	if (!Dependency.IsValid())
	{
		return;
	}

	// Navigate to the dependency in the asset list
	TSharedPtr<FIoStoreAssetInfo> DepAsset = FindAssetByPackageId(Dependency->PackageId);
	if (DepAsset.IsValid() && AssetListView.IsValid())
	{
		// Clear search to ensure asset is visible
		if (!CurrentSearchText.IsEmpty() && SearchBox.IsValid())
		{
			CurrentSearchText.Empty();
			SearchBox->SetText(FText::GetEmpty());
			UpdateAssetList();
		}

		// Navigate to the asset
		AssetListView->SetSelection(DepAsset);
		AssetListView->RequestScrollIntoView(DepAsset);
	}
}

void SIoStoreDependencyViewer::OnDepthChanged(int32 NewDepth)
{
	CurrentTreeDepth = NewDepth;

	// Rebuild graph with new depth if an asset is selected
	if (CurrentSelectedAsset.IsValid())
	{
		BuildDependencyGraph(CurrentSelectedAsset);
	}
}

void SIoStoreDependencyViewer::OnReferencerDepthChanged(int32 NewDepth)
{
	CurrentReferencerDepth = NewDepth;

	// Rebuild graph with new referencer depth if an asset is selected
	if (CurrentSelectedAsset.IsValid())
	{
		BuildDependencyGraph(CurrentSelectedAsset);
	}
}

FReply SIoStoreDependencyViewer::OnZoomToFitClicked()
{
	if (GraphPanel.IsValid())
	{
		GraphPanel->ZoomToFit();
	}
	return FReply::Handled();
}

void SIoStoreDependencyViewer::OnGraphSearchTextChanged(const FText& InText)
{
	if (GraphPanel.IsValid())
	{
		GraphPanel->OnGraphSearchTextChanged(InText);
	}
}

void SIoStoreDependencyViewer::OnGraphViewModeChanged(TSharedPtr<FString> NewMode, ESelectInfo::Type SelectInfo)
{
	if (!NewMode.IsValid())
	{
		return;
	}

	// Map selection to enum
	if (*NewMode == TEXT("Selected Asset Dependencies"))
	{
		CurrentGraphViewMode = EGraphViewMode::SelectedAssetDependencies;
	}
	else if (*NewMode == TEXT("All Assets"))
	{
		CurrentGraphViewMode = EGraphViewMode::AllAssets;
	}
	else if (*NewMode == TEXT("Container Dependencies"))
	{
		CurrentGraphViewMode = EGraphViewMode::ContainerDependencies;
	}

	// Rebuild graph with new mode
	if (CurrentGraphViewMode == EGraphViewMode::SelectedAssetDependencies && CurrentSelectedAsset.IsValid())
	{
		BuildDependencyGraph(CurrentSelectedAsset);
	}
	else if (CurrentGraphViewMode == EGraphViewMode::AllAssets)
	{
		BuildDependencyGraph(nullptr);  // nullptr signals to build all assets view
	}
	else if (CurrentGraphViewMode == EGraphViewMode::ContainerDependencies)
	{
		BuildDependencyGraph(nullptr);  // Build container view
	}
}

TSharedRef<SWidget> SIoStoreDependencyViewer::OnGenerateGraphViewModeWidget(TSharedPtr<FString> InItem)
{
	return SNew(STextBlock).Text(FText::FromString(*InItem));
}

FText SIoStoreDependencyViewer::GetCurrentGraphViewModeText() const
{
	switch (CurrentGraphViewMode)
	{
	case EGraphViewMode::SelectedAssetDependencies:
		return FText::FromString(TEXT("Selected Asset Dependencies"));
	case EGraphViewMode::AllAssets:
		return FText::FromString(TEXT("All Assets"));
	case EGraphViewMode::ContainerDependencies:
		return FText::FromString(TEXT("Container Dependencies"));
	default:
		return FText::FromString(TEXT("Selected Asset Dependencies"));
	}
}

void SIoStoreDependencyViewer::OnSearchTextChanged(const FText& InText)
{
	CurrentSearchText = InText.ToString();
	UpdateAssetList();

	if (FilteredAssets.Num() < AllAssets.Num())
	{
		StatusText->SetText(FText::FromString(FString::Printf(TEXT("Filtered: %d / %d assets"), FilteredAssets.Num(), AllAssets.Num())));
	}
	else
	{
		StatusText->SetText(FText::FromString(FString::Printf(TEXT("%d assets loaded"), AllAssets.Num())));
	}
}

void SIoStoreDependencyViewer::OnSearchModeChanged(int32 NewMode)
{
	SearchMode = NewMode;
	UpdateAssetList();
}

// Navigation history

FReply SIoStoreDependencyViewer::OnNavigateBackClicked()
{
	if (CanNavigateBack())
	{
		NavigationHistoryIndex--;
		TSharedPtr<FIoStoreAssetInfo> Asset = NavigationHistory[NavigationHistoryIndex];
		NavigateToAsset(Asset, false);  // Don't add to history
	}
	return FReply::Handled();
}

FReply SIoStoreDependencyViewer::OnNavigateForwardClicked()
{
	if (CanNavigateForward())
	{
		NavigationHistoryIndex++;
		TSharedPtr<FIoStoreAssetInfo> Asset = NavigationHistory[NavigationHistoryIndex];
		NavigateToAsset(Asset, false);  // Don't add to history
	}
	return FReply::Handled();
}

bool SIoStoreDependencyViewer::CanNavigateBack() const
{
	return NavigationHistoryIndex > 0;
}

bool SIoStoreDependencyViewer::CanNavigateForward() const
{
	return NavigationHistoryIndex >= 0 && NavigationHistoryIndex < NavigationHistory.Num() - 1;
}

void SIoStoreDependencyViewer::NavigateToAsset(TSharedPtr<FIoStoreAssetInfo> Asset, bool bAddToHistory)
{
	if (!Asset.IsValid())
	{
		return;
	}

	// Update history if requested (normal user navigation)
	if (bAddToHistory && !bIsNavigating)
	{
		// Remove any forward history
		if (NavigationHistoryIndex >= 0 && NavigationHistoryIndex < NavigationHistory.Num() - 1)
		{
			NavigationHistory.RemoveAt(NavigationHistoryIndex + 1, NavigationHistory.Num() - NavigationHistoryIndex - 1);
		}

		// Add to history
		NavigationHistory.Add(Asset);
		NavigationHistoryIndex = NavigationHistory.Num() - 1;

		// Limit history size to 50 items
		if (NavigationHistory.Num() > 50)
		{
			NavigationHistory.RemoveAt(0);
			NavigationHistoryIndex--;
		}
	}

	// Navigate (will trigger OnAssetListSelectionChanged)
	bIsNavigating = !bAddToHistory;  // Prevent adding to history during programmatic navigation
	AssetListView->SetSelection(Asset, ESelectInfo::Direct);
	AssetListView->RequestScrollIntoView(Asset);
	bIsNavigating = false;
}

// Loading progress tracking

#undef LOCTEXT_NAMESPACE
