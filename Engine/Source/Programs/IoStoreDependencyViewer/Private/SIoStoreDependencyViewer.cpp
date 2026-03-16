// Copyright Epic Games, Inc. All Rights Reserved.

#include "SIoStoreDependencyViewer.h"
#include "IoStoreDependencyViewer.h"
#include "SDependencyGraphPanel.h"
#include "SCloudDownloadDialog.h"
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

				// Graph depth control and toolbar
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f)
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
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(10.0f, 0.0f)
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
	AllAssets.Empty();
	FilteredAssets.Empty();
	CurrentHardDependencies.Empty();
	CurrentSoftDependencies.Empty();
	CurrentReferencers.Empty();
	ChunkIdToAsset.Empty();
	PackageIdToAsset.Empty();
	PackageIdToReferencers.Empty();
	CurrentSearchText.Empty();
	IoStoreReaders.Empty();
	MetaReader.Reset();

	if (AssetListView.IsValid())
	{
		AssetListView->RequestListRefresh();
	}
	if (SearchBox.IsValid())
	{
		SearchBox->SetText(FText::GetEmpty());
	}
	if (GraphPanel.IsValid())
	{
		GraphPanel->RebuildGraph(nullptr, TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>(), 0);
	}

	StatusText->SetText(LOCTEXT("Cleared", "Cleared all data"));
	return FReply::Handled();
}

