// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Input/Reply.h"
#include "Transcoder/TmvMediaTranscodeJob.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

struct FTmvMediaTranscodeListHandle;
struct FTmvMediaTranscodeListItem;

/**
 * Tmv Transcoder job controls widget
 */
class STmvMediaTranscoderJobControls : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STmvMediaTranscoderJobControls){}
	SLATE_END_ARGS()

	virtual ~STmvMediaTranscoderJobControls() override;

	void Construct(const FArguments& InArgs, const TSharedPtr<FTmvMediaTranscodeListHandle>& InListHandle);
	
	//~ Begin SWidget
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget

	/** Returns true if at least one job is processing. */
	bool IsProcessing() const;

private:
	/** Returns true if the job is either processing or pending processing. */
	bool IsJobProcessingOrPending(const FGuid& InJobId) const;

	/** Stops and discards the current job and discards all pending jobs. */
	void CleanUp();

	/** Returns the Start Jobs button tool tip. */
	FText GetStartJobsToolTip() const;

	/** Returns true if the given job item can be started. */
	bool CanStartJobItem(const FTmvMediaTranscodeListItem& InJobItem) const;
	
	/** Returns true if the currently selected set of jobs can be started. */
	bool CanStartJobs() const;

	/** Called when we click on the start jobs button. */
	FReply OnStartJobs();
	
	/** Returns true if the current set of running or pending jobs can be cancelled. */
	bool CanCancelJobs() const;

	/** Called when we click on the cancel button. */
	FReply OnCancelJobs();

	/** Reference to the transcode list */
	TSharedPtr<FTmvMediaTranscodeListHandle> ListHandle;

	/** Currently executing transcode job. We only run one job at a time. */
	TStrongObjectPtr<UTmvMediaTranscodeJob> CurrentTranscodeJob;

	/** List of pending transcode jobs (not yet executing). */
	TArray<TStrongObjectPtr<UTmvMediaTranscodeJob>> PendingTranscodeJobs;
};
