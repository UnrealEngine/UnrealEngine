// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Experimental/BuildServerInterface.h"

struct FContentsEntry
{
	bool bIsPartHeader = false;
	FString Name;       // Part name for headers, file name for files
	uint64 RawSize = 0; // File entries only
};

/**
 * Row widget for a single contents entry, using SMultiColumnTableRow so columns
 * track header resizing automatically.
 */
class SContentsEntryRow : public SMultiColumnTableRow<TSharedPtr<FContentsEntry>>
{
public:
	SLATE_BEGIN_ARGS(SContentsEntryRow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, TSharedPtr<FContentsEntry> InEntry);
	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

private:
	TSharedPtr<FContentsEntry> Entry;
};

/**
 * Widget for viewing build artifact file contents in a searchable list grouped by build part
 */
class SBuildArtifactContentsViewer : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SBuildArtifactContentsViewer)
	{}
		SLATE_ARGUMENT(FString, ArtifactName)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Thread-safe: queues contents from a background thread for consumption on the Slate thread. */
	void QueueContents(TMap<FString, UE::Zen::Build::FBuildServiceInstance::FBuildPart>&& BuildContents);

	static FString FormatSize(uint64 SizeInBytes);

private:
	void SetContents(TMap<FString, UE::Zen::Build::FBuildServiceInstance::FBuildPart>& BuildContents);

	EActiveTimerReturnType PollPendingContents(double InCurrentTime, float InDeltaTime);

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FContentsEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable);

	void RefreshFilteredList();

	void SortAndRefreshList();

	void OnSearchTextChanged(const FText& InText);

	EColumnSortMode::Type GetColumnSortMode(const FName ColumnId) const;
	void OnColumnSortModeChanged(const EColumnSortPriority::Type SortPriority, const FName& ColumnId, const EColumnSortMode::Type InSortMode);

	static bool MatchWildcard(FStringView Wildcard, FStringView String);
	static void ParseIncludeWildcards(const FString& FilterText, TArray<FString>& OutWildcards);
	static bool MatchesIncludeWildcards(const TArray<FString>& IncludeWildcards, FStringView FileName);

	FCriticalSection PendingContentsMutex;
	TOptional<TMap<FString, UE::Zen::Build::FBuildServiceInstance::FBuildPart>> PendingContents;

	TArray<TSharedPtr<FContentsEntry>> AllEntries;

	TArray<TSharedPtr<FContentsEntry>> FilteredEntries;

	TSharedPtr<SListView<TSharedPtr<FContentsEntry>>> ListView;

	TSharedPtr<STextBlock> StatusText;

	FText SearchText;

	FName SortByColumn;
	EColumnSortMode::Type SortMode = EColumnSortMode::None;

	int32 TotalFileCount = 0;
	uint64 TotalFileSize = 0;

	bool bIsLoading = true;
};
