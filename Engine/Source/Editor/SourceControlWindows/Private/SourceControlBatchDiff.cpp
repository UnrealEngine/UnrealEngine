// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SourceControlBatchDiff.h"

#include "Containers/Ticker.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Misc/MessageDialog.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "SourceControlBatchDiff"

namespace UE::SourceControlWindows::Private
{
	int32 GBatchDiffConfirmationThreshold = 10;
	FAutoConsoleVariableRef CVarBatchDiffConfirmationThreshold(
		TEXT("RevisionControl.BatchDiff.ConfirmationThreshold"),
		GBatchDiffConfirmationThreshold,
		TEXT("Opening more diffs than this at once asks for confirmation first. 0 or less never asks."));

	class FBatchedDiffTask : public TSharedFromThis<FBatchedDiffTask>
	{
	public:
		FBatchedDiffTask(TArray<TFunction<bool()>>&& InDiffs, int32 InNumFilesSkipped)
			: Diffs(MoveTemp(InDiffs))
			, NumFilesNotDiffed(InNumFilesSkipped)
		{
		}

		void Start()
		{
			FNotificationInfo Info(GetProgressText());
			Info.bFireAndForget = false;
			Info.ButtonDetails.Add(FNotificationButtonInfo(
				LOCTEXT("Cancel", "Cancel"),
				LOCTEXT("Cancel_Tooltip", "Stop opening the remaining diffs."),
				FSimpleDelegate::CreateSP(this, &FBatchedDiffTask::Cancel),
				SNotificationItem::CS_Pending));

			Notification = FSlateNotificationManager::Get().AddNotification(Info);
			if (Notification.IsValid())
			{
				Notification->SetCompletionState(SNotificationItem::CS_Pending);
			}

			// The ticker keeps the task alive until Tick() returns false.
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Task = AsShared()](float)
			{
				return Task->Tick();
			}));
		}

	private:
		bool Tick()
		{
			if (bCancelled || NextDiffIndex >= Diffs.Num())
			{
				Finish();
				return false;
			}

			if (Diffs[NextDiffIndex++]())
			{
				++NumDiffsOpened;
			}
			else
			{
				++NumFilesNotDiffed;
			}

			if (Notification.IsValid())
			{
				Notification->SetText(GetProgressText());
			}

			return true;
		}

		void Cancel()
		{
			bCancelled = true;
		}

		void Finish()
		{
			if (!Notification.IsValid())
			{
				return;
			}

			Notification->SetText(bCancelled
				? FText::Format(LOCTEXT("Cancelled", "Cancelled after opening {0} {0}|plural(one=diff,other=diffs)."), NumDiffsOpened)
				: FText::Format(LOCTEXT("Finished", "Opened {0} {0}|plural(one=diff,other=diffs)."), NumDiffsOpened));

			if (NumFilesNotDiffed > 0)
			{
				Notification->SetSubText(FText::Format(LOCTEXT("NotDiffed", "{0} {0}|plural(one=file,other=files) could not be diffed."), NumFilesNotDiffed));
			}

			Notification->SetCompletionState(!bCancelled && NumFilesNotDiffed == 0 ? SNotificationItem::CS_Success : SNotificationItem::CS_None);
			Notification->ExpireAndFadeout();
		}

		FText GetProgressText() const
		{
			return FText::Format(LOCTEXT("Progress", "Opening diffs ({0}/{1})..."), NextDiffIndex, Diffs.Num());
		}

		TArray<TFunction<bool()>> Diffs;
		TSharedPtr<SNotificationItem> Notification;
		int32 NextDiffIndex = 0;
		int32 NumDiffsOpened = 0;
		int32 NumFilesNotDiffed = 0;
		bool bCancelled = false;
	};
}

bool UE::SourceControlWindows::ConfirmBatchedDiffs(int32 InNumDiffs)
{
	const int32 Threshold = Private::GBatchDiffConfirmationThreshold;
	if (Threshold <= 0 || InNumDiffs <= Threshold)
	{
		return true;
	}

	const FText DialogText = FText::Format(LOCTEXT("ConfirmDiffs", "This will open {0} diffs. Assets need to be loaded to be diffed, which may take a while.\n\nContinue?"), InNumDiffs);
	const FText DialogTitle = LOCTEXT("ConfirmDiffs_Title", "Confirm diffing files");
	return FMessageDialog::Open(EAppMsgType::OkCancel, EAppReturnType::Ok, DialogText, DialogTitle) == EAppReturnType::Ok;
}

void UE::SourceControlWindows::OpenBatchedDiffs(TArray<TFunction<bool()>>&& InDiffs, int32 InNumFilesSkipped)
{
	if (InDiffs.IsEmpty())
	{
		if (InNumFilesSkipped > 0)
		{
			FNotificationInfo Info(LOCTEXT("NothingToDiff", "Nothing to diff."));
			Info.SubText = FText::Format(LOCTEXT("NothingToDiff_SubText", "{0} {0}|plural(one=file,other=files) could not be diffed."), InNumFilesSkipped);
			Info.ExpireDuration = 5.f;
			FSlateNotificationManager::Get().AddNotification(Info);
		}
		return;
	}

	MakeShared<Private::FBatchedDiffTask>(MoveTemp(InDiffs), InNumFilesSkipped)->Start();
}

#undef LOCTEXT_NAMESPACE
