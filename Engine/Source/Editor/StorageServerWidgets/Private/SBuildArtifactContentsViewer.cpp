// Copyright Epic Games, Inc. All Rights Reserved.

#include "SBuildArtifactContentsViewer.h"
#include "Internationalization/Internationalization.h"
#include "Serialization/JsonWriter.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Styling/StyleColors.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "BuildArtifactContents"

namespace UE::BuildArtifactContents::Internal
{
	const FName ColMark = TEXT("Mark");
	const FName ColName = TEXT("Name");
	const FName ColSize = TEXT("Size");
}

// ---------------------------------------------------------------------------
// SContentsEntryRow
// ---------------------------------------------------------------------------

void SContentsEntryRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, TSharedPtr<FContentsEntry> InEntry)
{
	Entry = InEntry;
	OnMarkChanged = InArgs._OnMarkChanged;
	SMultiColumnTableRow<TSharedPtr<FContentsEntry>>::Construct(FSuperRowType::FArguments(), InOwnerTableView);
}

TSharedRef<SWidget> SContentsEntryRow::GenerateWidgetForColumn(const FName& ColumnName)
{
	using namespace UE::BuildArtifactContents::Internal;

	if (Entry->bIsPartHeader)
	{
		if (ColumnName == ColName)
		{
			return SNew(STextBlock)
				.Text(FText::FromString(Entry->Name))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.ColorAndOpacity(FStyleColors::AccentGreen)
				.Margin(FMargin(4.0f, 4.0f));
		}
		return SNullWidget::NullWidget;
	}

	if (ColumnName == ColMark)
	{
		return SNew(SCheckBox)
			.IsChecked_Lambda([this]()
			{
				return Entry->bIsMarked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
			{
				Entry->bIsMarked = (NewState == ECheckBoxState::Checked);
				OnMarkChanged.ExecuteIfBound();
			});
	}
	else if (ColumnName == ColName)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Entry->Name))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
			.Margin(FMargin(4.0f, 2.0f));
	}
	else if (ColumnName == ColSize)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(SBuildArtifactContentsViewer::FormatSize(Entry->RawSize)))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
			.Justification(ETextJustify::Right)
			.Margin(FMargin(4.0f, 2.0f));
	}
	return SNullWidget::NullWidget;
}

// ---------------------------------------------------------------------------
// SBuildArtifactContentsViewer
// ---------------------------------------------------------------------------

void SBuildArtifactContentsViewer::Construct(const FArguments& InArgs)
{
	using namespace UE::BuildArtifactContents::Internal;

	ChildSlot
	[
		SNew(SVerticalBox)

		// Header
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f)
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("ContentsHeader", "Contents for: {0}"), FText::FromString(InArgs._ArtifactName)))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSeparator)
		]

		// Search box + Mark All / Clear All buttons
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Filter files (wildcards: * ? ; separated)"))
				.OnTextChanged(this, &SBuildArtifactContentsViewer::OnSearchTextChanged)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.Text(LOCTEXT("MarkAll", "Mark All"))
				.IsEnabled_Lambda([this]()
				{
					return MarkedFileCount < TotalFileCount;
				})
				.OnClicked_Lambda([this]()
				{
					MarkAllFiles();
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.Text(LOCTEXT("ClearAll", "Clear All"))
				.IsEnabled_Lambda([this]()
				{
					return MarkedFileCount > 0;
				})
				.OnClicked_Lambda([this]()
				{
					ClearAllMarkedFiles();
					return FReply::Handled();
				})
			]
		]

		// Contents list
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(4.0f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(0.0f)
			[
				SAssignNew(ListView, SListView<TSharedPtr<FContentsEntry>>)
				.ListItemsSource(&FilteredEntries)
				.OnGenerateRow(this, &SBuildArtifactContentsViewer::OnGenerateRow)
				.SelectionMode(ESelectionMode::Multi)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column(ColMark)
					.DefaultLabel(FText::GetEmpty())
					.FixedWidth(24.0f)
					.HAlignHeader(HAlign_Center)
					.HAlignCell(HAlign_Center)

					+ SHeaderRow::Column(ColName)
					.DefaultLabel(LOCTEXT("NameColumn", "Name"))
					.FillWidth(0.85f)
					.SortMode(this, &SBuildArtifactContentsViewer::GetColumnSortMode, ColName)
					.OnSort(this, &SBuildArtifactContentsViewer::OnColumnSortModeChanged)

					+ SHeaderRow::Column(ColSize)
					.DefaultLabel(LOCTEXT("SizeColumn", "Size"))
					.FillWidth(0.15f)
					.HAlignCell(HAlign_Right)
					.SortMode(this, &SBuildArtifactContentsViewer::GetColumnSortMode, ColSize)
					.OnSort(this, &SBuildArtifactContentsViewer::OnColumnSortModeChanged)
				)
			]
		]

		// Status bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f, 4.0f)
		[
			SAssignNew(StatusText, STextBlock)
			.Text(LOCTEXT("Loading", "Loading..."))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor() * 0.6f)
		]

		// Marked files status
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f, 0.0f, 8.0f, 4.0f)
		[
			SAssignNew(MarkedStatusText, STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
			.ColorAndOpacity(FStyleColors::AccentYellow)
			.Visibility_Lambda([this]()
			{
				return MarkedFileCount > 0 ? EVisibility::Visible : EVisibility::Collapsed;
			})
		]
	];

	RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateSP(this, &SBuildArtifactContentsViewer::PollPendingContents));
}

