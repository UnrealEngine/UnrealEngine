// Copyright Epic Games, Inc. All Rights Reserved.

#include "STmvMediaTranscoderJobControls.h"

#include "Editor.h"
#include "Encoder/TmvMediaEncoderOptions.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SlateOptMacros.h"
#include "TmvMediaEditorLog.h"
#include "TmvMediaTranscodeListHandle.h"
#include "TmvMediaTranscodeNotification.h"
#include "Transcoder/TmvMediaFileSequenceFrameProducer.h"
#include "Transcoder/TmvMediaFrameConverter.h"
#include "Transcoder/TmvMediaPlayerFrameProducer.h"
#include "Transcoder/TmvMediaTestFrameEncoder.h"
#include "Transcoder/TmvMediaTmvFrameEncoder.h"
#include "Transcoder/TmvMediaTranscodeJob.h"
#include "Transcoder/TmvMediaTranscodeList.h"
#include "Transcoder/TmvMediaTranscodeMuxer.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "STmvMediaTranscoderJobControls"

STmvMediaTranscoderJobControls::~STmvMediaTranscoderJobControls()
{
	CleanUp();
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void STmvMediaTranscoderJobControls::Construct(const FArguments& InArgs, const TSharedPtr<FTmvMediaTranscodeListHandle>& InListHandle)
{
	ListHandle = InListHandle;
	
	ChildSlot
	[
		// Add process images button.
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
					.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
					.IsEnabled(this, &STmvMediaTranscoderJobControls::CanStartJobs)
					.OnClicked(this, &STmvMediaTranscoderJobControls::OnStartJobs)
					.ForegroundColor(FSlateColor::UseStyle())
					.Text(LOCTEXT("StartJobButtonLabel", "Start Job(s)"))
					.ToolTipText(LOCTEXT("StartJobButtonToolTip", "Start transcoding selected jobs."))
			]

		+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
					.IsEnabled(this, &STmvMediaTranscoderJobControls::CanCancelJobs)
					.OnClicked(this, &STmvMediaTranscoderJobControls::OnCancelJobs)
					.Text(LOCTEXT("CancelJobButtonLabel", "Cancel"))
					.ToolTipText(LOCTEXT("CancelJobButtonToolTip", "Cancel all transcoding jobs."))
			]
	];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace UE::TmvMediaEditor::Transcode
{
	void CleanupJob(UTmvMediaTranscodeJob* InJob, const double InCurrentTime)
	{
		InJob->RequestStop(InCurrentTime, ETmvMediaTranscodeJobStopReason::None);
		InJob->Discard(InCurrentTime);
	}
	
	void CleanupJob(UTmvMediaTranscodeJob* InJob)
	{
		CleanupJob(InJob, FApp::GetCurrentTime());
	}
	
	// todo: move this in a transcode job builder in the runtime module.
	UTmvMediaTranscodeJob* MakeJob(const FTmvMediaTranscodeListItem* InJobItem)
	{
		UTmvMediaTranscodeJob* TranscodeJob = NewObject<UTmvMediaTranscodeJob>(GetTransientPackage(), NAME_None);
		TranscodeJob->SetId(InJobItem->Id);
		TranscodeJob->Settings = InJobItem->Settings;
		
		if (TranscodeJob->Settings.bUseMediaPlayer)
		{
			TranscodeJob->AddStage(NewObject<UTmvMediaPlayerFrameProducer>(TranscodeJob, NAME_None));
		}
		else
		{
			TranscodeJob->AddStage(NewObject<UTmvMediaFileSequenceFrameProducer>(TranscodeJob, NAME_None));
		}
		
		TranscodeJob->AddStage(NewObject<UTmvMediaFrameConverter>(TranscodeJob, NAME_None));
		TranscodeJob->AddStage(NewObject<UTmvMediaTmvFrameEncoder>(TranscodeJob, NAME_None));
		//TranscodeJob->AddStage(NewObject<UTmvMediaTestFrameEncoder>(TranscodeJob, NAME_None));
		TranscodeJob->AddStage(NewObject<UTmvMediaTranscodeMuxer>(TranscodeJob, NAME_None));
		TranscodeJob->GetStage<UTmvMediaFrameEncoder>()->SetEncoderOptions(InJobItem->EncoderOptions);
		
		return TranscodeJob;
	}
}

void STmvMediaTranscoderJobControls::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (CurrentTranscodeJob)
	{
		CurrentTranscodeJob->Tick({InCurrentTime, InDeltaTime});
		
		if (CurrentTranscodeJob->IsCompleted())
		{
			UE::TmvMediaEditor::Transcode::CleanupJob(CurrentTranscodeJob.Get(), InCurrentTime);
			CurrentTranscodeJob.Reset();
			
			// Start next pending job.
			if (!PendingTranscodeJobs.IsEmpty())
			{
				CurrentTranscodeJob = PendingTranscodeJobs.Pop();
				if (CurrentTranscodeJob)
				{
					CurrentTranscodeJob->SetNotificationHandler(MakeShared<FTmvMediaTranscodeNotificationSafe>());
					CurrentTranscodeJob->Start(InCurrentTime);
				}
			}
		}
	}
}

