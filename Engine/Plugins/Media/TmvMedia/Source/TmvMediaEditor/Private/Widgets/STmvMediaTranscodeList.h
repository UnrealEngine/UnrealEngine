// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Input/Reply.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FUICommandList;
class ITableRow;
class STableViewBase;
class UTmvMediaTranscodeList;
struct FTmvMediaTranscodeJobListItem;
struct FTmvMediaTranscodeListHandle;
struct FTmvMediaTranscodeListItemEventArgs;

/**
 * Tmv Media Transcoder Job List widget
 */
class STmvMediaTranscodeList : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STmvMediaTranscodeList){}
		/** Handle to the transcode list object. */
		SLATE_ARGUMENT(TSharedPtr<FTmvMediaTranscodeListHandle>, ListHandle)
		/** Command list to use for toolbar and context menu. */
		SLATE_ARGUMENT(TSharedPtr<FUICommandList>, CommandList)
	SLATE_END_ARGS()

	virtual ~STmvMediaTranscodeList() override;

	void Construct(const FArguments& InArgs);

private:
	/** JobListView (SListView) row widget generation handler. */
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FTmvMediaTranscodeJobListItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable) const;

	/** JobListView (SListView) selection change handler. */
	void OnSelectionChanged(TSharedPtr<FTmvMediaTranscodeJobListItem> InItem, ESelectInfo::Type InSelectInfo);

	/** AddJob Button handlers */
	bool CanAddJob() const;
	FReply OnAddJob();

	/** Duplicate Job Button handlers */
	bool CanDuplicateJob() const;
	FReply OnDuplicateJob();

	/** Remove Job Button handlers */
	bool CanRemoveJob() const;
	FReply OnRemoveJob();
	
	/** Transcode List Item Event Handler. */
	void OnTranscodeListItemEvent(const UTmvMediaTranscodeList* InList, const FTmvMediaTranscodeListItemEventArgs& InArgs);
	
private:
	/** Transcode list being edited. */
	TSharedPtr<FTmvMediaTranscodeListHandle> ListHandle;

	/** Job List View widget. */
	TSharedPtr<SListView<TSharedPtr<FTmvMediaTranscodeJobListItem>>> JobListView;

	/** Job List View items (widget's backing array), reflect the transcode list elements. */
	TArray<TSharedPtr<FTmvMediaTranscodeJobListItem>> JobList;
};