void SBuildArtifactContentsViewer::QueueContents(TMap<FString, UE::Zen::Build::FBuildServiceInstance::FBuildPart>&& BuildContents)
{
	FScopeLock Lock(&PendingContentsMutex);
	PendingContents.Emplace(MoveTemp(BuildContents));
}

EActiveTimerReturnType SBuildArtifactContentsViewer::PollPendingContents(double InCurrentTime, float InDeltaTime)
{
	TOptional<TMap<FString, UE::Zen::Build::FBuildServiceInstance::FBuildPart>> Contents;
	{
		FScopeLock Lock(&PendingContentsMutex);
		if (PendingContents.IsSet())
		{
			Contents.Emplace(MoveTemp(PendingContents.GetValue()));
			PendingContents.Reset();
		}
	}

	if (Contents.IsSet())
	{
		SetContents(Contents.GetValue());
		return EActiveTimerReturnType::Stop;
	}

	return EActiveTimerReturnType::Continue;
}

void SBuildArtifactContentsViewer::SetContents(TMap<FString, UE::Zen::Build::FBuildServiceInstance::FBuildPart>& BuildContents)
{
	AllEntries.Empty();
	TotalFileCount = 0;
	TotalFileSize = 0;

	// Sort parts by name
	TArray<FString> PartNames;
	BuildContents.GetKeys(PartNames);
	PartNames.Sort();

	for (const FString& PartName : PartNames)
	{
		UE::Zen::Build::FBuildServiceInstance::FBuildPart& Part = BuildContents[PartName];

		// Add part header entry
		TSharedPtr<FContentsEntry> HeaderEntry = MakeShared<FContentsEntry>();
		HeaderEntry->bIsPartHeader = true;
		HeaderEntry->Name = PartName;
		HeaderEntry->PartId = Part.Id;
		AllEntries.Add(HeaderEntry);

		// Sort files by name
		Part.Files.Sort([](const UE::Zen::Build::FBuildServiceInstance::FBuildFile& A, const UE::Zen::Build::FBuildServiceInstance::FBuildFile& B)
		{
			return A.Name < B.Name;
		});

		for (const UE::Zen::Build::FBuildServiceInstance::FBuildFile& File : Part.Files)
		{
			TSharedPtr<FContentsEntry> FileEntry = MakeShared<FContentsEntry>();
			FileEntry->bIsPartHeader = false;
			FileEntry->Name = File.Name;
			FileEntry->RawSize = File.RawSize;
			AllEntries.Add(FileEntry);

			TotalFileSize += File.RawSize;
			TotalFileCount++;
		}
	}

	bIsLoading = false;

	SortAndRefreshList();
}

TSharedRef<ITableRow> SBuildArtifactContentsViewer::OnGenerateRow(TSharedPtr<FContentsEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SContentsEntryRow, OwnerTable, Entry)
		.OnMarkChanged(FSimpleDelegate::CreateSP(this, &SBuildArtifactContentsViewer::RecalculateMarkedCounts));
}