bool STmvMediaTranscoderJobControls::IsProcessing() const
{
	return CurrentTranscodeJob.IsValid() && CurrentTranscodeJob->IsRunning();
}

bool STmvMediaTranscoderJobControls::IsJobProcessingOrPending(const FGuid& InJobId) const
{
	if (CurrentTranscodeJob && CurrentTranscodeJob->GetId() == InJobId)
	{
		return true;
	}

	for (const TStrongObjectPtr<UTmvMediaTranscodeJob>& PendingJob : PendingTranscodeJobs)
	{
		if (PendingJob && PendingJob->GetId() == InJobId)
		{
			return true;
		}
	}

	return false;
}

bool STmvMediaTranscoderJobControls::CanStartJobItem(const FTmvMediaTranscodeListItem& InJobItem) const
{
	return InJobItem.Settings.IsInputPathSet() && InJobItem.Settings.IsOutputPathSet() && !IsJobProcessingOrPending(InJobItem.Id);
}

bool STmvMediaTranscoderJobControls::CanStartJobs() const
{
	UTmvMediaTranscodeList* List = ListHandle ? ListHandle->Get() : nullptr;
	if (!List)
	{
		return false;
	}

	bool bHasStartableJobs = false;

	// Check that we don't have any items already started or that is not configured to run.
	for (const int32 SelectedItem : ListHandle->GetCurrentSelection())
	{
		if (List->IsValidItemIndex(SelectedItem))
		{
			if (!CanStartJobItem(List->GetItem(SelectedItem)))
			{
				return false;
			}

			bHasStartableJobs = true;
		}
	}

	return bHasStartableJobs;
}

FReply STmvMediaTranscoderJobControls::OnStartJobs()
{
	UTmvMediaTranscodeList* List = ListHandle ? ListHandle->Get() : nullptr;
	if (!List)
	{
		return FReply::Handled();
	}

	TArray<int32> SelectedItems = ListHandle->GetCurrentSelection();
	for (int32 SelectedItem : SelectedItems)
	{
		if (List->IsValidItemIndex(SelectedItem))
		{
			const FTmvMediaTranscodeListItem& JobItem = List->GetItem(SelectedItem);
		
			if (!CanStartJobItem(JobItem))
			{
				continue;
			}
			
			UTmvMediaTranscodeJob* NewJob = UE::TmvMediaEditor::Transcode::MakeJob(&JobItem);
			if (!CurrentTranscodeJob)
			{
				CurrentTranscodeJob.Reset(NewJob);
				CurrentTranscodeJob->SetNotificationHandler(MakeShared<FTmvMediaTranscodeNotificationSafe>());
				CurrentTranscodeJob->Start(FApp::GetCurrentTime());
			}
			else
			{
				// Since we only run one job at a time, the other jobs will go to the pending list.
				PendingTranscodeJobs.Add(TStrongObjectPtr<UTmvMediaTranscodeJob>(NewJob));
			}
		}
	}

	return FReply::Handled();
}

bool STmvMediaTranscoderJobControls::CanCancelJobs() const
{
	return IsProcessing();
}

FReply STmvMediaTranscoderJobControls::OnCancelJobs()
{
	const double CurrentTime = FApp::GetCurrentTime();
	
	if (CurrentTranscodeJob.IsValid())
	{
		// Stop will return immediately, but the task is still stopping. 
		CurrentTranscodeJob->RequestStop(CurrentTime, ETmvMediaTranscodeJobStopReason::Cancelled);
	}

	// Forget all pending jobs too.
	for (const TStrongObjectPtr<UTmvMediaTranscodeJob>& PendingJob : PendingTranscodeJobs )
	{
		PendingJob->Discard(CurrentTime);
	}
	PendingTranscodeJobs.Reset();

	return FReply::Handled();
}

void STmvMediaTranscoderJobControls::CleanUp()
{
	const double CurrentTime = FApp::GetCurrentTime();

	if (CurrentTranscodeJob.IsValid())
	{
		UE::TmvMediaEditor::Transcode::CleanupJob(CurrentTranscodeJob.Get(), CurrentTime);
		CurrentTranscodeJob.Reset();
	}
	
	// Also discard all pending jobs.
	for (const TStrongObjectPtr<UTmvMediaTranscodeJob>& PendingJob : PendingTranscodeJobs )
	{
		PendingJob->Discard(CurrentTime);
	}
	PendingTranscodeJobs.Reset();
}

#undef LOCTEXT_NAMESPACE