FReply SIoStoreDependencyViewer::OnCloudDownloadClicked()
{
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
			// Find the directory containing .utoc files (may be in subdirectory)
			FString ActualDir = FindDirectoryWithTocFiles(DownloadDir);
			if (!ActualDir.IsEmpty())
			{
				UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Auto-loading downloaded files from: %s"), *ActualDir);

				// Use the SAME code path as OnLoadDirectoryClicked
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

bool SIoStoreDependencyViewer::LoadFromDirectory(const FString& DirectoryPath)
{
	if (!FPaths::DirectoryExists(DirectoryPath))
	{
		UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Directory does not exist: %s"), *DirectoryPath);
		return false;
	}

	UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading IoStore containers from: %s"), *DirectoryPath);

	// Clear existing data
	AllAssets.Empty();
	ChunkIdToAsset.Empty();
	PackageIdToAsset.Empty();
	PackageIdToReferencers.Empty();
	IoStoreReaders.Empty();
	MetaReader.Reset();

	// Load .umeta files first for filename resolution
	LoadMetaData(DirectoryPath);

	// Load standard .utoc containers
	LoadStandardContainers(DirectoryPath);

	// Load on-demand .uondemandtoc containers
	LoadOnDemandContainers(DirectoryPath);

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

	// Load each container
	for (const FString& TocFile : TocFiles)
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading container: %s"), *TocFile);

		// First, validate the TOC version before attempting to load
		FIoStoreTocResource TocResource;
		FIoStatus TocStatus = FIoStoreTocResource::Read(*TocFile, EIoStoreTocReadOptions::Default, TocResource);

		if (!TocStatus.IsOk())
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("Failed to read TOC header from %s: %s"),
				*TocFile, *TocStatus.ToString());
			continue;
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
			continue;
		}
		else if (TocVersion < static_cast<uint8>(EIoStoreTocVersion::Initial))
		{
			UE_LOG(LogIoStoreDependencyViewer, Error,
				TEXT("Invalid IoStore version in %s: %d"),
				*TocFile, TocVersion);
			continue;
		}

		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("  TOC Version: %d (Latest: %d)"), TocVersion, LatestVersion);

		// Version is compatible, proceed with loading
		TUniquePtr<FIoStoreReader> Reader = MakeUnique<FIoStoreReader>();

		FString ContainerPath = FPaths::ChangeExtension(TocFile, TEXT(""));
		FIoStatus Status = Reader->Initialize(*ContainerPath, TMap<FGuid, FAES::FAESKey>());

		if (!Status.IsOk())
		{
			UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("Failed to load container %s: %s"),
				*TocFile, *Status.ToString());
			continue;
		}

		FString ContainerName = FPaths::GetBaseFilename(TocFile);
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Container: %s, Chunks: %d"),
			*ContainerName, Reader->GetChunkCount());

		// Enumerate all chunks in this container
		Reader->EnumerateChunks([this, &ContainerName](FIoStoreTocChunkInfo&& ChunkInfo)
		{
			TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
			Asset->ChunkId = ChunkInfo.Id;
			Asset->ContainerName = ContainerName;
			Asset->Size = ChunkInfo.Size;
			Asset->CompressedSize = ChunkInfo.CompressedSize;
			Asset->bIsCompressed = ChunkInfo.bIsCompressed;
			Asset->PartitionIndex = ChunkInfo.PartitionIndex;

			// Try to resolve filename from metadata
			if (MetaReader.IsValid())
			{
				TUtf8StringBuilder<256> FilenameBuilder;
				FUtf8StringView ResolvedContainerName;
				FUtf8StringView Filename = MetaReader->GetFilename(ChunkInfo.Id, FilenameBuilder, ResolvedContainerName);
				if (!Filename.IsEmpty())
				{
					Asset->FileName = FString(Filename);
				}
			}

			// If no filename from metadata, use chunk ID as filename
			if (Asset->FileName.IsEmpty())
			{
				Asset->FileName = ChunkInfo.FileName;
				if (Asset->FileName.IsEmpty())
				{
					Asset->FileName = FString::Printf(TEXT("Chunk_%s"), *LexToString(ChunkInfo.Id));
				}
			}

			AllAssets.Add(Asset);
			ChunkIdToAsset.Add(Asset->ChunkId, Asset);

			return true; // Continue enumeration
		});

		// Try to load and parse the container header for package dependencies
		FIoChunkId ContainerHeaderChunkId = CreateIoChunkId(Reader->GetContainerId().Value(), 0, EIoChunkType::ContainerHeader);
		TIoStatusOr<FIoBuffer> HeaderBuffer = Reader->Read(ContainerHeaderChunkId, FIoReadOptions());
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
			ProcessContainerHeader(Header, ContainerName);
		}
		else
		{
			UE_LOG(LogIoStoreDependencyViewer, Error, TEXT("  Failed to deserialize container header for %s"), *ContainerName);
		}
		}

		IoStoreReaders.Add(MoveTemp(Reader));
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

	// Load each on-demand TOC using the correct API
	for (const FString& TocFile : OnDemandTocFiles)
	{
		UE_LOG(LogIoStoreDependencyViewer, Display, TEXT("Loading on-demand TOC: %s"), *TocFile);

		// Use FOnDemandTocReader which handles the new serialization format
		TIoStatusOr<FOnDemandTocReader> MaybeReader = FOnDemandTocReader::Read(TocFile);
		if (!MaybeReader.IsOk())
		{
			UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("Failed to load on-demand TOC %s: %s"),
				*TocFile, *MaybeReader.Status().ToString());
			continue;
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

				AllAssets.Add(Asset);
				ChunkIdToAsset.Add(Asset->ChunkId, Asset);
			}

			// THEN deserialize the container header to get dependency information
			if (ContainerView.ContainerHeaderChunk.GetSize() > 0)
			{
				FLargeMemoryReader Ar(
					ContainerView.ContainerHeaderChunk.GetData(),
					ContainerView.ContainerHeaderChunk.GetSize());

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

					// Process the container header to build package dependencies
					ProcessContainerHeader(ContainerHeader, ContainerName);
				}
				else
				{
					UE_LOG(LogIoStoreDependencyViewer, Warning, TEXT("    Failed to deserialize container header"));
				}
			}
		}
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
			// Store package ID and name
			(*AssetPtr)->PackageId = PackageId;
			(*AssetPtr)->PackageName = LexToString(PackageId);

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
					HardDep.PackageName = LexToString(ImportedPackage);
					(*AssetPtr)->HardDependencies.Add(HardDep);

					// Build reverse dependency map (referencers)
					FAssetDependency ReverseHardDep(PackageId, false);
					ReverseHardDep.PackageName = LexToString(PackageId);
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
								SoftDep.PackageName = LexToString(SoftRefPackageId);
								(*AssetPtr)->SoftDependencies.Add(SoftDep);

								// Build reverse dependency map (referencers)
								FAssetDependency ReverseSoftDep(PackageId, true);
								ReverseSoftDep.PackageName = LexToString(PackageId);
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

#undef LOCTEXT_NAMESPACE
