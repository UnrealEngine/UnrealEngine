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
#include "TmvMediaTranscodeTaskMakeMediaSource.h"
#include "Transcoder/TmvMediaTranscodeJob.h"
#include "Transcoder/TmvMediaTranscodeJobBuilder.h"
#include "Transcoder/TmvMediaTranscodeList.h"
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
					.Text(LOCTEXT("StartJobButtonLabel", "Start Selected Job(s)"))
					.ToolTipText(this, &STmvMediaTranscoderJobControls::GetStartJobsToolTip)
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

	UTmvMediaTranscodeJob* MakeJob(const FTmvMediaTranscodeListItem* InJobItem)
	{
		// Editor-only extension tasks get attached via the post-build hook.
		return FTmvMediaTranscodeJobBuilder(*InJobItem)
			.OnPostBuild(FOnTranscodeJobBuilt::CreateStatic(&UE::TmvMediaEditor::TranscodeTask::AddMakeOrUpdateMediaSourceTask))
			.Build();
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

FText STmvMediaTranscoderJobControls::GetStartJobsToolTip() const
{
	if (CanStartJobs())
	{
		return LOCTEXT("StartJobButtonToolTip", "Start transcoding selected jobs.");
	}
	
	// If the jobs can't be started, find why and drop a hint to the user in the tool tip.
	UTmvMediaTranscodeList* List = ListHandle ? ListHandle->Get() : nullptr;
	if (!List)
	{
		return LOCTEXT("StartJobButtonToolTip_InvalidListHandle", "Error: Invalid List Handle.");
	}

	FTextBuilder Reasons;
	Reasons.Indent();	// Indent our list of reasons.

	const TArray<int32> CurrentSelection = ListHandle->GetCurrentSelection();
	
	// Check that we don't have any items already started or that is not configured to run.
	for (const int32 SelectedItem : CurrentSelection)
	{
		if (List->IsValidItemIndex(SelectedItem))
		{
			const FTmvMediaTranscodeListItem& JobItem = List->GetItem(SelectedItem); 
			if (!CanStartJobItem(JobItem))
			{
				if (IsJobProcessingOrPending(JobItem.Id))
				{
					Reasons.AppendLineFormat(LOCTEXT("JobFailReason_IsProcessing", "-Item \"{0}\": Is already processing or pending."), FText::FromString(JobItem.Name));
				}
				else
				{
					if (!JobItem.Settings.IsInputPathSet())
					{
						Reasons.AppendLineFormat(LOCTEXT("JobFailReason_NoInputPath", "-Item \"{0}\": Input Path Not Set."), FText::FromString(JobItem.Name));
					}
					if (!JobItem.Settings.IsOutputPathSet())
					{
						Reasons.AppendLineFormat(LOCTEXT("JobFailReason_NoOutputPath", "-Item \"{0}\": Output Path Not Set."), FText::FromString(JobItem.Name));
					}
					if (JobItem.Settings.bMakeOutputAsset && JobItem.Settings.OutputAssetDirectory.Path.IsEmpty())
					{
						Reasons.AppendLineFormat(LOCTEXT("JobFailReason_NoOutputAssetDirectory", "-Item \"{0}\": Output Asset Directory Not Set."), FText::FromString(JobItem.Name));
					}
				}
				
				// Protection for too many items.
				if (Reasons.GetNumLines() > 20)
				{
					Reasons.AppendLine(LOCTEXT("JobFailReason_Ellipsis", "..."));
					break;
				}
			}
		}
	}
	
	if (CurrentSelection.IsEmpty() || Reasons.GetNumLines() == 0)
	{
		Reasons.AppendLine(LOCTEXT("StartJobButtonToolTip_NoSelectedJobs", "-Job selection is empty."));
	}

	return FText::Format(LOCTEXT("StartJobButtonToolTip_JobFailReasons", "Cannot start transcoding selected jobs:\n{0}"), Reasons.ToText());
}

bool STmvMediaTranscoderJobControls::CanStartJobItem(const FTmvMediaTranscodeListItem& InJobItem) const
{
	return UTmvMediaTranscodeList::ValidateJobItem(InJobItem)
		&& !IsJobProcessingOrPending(InJobItem.Id);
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