FString SBuildArtifactContentsViewer::FormatSize(uint64 SizeInBytes)
{
	const FCulturePtr LocaleCulture = FInternationalization::Get().GetCulture(FPlatformMisc::GetDefaultLocale());

	if (SizeInBytes < 1024)
	{
		return FString::Printf(TEXT("%llu B"), SizeInBytes);
	}

	const TCHAR* Suffix;
	double Value;
	int32 FractionalDigits;

	if (SizeInBytes < 1024 * 1024)
	{
		Value = (double)SizeInBytes / 1024.0;
		Suffix = TEXT("KB");
		FractionalDigits = 1;
	}
	else if (SizeInBytes < 1024ull * 1024 * 1024)
	{
		Value = (double)SizeInBytes / (1024.0 * 1024.0);
		Suffix = TEXT("MB");
		FractionalDigits = 1;
	}
	else
	{
		Value = (double)SizeInBytes / (1024.0 * 1024.0 * 1024.0);
		Suffix = TEXT("GB");
		FractionalDigits = 2;
	}

	const FNumberFormattingOptions Options = FNumberFormattingOptions()
		.SetUseGrouping(false)
		.SetMinimumFractionalDigits(FractionalDigits)
		.SetMaximumFractionalDigits(FractionalDigits);

	return FText::AsNumber(Value, &Options, LocaleCulture).ToString() + TEXT(" ") + Suffix;
}

void SBuildArtifactContentsViewer::SortAndRefreshList()
{
	using namespace UE::BuildArtifactContents::Internal;

	if (SortMode != EColumnSortMode::None && !SortByColumn.IsNone())
	{
		// Separate part headers from file entries, sort files, then rebuild with headers
		struct FPartGroup
		{
			TSharedPtr<FContentsEntry> Header;
			TArray<TSharedPtr<FContentsEntry>> Files;
		};

		TArray<FPartGroup> Groups;
		for (const TSharedPtr<FContentsEntry>& Entry : AllEntries)
		{
			if (Entry->bIsPartHeader)
			{
				Groups.AddDefaulted();
				Groups.Last().Header = Entry;
			}
			else if (Groups.Num() > 0)
			{
				Groups.Last().Files.Add(Entry);
			}
		}

		const bool bAscending = (SortMode == EColumnSortMode::Ascending);

		for (FPartGroup& Group : Groups)
		{
			Group.Files.Sort([&](const TSharedPtr<FContentsEntry>& A, const TSharedPtr<FContentsEntry>& B)
			{
				if (SortByColumn == ColName)
				{
					return bAscending ? (A->Name < B->Name) : (A->Name > B->Name);
				}
				else if (SortByColumn == ColSize)
				{
					return bAscending ? (A->RawSize < B->RawSize) : (A->RawSize > B->RawSize);
				}
				return false;
			});
		}

		AllEntries.Empty();
		for (const FPartGroup& Group : Groups)
		{
			AllEntries.Add(Group.Header);
			AllEntries.Append(Group.Files);
		}
	}

	RefreshFilteredList();
}

void SBuildArtifactContentsViewer::RefreshFilteredList()
{
	FilteredEntries.Empty();

	int32 FilteredFileCount = 0;
	uint64 FilteredFileSize = 0;

	if (SearchText.IsEmpty())
	{
		FilteredEntries = AllEntries;
		FilteredFileCount = TotalFileCount;
		FilteredFileSize = TotalFileSize;
	}
	else
	{
		TArray<FString> IncludeWildcards;
		ParseIncludeWildcards(SearchText.ToString(), IncludeWildcards);

		// Track which part headers should be included (only if they have matching files)
		int32 PendingHeaderIndex = INDEX_NONE;
		for (int32 i = 0; i < AllEntries.Num(); ++i)
		{
			const TSharedPtr<FContentsEntry>& Entry = AllEntries[i];
			if (Entry->bIsPartHeader)
			{
				PendingHeaderIndex = i;
			}
			else
			{
				if (MatchesIncludeWildcards(IncludeWildcards, Entry->Name))
				{
					// Include the part header if we haven't already
					if (PendingHeaderIndex != INDEX_NONE)
					{
						FilteredEntries.Add(AllEntries[PendingHeaderIndex]);
						PendingHeaderIndex = INDEX_NONE;
					}
					FilteredEntries.Add(Entry);
					FilteredFileCount++;
					FilteredFileSize += Entry->RawSize;
				}
			}
		}
	}

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}

	if (StatusText.IsValid() && !bIsLoading)
	{
		if (!SearchText.IsEmpty() && FilteredFileCount != TotalFileCount)
		{
			StatusText->SetText(FText::Format(
				LOCTEXT("StatusFormatFiltered", "Showing {0} of {1} {1}|plural(one=file,other=files) ({2} of {3})"),
				FText::AsNumber(FilteredFileCount),
				FText::AsNumber(TotalFileCount),
				FText::FromString(FormatSize(FilteredFileSize)),
				FText::FromString(FormatSize(TotalFileSize))
			));
		}
		else
		{
			StatusText->SetText(FText::Format(
				LOCTEXT("StatusFormat", "{0} {0}|plural(one=file,other=files), {1} total"),
				FText::AsNumber(TotalFileCount),
				FText::FromString(FormatSize(TotalFileSize))
			));
		}
	}

	if (MarkedStatusText.IsValid() && MarkedFileCount > 0)
	{
		MarkedStatusText->SetText(FText::Format(
			LOCTEXT("MarkedStatusFormat", "{0} {0}|plural(one=file,other=files) marked for download ({1})"),
			FText::AsNumber(MarkedFileCount),
			FText::FromString(FormatSize(MarkedFileSize))
		));
	}
}

