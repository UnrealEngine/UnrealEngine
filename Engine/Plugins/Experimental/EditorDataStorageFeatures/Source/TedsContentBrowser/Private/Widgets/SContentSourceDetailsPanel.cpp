// Copyright Epic Games, Inc. All Rights Reserved.

#include "SContentSourceDetailsPanel.h"

#include "ContentBrowserItemWidgetFactory.h"
#include "ContentBrowserDataSubsystem.h"
#include "ContentBrowserItemWidgets.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "IContentBrowserDataModule.h"
#include "SNavigableContentView.h"
#include "TedsAssetDataColumns.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NavigableContentView"

namespace TedsContentBrowser::Private
{
	// The most thumbnails in the summary of several rows. The count above the thumbnails gives the number of all the rows
	constexpr int32 MaxSummaryThumbnails = 32;

	// The edge length of a thumbnail in the summary of several rows, the default size of the thumbnail constructors
	constexpr float SummaryThumbnailSize = 64.f;

	// The space around the thumbnails of the summary of several rows, and between two thumbnails
	constexpr float SummaryPadding = 8.f;
	constexpr float SummaryThumbnailSpacing = 4.f;

	// Returns the number of thumbnails of the summary of several rows which fit in Length, in one line or one column of the preview area
	static int32 GetSummaryThumbnailFit(float Length)
	{
		const int32 FitCount = FMath::FloorToInt32((Length - 2.f * SummaryPadding + SummaryThumbnailSpacing) / (SummaryThumbnailSize + SummaryThumbnailSpacing));
		// The area has no size before its first layout
		return FMath::Max(FitCount, 0);
	}

	// Returns the label of each column with the value which all of Rows share, else Multiple Values, as the details panel of the
	// editor shows the properties of several objects
	static TArray<SNavigableContentView::FColumnText> MakeSharedColumnTexts(const SNavigableContentView& PinnedView, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows)
	{
		if (Rows.IsEmpty())
		{
			return {};
		}
		TArray<SNavigableContentView::FColumnText> SharedTexts = PinnedView.GetColumnTexts(Rows[0]);
		TArray<bool> AreTextsShared;
		AreTextsShared.Init(true, SharedTexts.Num());
		for (const UE::Editor::DataStorage::RowHandle Row : Rows.RightChop(1))
		{
			const TArray<SNavigableContentView::FColumnText> ColumnTexts = PinnedView.GetColumnTexts(Row);
			for (int32 ColumnIndex = 0; ColumnIndex < SharedTexts.Num() && ColumnIndex < ColumnTexts.Num(); ++ColumnIndex)
			{
				// The names of a content source can differ by case only, such as Verse identifiers
				if (!ColumnTexts[ColumnIndex].Value.Equals(SharedTexts[ColumnIndex].Value, ESearchCase::CaseSensitive))
				{
					AreTextsShared[ColumnIndex] = false;
				}
			}
		}
		for (int32 ColumnIndex = 0; ColumnIndex < SharedTexts.Num(); ++ColumnIndex)
		{
			if (!AreTextsShared[ColumnIndex])
			{
				SharedTexts[ColumnIndex].Value = LOCTEXT("MultipleValues", "Multiple Values").ToString();
			}
		}
		return SharedTexts;
	}