void SBuildArtifactContentsViewer::OnSearchTextChanged(const FText& InText)
{
	SearchText = InText;
	RefreshFilteredList();
}

EColumnSortMode::Type SBuildArtifactContentsViewer::GetColumnSortMode(const FName ColumnId) const
{
	if (SortByColumn == ColumnId)
	{
		return SortMode;
	}
	return EColumnSortMode::None;
}

void SBuildArtifactContentsViewer::OnColumnSortModeChanged(const EColumnSortPriority::Type SortPriority, const FName& ColumnId, const EColumnSortMode::Type InSortMode)
{
	SortByColumn = ColumnId;
	SortMode = InSortMode;
	SortAndRefreshList();
}

bool SBuildArtifactContentsViewer::MatchWildcard(FStringView Wildcard, FStringView String)
{
	const TCHAR* WildcardIt  = Wildcard.GetData();
	const TCHAR* WildcardEnd = WildcardIt + Wildcard.Len();
	const TCHAR* StringIt    = String.GetData();
	const TCHAR* StringEnd   = StringIt + String.Len();

	for (; WildcardIt != WildcardEnd; WildcardIt++)
	{
		TCHAR WC = TChar<TCHAR>::ToLower(*WildcardIt);
		switch (WC)
		{
		case TEXT('?'):
			if (StringIt == StringEnd)
			{
				return false;
			}
			StringIt++;
			break;
		case TEXT('*'):
			if ((WildcardIt + 1) == WildcardEnd)
			{
				return true;
			}
			for (const TCHAR* It = StringIt; It <= StringEnd; It++)
			{
				if (MatchWildcard(FStringView(WildcardIt + 1, UE_PTRDIFF_TO_INT32(WildcardEnd - (WildcardIt + 1))),
				                  FStringView(It, UE_PTRDIFF_TO_INT32(StringEnd - It))))
				{
					return true;
				}
			}
			return false;
		default:
			if (StringIt == StringEnd)
			{
				return false;
			}
			if (TChar<TCHAR>::ToLower(*StringIt) != WC)
			{
				return false;
			}
			++StringIt;
			break;
		}
	}
	return StringIt == StringEnd;
}

void SBuildArtifactContentsViewer::ParseIncludeWildcards(const FString& FilterText, TArray<FString>& OutWildcards)
{
	TArray<FString> Tokens;
	FilterText.ParseIntoArray(Tokens, TEXT(";"), true);

	for (FString& Token : Tokens)
	{
		Token.TrimStartInline();
		Token.TrimEndInline();
		if (Token.IsEmpty())
		{
			continue;
		}

		// Lowercase and normalize separators
		Token.ToLowerInline();
		Token.ReplaceCharInline(TEXT('\\'), TEXT('/'));

		// Strip leading ./
		if (Token.StartsWith(TEXT("./")))
		{
			Token.RightChopInline(2);
		}

		if (!Token.IsEmpty())
		{
			OutWildcards.Add(MoveTemp(Token));
		}
	}
}