	static TSharedRef<SWidget> MakeNoSelectedItemText()
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("NoSelectedItem", "Select an item to see its details"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground());
	}

	void SContentSourceDetailsPanel::Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView)
	{
		View = InView;
		Storage = &InView->GetStorage();
		if (InView->GetContentSource())
		{
			DetailsArguments.AddOrSetMutableData(ItemDetailsContentSourceArgument, InView->GetContentSource()->GetName().ToString());
		}
		InView->OnSelectionChanged.AddSP(this, &SContentSourceDetailsPanel::UpdateDetails);
		InView->OnCurrentFoldersChanged.AddSP(this, &SContentSourceDetailsPanel::UpdateDetails);
		InView->OnShowSettingChanged.AddSP(this, &SContentSourceDetailsPanel::UpdateDetails);
		// TEDS sends no event for a change of a value, so the panel builds its details again on the event of the content source
		InView->OnItemsChanged.AddSPLambda(this, [this](TConstArrayView<UE::Editor::DataStorage::RowHandle> ChangedItems)
		{
			const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
			const bool bShowsChangedItem = IsAnyRowChanged(ChangedItems, DetailsRows)
				|| (bIsRootSummary && PinnedView && IsAnyRowChanged(ChangedItems, TConstArrayView<UE::Editor::DataStorage::RowHandle>(PinnedView->GetShownRows())));
			if (bShowsChangedItem)
			{
				RebuildDetails();
			}
		});
		// The summary of the root builds again for each set of search results, once for each update of the rows at most, as the view
		// shows the results as they come. A summary which waits for the end of the search can miss the last set, which sends no event
		// when it holds the rows of the set before it
		InView->OnShownRowsChanged.AddSPLambda(this, [this]()
		{
			// Once per frame at most, as a search updates its rows several times in a frame. The view holds its last rows during a
			// search and replaces them with no event, so the timer follows the revision of the shown rows until the search ends
			if (bIsRootSummary && !PendingRootSummaryRebuild.IsValid())
			{
				PendingRootSummaryRebuild = RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
				{
					const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
					if (!PinnedView || !bIsRootSummary || !PinnedView->ShowsDetailsPanel())
					{
						PendingRootSummaryRebuild.Reset();
						return EActiveTimerReturnType::Stop;
					}
					const uint32 Revision = PinnedView->GetShownRowsRevision();
					const bool bIsChanged = Revision != RootSummaryRevision;
					if (bIsChanged)
					{
						RootSummaryRevision = Revision;
						RebuildDetails();
					}
					// One more frame after the search ends, in which the view replaces the rows which it held
					if (bIsChanged || PinnedView->IsSearchingOrSorting())
					{
						return EActiveTimerReturnType::Continue;
					}
					PendingRootSummaryRebuild.Reset();
					return EActiveTimerReturnType::Stop;
				}));
			}
		});
		// One preview world for all the details which the panel shows
		AddMetadata(MakeShared<FItemPreviewWorld>());
		DetailsView = MakeShared<FItemDetailsView>();
		AddMetadata(DetailsView.ToSharedRef());

		SAssignNew(DetailsBox, SBox)
		[
			MakeNoSelectedItemText()
		];
		// The panel border of the sources panel of SContentBrowser. The desired width of the panel is the width of a hidden copy of the
		// buttons of the details, and the view keeps the panel at least that wide. The details fill the panel and add nothing to its
		// desired width
		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(8.f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					MakeItemDetailsButtonsPlaceholder()
				]
				+ SOverlay::Slot()
				[
					SNew(SBox)
					.MaxDesiredWidth(0.f)
					[
						DetailsBox.ToSharedRef()
					]
				]
			]
		];
		UpdateDetails();
	}

	SContentSourceDetailsPanel::~SContentSourceDetailsPanel()
	{
		using namespace UE::Editor::DataStorage;

		// The data storage can shut down before a Content Browser tab
		if (GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName) == Storage)
		{
			RemoveWidgetRows();
		}
	}

	void SContentSourceDetailsPanel::RemoveWidgetRows()
	{
		if (Storage->IsRowAvailable(DetailsWidgetRow))
		{
			Storage->RemoveRow(DetailsWidgetRow);
		}
		DetailsWidgetRow = UE::Editor::DataStorage::InvalidRowHandle;
		for (const UE::Editor::DataStorage::RowHandle WidgetRow : ThumbnailWidgetRows)
		{
			if (Storage->IsRowAvailable(WidgetRow))
			{
				Storage->RemoveRow(WidgetRow);
			}
		}
		ThumbnailWidgetRows.Reset();
	}

	void SContentSourceDetailsPanel::UpdateDetails()
	{
		using namespace UE::Editor::DataStorage;

		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		// The panel is built when it shows, so a hidden panel builds no widget for each selection
		if (!PinnedView || !StorageUi)
		{
			return;
		}
		if (!PinnedView->ShowsDetailsPanel())
		{
			// A hidden panel keeps no details, so its preview removes the shown asset, and the panel builds them again when it shows
			if (!DetailsRows.IsEmpty() || bIsRootSummary)
			{
				RemoveWidgetRows();
				DetailsBox->SetContent(MakeNoSelectedItemText());
				DetailsRows.Reset();
				bAreDetailsRowsSelected = false;
				bIsRootSummary = false;
				DetailsView->ScrollOffset.Reset();
				DetailsView->Camera.Reset();
			}
			return;
		}
		TArray<RowHandle> Rows = PinnedView->GetSelectedRows();
		const bool bAreRowsSelected = !Rows.IsEmpty();
		if (!bAreRowsSelected && !PinnedView->GetCurrentFolders().IsEmpty())
		{
			Rows = { PinnedView->GetCurrentFolders()[0] };
		}
		// The table viewer gives its selection in any order, so the rows are sorted to compare them with DetailsRows
		Rows.Sort();
		// The widget of a details constructor goes with its widget row, which TEDS can remove
		const bool bShowsSameRows = Rows == DetailsRows && bAreRowsSelected == bAreDetailsRowsSelected;
		const bool bIsShown = bShowsSameRows
			&& !bIsRebuildRequested
			&& (DetailsWidgetRow == InvalidRowHandle || Storage->IsRowAvailable(DetailsWidgetRow));
		bIsRebuildRequested = false;
		if (bIsShown)
		{
			return;
		}
		// The details of other rows start at the top, with a camera which frames their asset
		DetailsView->bShowsSameRows = bShowsSameRows;
		if (!bShowsSameRows)
		{
			DetailsView->ScrollOffset.Reset();
			DetailsView->Camera.Reset();
		}
		DetailsRows = Rows;
		bAreDetailsRowsSelected = bAreRowsSelected;
		RemoveWidgetRows();
		bIsRootSummary = false;

		if (Rows.Num() > 1)
		{
			DetailsBox->SetContent(MakeRowsSummary(*PinnedView, *StorageUi, Rows, bAreRowsSelected));
			return;
		}
		if (Rows.IsEmpty() || !Storage->IsRowAvailable(Rows[0]))
		{
			DetailsBox->SetContent(MakeNoSelectedItemText());
			return;
		}
		const RowHandle Row = Rows[0];
		TSharedPtr<SWidget> Details = StorageUi->ConstructWidget(
			StorageUi->FindPurpose(UE::Editor::ContentBrowser::GetItemDetailsPurpose()),
			IUiProvider::EMatchApproach::LongestMatch,
			Row,
			FGenericMetaDataView(DetailsArguments),
			[this](const FTypedElementWidgetConstructor&, RowHandle WidgetRow, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
			{
				DetailsWidgetRow = WidgetRow;
			});
		if (!Details.IsValid() && !bAreRowsSelected && Row == PinnedView->GetRootLocation())
		{
			// The root has no details of its own, so the panel shows the rows which the view shows inside it as if they were selected
			bIsRootSummary = true;
			RootSummaryRevision = PinnedView->GetShownRowsRevision();
			const UE::Editor::DataStorage::FRowHandleArrayView ShownRows = PinnedView->GetShownRows();
			Details = ShownRows.IsEmpty()
				? MakeNoSelectedItemText()
				: MakeRowsSummary(*PinnedView, *StorageUi, TConstArrayView<RowHandle>(ShownRows), /*bAreRowsSelected=*/ false);
		}
		if (!Details.IsValid())
		{
			Details = MakeDefaultDetails(*PinnedView, *StorageUi, Row);
		}
		DetailsBox->SetContent(Details.ToSharedRef());
	}

	void SContentSourceDetailsPanel::RebuildDetails()
	{
		bIsRebuildRequested = true;
		UpdateDetails();
	}

	TSharedRef<SWidget> SContentSourceDetailsPanel::MakeDefaultDetails(
		const SNavigableContentView& PinnedView,
		UE::Editor::DataStorage::IUiProvider& StorageUi,
		UE::Editor::DataStorage::RowHandle Row) const
	{
		using namespace UE::Editor::DataStorage;

		// The name and the path are attributes, as the rename of a parent folder changes the path with no event for this row. The panel
		// builds the details again on IContentSource::OnItemsChanged, so the column values are read once, as GetColumnTexts reads every
		// column of the row
		const TWeakPtr<const SNavigableContentView> WeakView = StaticCastSharedRef<const SNavigableContentView>(PinnedView.AsShared());
		UE::Editor::ContentBrowser::FItemDetails ItemDetails;
		ItemDetails.Name = TAttribute<FText>::CreateLambda([WeakView, Row]()
		{
			const TSharedPtr<const SNavigableContentView> CurrentView = WeakView.Pin();
			return CurrentView ? FText::FromString(CurrentView->GetItemName(Row)) : FText::GetEmpty();
		});
		ItemDetails.Subtitles.Add(TAttribute<FText>::CreateLambda([WeakView, Row]()
		{
			const TSharedPtr<const SNavigableContentView> CurrentView = WeakView.Pin();
			return CurrentView ? FText::FromString(CurrentView->GetItemPath(Row)) : FText::GetEmpty();
		}));
		const FAssetDataColumn_Experimental* AssetDataColumn = Storage->GetColumn<FAssetDataColumn_Experimental>(Row);
		ItemDetails.Asset = AssetDataColumn ? AssetDataColumn->AssetData : FAssetData();
		ItemDetails.Preview = SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(SummaryThumbnailSize)
				.HeightOverride(SummaryThumbnailSize)
				[
					ConstructItemIconWidget(PinnedView.GetStorage(), StorageUi, Row, PinnedView.IsNavigableRow(Row), PinnedView.GetNavigableRowColor())
				]
			];
		// The lines of an asset class, else one set of lines for every row with no asset
		ItemDetails.LayoutType = ItemDetails.Asset.IsValid() ? FName(ItemDetails.Asset.AssetClassPath.ToString()) : FName(TEXT("ContentBrowser.Item"));
		const TSharedPtr<UE::Editor::ContentBrowser::IContentSource>& ContentSource = PinnedView.GetContentSource();
		if (ItemDetails.Asset.IsValid() && ContentSource)
		{
			// The content source opens the row first, so it checks the asset as it does on a double click. A content source which does
			// not open its rows leaves the asset to its editor, as the Open button of the asset preview of the Content Browser. The
			// delegate runs only while the content source exists
			ItemDetails.OnOpen = FSimpleDelegate::CreateSPLambda(ContentSource.ToSharedRef(),
				[ContentSourcePtr = ContentSource.Get(), Row, Asset = ItemDetails.Asset]()
				{
					UAssetEditorSubsystem* AssetEditors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
					if (ContentSourcePtr->OnItemDoubleClicked(Row) || !AssetEditors)
					{
						return;
					}
					// An asset in a folder which does not allow edits opens read-only, as in the Content Browser
					UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();
					const bool bFolderAllowsEdits = !ContentBrowserData
						|| ContentBrowserData->GetEditableFolderPermissionList()->PassesStartsWithFilter(Asset.PackageName);
					if (bFolderAllowsEdits)
					{
						AssetEditors->OpenEditorForAsset(Asset.GetSoftObjectPath());
					}
					else if (UObject* LoadedAsset = Asset.GetAsset();
						LoadedAsset
						&& AssetEditors->CanOpenEditorForAsset(LoadedAsset, EAssetTypeActivationOpenedMethod::View, /*OutErrorMsg=*/ nullptr))
					{
						AssetEditors->OpenEditorForAsset(
							LoadedAsset,
							EToolkitMode::Standalone,
							/*OpenedFromLevelEditor=*/ nullptr,
							/*bShowProgressWindow=*/ true,
							EAssetTypeActivationOpenedMethod::View);
					}
				});
		}
		for (const SNavigableContentView::FColumnText& ColumnText : PinnedView.GetColumnTexts(Row))
		{
			ItemDetails.Properties.Add({
				.Id = ColumnText.Id,
				.Label = ColumnText.Label,
				.Value = FText::FromString(ColumnText.Value) });
		}
		return UE::Editor::ContentBrowser::MakeItemDetailsWidget(MoveTemp(ItemDetails), UE::Editor::DataStorage::FGenericMetaDataView(DetailsArguments));
	}

	TSharedRef<SWidget> SContentSourceDetailsPanel::MakeRowsSummary(
		const SNavigableContentView& PinnedView,
		UE::Editor::DataStorage::IUiProvider& StorageUi,
		TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows,
		bool bAreRowsSelected)
	{
		using namespace UE::Editor::DataStorage;

		// The thumbnails in the order of the names of their rows, so each thumbnail keeps its place when the selection grows
		TArray<TPair<FString, RowHandle>> NamedRows;
		for (const RowHandle Row : Rows)
		{
			NamedRows.Add({ PinnedView.GetItemName(Row), Row });
		}
		NamedRows.Sort([](const TPair<FString, RowHandle>& Left, const TPair<FString, RowHandle>& Right)
		{
			return Left.Key.Compare(Right.Key, ESearchCase::IgnoreCase) < 0;
		});

		const TSharedRef<SWrapBox> Thumbnails = SNew(SWrapBox)
			.UseAllottedSize(true)
			.InnerSlotPadding(FVector2D(SummaryThumbnailSpacing, SummaryThumbnailSpacing));
		const TSharedRef<SBox> PreviewArea = SNew(SBox)
			.Padding(SummaryPadding)
			[
				Thumbnails
			];
		const RowHandle ThumbnailPurpose = StorageUi.FindPurpose(IUiProvider::FPurposeInfo("ContentBrowser", "Thumbnail", NAME_None).GeneratePurposeID());
		for (int32 Index = 0; Index < FMath::Min(NamedRows.Num(), MaxSummaryThumbnails); ++Index)
		{
			const RowHandle Row = NamedRows[Index].Value;
			// The thumbnail of the content source for an item, else the folder or file icon of the row. A folder gets its icon, with the
			// folder color of the view, as the folder thumbnail takes its color from a table viewer, which the summary does not have
			TSharedPtr<SWidget> Thumbnail;
			if (!PinnedView.IsNavigableRow(Row))
			{
				Thumbnail = StorageUi.ConstructWidget(
					ThumbnailPurpose,
					IUiProvider::EMatchApproach::LongestMatch,
					Row,
					FMetaDataView(),
					[this](const FTypedElementWidgetConstructor&, RowHandle WidgetRow, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
					{
						ThumbnailWidgetRows.Add(WidgetRow);
					});
			}
			if (!Thumbnail)
			{
				Thumbnail = ConstructItemIconWidget(PinnedView.GetStorage(), StorageUi, Row, PinnedView.IsNavigableRow(Row), PinnedView.GetNavigableRowColor());
			}
			Thumbnails->AddSlot()
			[
				SNew(SBox)
				.WidthOverride(SummaryThumbnailSize)
				.HeightOverride(SummaryThumbnailSize)
				// Only the full lines of thumbnails which fit in the preview area, at its size of the last layout
				.Visibility_Lambda([WeakPreviewArea = TWeakPtr<SBox>(PreviewArea), Index]()
				{
					const TSharedPtr<SBox> PinnedPreviewArea = WeakPreviewArea.Pin();
					const FVector2f AreaSize = PinnedPreviewArea ? PinnedPreviewArea->GetTickSpaceGeometry().GetLocalSize() : FVector2f::ZeroVector;
					const int32 FitCount = GetSummaryThumbnailFit(AreaSize.X) * GetSummaryThumbnailFit(AreaSize.Y);
					return Index < FitCount ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.ToolTipText(FText::FromString(NamedRows[Index].Key))
				[
					Thumbnail.ToSharedRef()
				]
			];
		}

		UE::Editor::ContentBrowser::FItemDetails ItemDetails;
		ItemDetails.Name = bAreRowsSelected
			? FText::Format(LOCTEXT("SelectedItemCount", "{0} {0}|plural(one=item,other=items) selected"), Rows.Num())
			: FText::Format(LOCTEXT("ItemCount", "{0} {0}|plural(one=item,other=items)"), Rows.Num());
		ItemDetails.Preview = PreviewArea;
		ItemDetails.LayoutType = TEXT("ContentBrowser.SeveralItems");
		// The panel builds the summary again on IContentSource::OnItemsChanged, because a selection can hold thousands of rows, too many
		// to read on each paint
		for (const SNavigableContentView::FColumnText& SharedText : MakeSharedColumnTexts(PinnedView, Rows))
		{
			ItemDetails.Properties.Add({
				.Id = SharedText.Id,
				.Label = SharedText.Label,
				.Value = FText::FromString(SharedText.Value) });
		}
		return UE::Editor::ContentBrowser::MakeItemDetailsWidget(MoveTemp(ItemDetails), UE::Editor::DataStorage::FGenericMetaDataView(DetailsArguments));
	}
}

#undef LOCTEXT_NAMESPACE