bool SBuildArtifactContentsViewer::MatchesIncludeWildcards(const TArray<FString>& IncludeWildcards, FStringView FileName)
{
	if (IncludeWildcards.IsEmpty())
	{
		return true;
	}

	for (const FString& Wildcard : IncludeWildcards)
	{
		if (MatchWildcard(Wildcard, FileName))
		{
			return true;
		}
	}
	return false;
}

void SBuildArtifactContentsViewer::MarkSelectedFiles()
{
	if (!ListView.IsValid())
	{
		return;
	}

	TArray<TSharedPtr<FContentsEntry>> SelectedItems = ListView->GetSelectedItems();
	for (const TSharedPtr<FContentsEntry>& Item : SelectedItems)
	{
		if (!Item->bIsPartHeader)
		{
			Item->bIsMarked = !Item->bIsMarked;
		}
	}

	RecalculateMarkedCounts();
}

void SBuildArtifactContentsViewer::RecalculateMarkedCounts()
{
	MarkedFileCount = 0;
	MarkedFileSize = 0;
	for (const TSharedPtr<FContentsEntry>& Entry : AllEntries)
	{
		if (!Entry->bIsPartHeader && Entry->bIsMarked)
		{
			MarkedFileCount++;
			MarkedFileSize += Entry->RawSize;
		}
	}

	if (MarkedStatusText.IsValid())
	{
		if (MarkedFileCount > 0)
		{
			MarkedStatusText->SetText(FText::Format(
				LOCTEXT("MarkedStatusFormat", "{0} {0}|plural(one=file,other=files) marked for download ({1})"),
				FText::AsNumber(MarkedFileCount),
				FText::FromString(FormatSize(MarkedFileSize))
			));
		}
	}

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void SBuildArtifactContentsViewer::MarkAllFiles()
{
	for (const TSharedPtr<FContentsEntry>& Entry : AllEntries)
	{
		if (!Entry->bIsPartHeader)
		{
			Entry->bIsMarked = true;
		}
	}

	RecalculateMarkedCounts();
}

void SBuildArtifactContentsViewer::ClearAllMarkedFiles()
{
	for (const TSharedPtr<FContentsEntry>& Entry : AllEntries)
	{
		Entry->bIsMarked = false;
	}

	MarkedFileCount = 0;
	MarkedFileSize = 0;

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

FReply SBuildArtifactContentsViewer::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::SpaceBar)
	{
		MarkSelectedFiles();
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

FString SBuildArtifactContentsViewer::ComposeDownloadSpecJSON() const
{
	// Group marked files by their parent part
	struct FPartInfo
	{
		FCbObjectId PartId;
		TArray<FString> Files;
	};

	TArray<TPair<FString, FPartInfo>> Parts;
	FString CurrentPartName;
	FCbObjectId CurrentPartId;

	for (const TSharedPtr<FContentsEntry>& Entry : AllEntries)
	{
		if (Entry->bIsPartHeader)
		{
			CurrentPartName = Entry->Name;
			CurrentPartId = Entry->PartId;
		}
		else if (Entry->bIsMarked)
		{
			// Find or create the part group
			FPartInfo* Found = nullptr;
			for (TPair<FString, FPartInfo>& Pair : Parts)
			{
				if (Pair.Key == CurrentPartName)
				{
					Found = &Pair.Value;
					break;
				}
			}
			if (!Found)
			{
				Parts.Emplace(CurrentPartName, FPartInfo{ CurrentPartId, {} });
				Found = &Parts.Last().Value;
			}
			Found->Files.Add(Entry->Name);
		}
	}

	FString OutputString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);

	Writer->WriteObjectStart();
	Writer->WriteObjectStart(TEXT("parts"));
	for (const TPair<FString, FPartInfo>& Pair : Parts)
	{
		Writer->WriteObjectStart(Pair.Key);
		if (!(Pair.Value.PartId == FCbObjectId()))
		{
			Writer->WriteValue(TEXT("partId"), FString(WriteToString<64>(Pair.Value.PartId)));
		}
		Writer->WriteArrayStart(TEXT("files"));
		for (const FString& FileName : Pair.Value.Files)
		{
			Writer->WriteValue(FileName);
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
	}
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();

	Writer->Close();
	return OutputString;
}

#undef LOCTEXT_NAMESPACE
