// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/MetaHumanDepthGeneratorNotifier.h"

#include "Async/Async.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Text.h"
#include "OutputLogModule.h"
#include "Widgets/Notifications/SNotificationList.h"

#include <atomic>

#define LOCTEXT_NAMESPACE "MetaHumanDepthGeneratorNotifier"

class FMetaHumanDepthGeneratorNotifier::FImpl
{
public:

	explicit FImpl(const FText& InTitle);
	~FImpl();

	FImpl(const FImpl&) = delete;
	FImpl& operator=(const FImpl&) = delete;

	/** Game thread. Opens the pending toast, or does nothing when Slate is unavailable. */
	void StartShowing();

	/** Attaches a hyperlink button to the notification. */
	void AttachButton(const FText& InButtonText, FSimpleDelegate InButtonDelegate);

	/**
	 * Records the latest processed count from any thread.
	 *
	 * @return true when the caller should schedule a game-thread flush. False is the common answer on a
	 *         busy pipeline - the throttle window is still open, a flush is already pending, or the run
	 *         has finished - and costs only a couple of atomic loads, so a per-frame caller does not pay
	 *         to schedule work that would be discarded.
	 */
	bool StoreProgress(int32 InCompletedFrameCount);

	/**
	 * Records the total from any thread. Returns whether a flush should be scheduled.
	 *
	 * Deliberately ignores the throttle window: this arrives once, before the first progress report, and
	 * turns a bare count into a ratio, so it is worth showing immediately.
	 */
	bool StoreTotalFrameCount(int32 InTotalFrameCount);

	/** Claims the single completion from any thread. Returns false when one already happened. */
	bool ClaimFinish();

	/** Game thread. Writes the pending counts into the toast. Already rate-limited by its scheduler. */
	void FlushProgress();

	/** Game thread. Writes the final message and lets the toast fade. */
	void Finish(const FText& InMessage, bool bInSucceeded);

private:

	FText BuildProgressText() const;

	FText Title;

	/** Game thread only. Null when Slate is unavailable or the toast has already settled. */
	TSharedPtr<SNotificationItem> ActiveItem;

	std::atomic<int32> CompletedFrameCount{ 0 };
	std::atomic<int32> TotalFrameCount{ 0 };

	/**
	 * Earliest time another progress flush may be scheduled.
	 *
	 * The throttle lives here, on the producer side, rather than in FlushProgress: the game thread drains
	 * its queue fast enough that bUpdateQueued is usually clear again by the next frame, so a throttle
	 * applied after the hop would still allocate and post a task per frame only to discard it.
	 */
	std::atomic<double> NextUpdateTime{ 0.0 };

	/**
	 * Set while a game-thread flush is already scheduled.
	 *
	 * Backstop for the case the throttle cannot cover: a game thread stalled for longer than the window,
	 * where waiting flushes would otherwise pile up behind it.
	 */
	std::atomic<bool> bUpdateQueued{ false };

	/** Set by the first Finish, after which progress reports are ignored. */
	std::atomic<bool> bFinished{ false };

	double StartTime = 0.0;

	/** Throttle on-screen text updates; per-frame churn is wasted Slate work. */
	static constexpr double UpdateThrottleSeconds = 0.25;
};

TSharedRef<FMetaHumanDepthGeneratorNotifier> FMetaHumanDepthGeneratorNotifier::Attach(const FText& InTitle, TOptional<FButtonInfo> InButtonInfo)
{
	check(IsInGameThread());

	TSharedRef<FMetaHumanDepthGeneratorNotifier> Notifier = MakeShared<FMetaHumanDepthGeneratorNotifier>(InTitle, FPrivateToken());
	Notifier->Impl->StartShowing();

	if (InButtonInfo.IsSet())
	{
		FButtonInfo ButtonInfo = MoveTemp(InButtonInfo.GetValue());
		Notifier->Impl->AttachButton(ButtonInfo.Text, MoveTemp(ButtonInfo.Delegate));
	}

	return Notifier;
}

FMetaHumanDepthGeneratorNotifier::FMetaHumanDepthGeneratorNotifier(const FText& InTitle, FPrivateToken)
	: Impl(MakePimpl<FImpl>(InTitle))
{
}

FMetaHumanDepthGeneratorNotifier::~FMetaHumanDepthGeneratorNotifier() = default;

void FMetaHumanDepthGeneratorNotifier::RunOnGameThread(TUniqueFunction<void(FImpl&)> InWork)
{
	if (IsInGameThread())
	{
		InWork(*Impl);
		return;
	}

	AsyncTask(ENamedThreads::GameThread, [Self = AsShared(), Work = MoveTemp(InWork)]() mutable
	{
		Work(*Self->Impl);
	});
}

void FMetaHumanDepthGeneratorNotifier::SetTotalFrameCount(int32 InTotalFrameCount)
{
	if (!Impl->StoreTotalFrameCount(InTotalFrameCount))
	{
		return;
	}

	RunOnGameThread([](FImpl& InImpl)
	{
		InImpl.FlushProgress();
	});
}

void FMetaHumanDepthGeneratorNotifier::UpdateProgress(int32 InCompletedFrameCount)
{
	if (!Impl->StoreProgress(InCompletedFrameCount))
	{
		return;
	}

	RunOnGameThread([](FImpl& InImpl)
	{
		InImpl.FlushProgress();
	});
}

void FMetaHumanDepthGeneratorNotifier::FinishSuccess(const FText& InMessage)
{
	if (!Impl->ClaimFinish())
	{
		return;
	}

	RunOnGameThread([Message = InMessage](FImpl& InImpl)
	{
		InImpl.Finish(Message, true);
	});
}

void FMetaHumanDepthGeneratorNotifier::FinishFailure(const FText& InMessage)
{
	if (!Impl->ClaimFinish())
	{
		return;
	}

	RunOnGameThread([Message = InMessage](FImpl& InImpl)
	{
		InImpl.Finish(Message, false);
	});
}

FMetaHumanDepthGeneratorNotifier::FImpl::FImpl(const FText& InTitle)
	: Title(InTitle)
	, StartTime(FPlatformTime::Seconds())
{
}

FMetaHumanDepthGeneratorNotifier::FImpl::~FImpl()
{
	if (!ActiveItem.IsValid())
	{
		return;
	}

	// The last reference to the notifier can be released on a worker, so the toast cannot simply be
	// expired here. Hand it to the game thread and let the final release happen there; if that never
	// runs because the engine is shutting down, the toast dies with the notification manager anyway.
	auto ExpireAbandonedToast = [](TSharedPtr<SNotificationItem> InItem)
	{
		if (InItem->GetCompletionState() == SNotificationItem::CS_Pending)
		{
			InItem->SetText(LOCTEXT("DepthAbandoned", "Depth generation ended without reporting a result."));
			InItem->SetHyperlink(nullptr);
			InItem->SetSubText(FText::GetEmpty());
			InItem->SetCompletionState(SNotificationItem::CS_Fail);
		}

		InItem->ExpireAndFadeout();
	};

	if (IsInGameThread())
	{
		ExpireAbandonedToast(MoveTemp(ActiveItem));
		return;
	}

	AsyncTask(ENamedThreads::GameThread, [Item = MoveTemp(ActiveItem), ExpireAbandonedToast]() mutable
	{
		ExpireAbandonedToast(MoveTemp(Item));
	});
}

void FMetaHumanDepthGeneratorNotifier::FImpl::StartShowing()
{
	check(IsInGameThread());

	// A commandlet or a cooked run has no notification manager to talk to. Leaving ActiveItem null makes
	// every later call a no-op, which is why none of them need their own headless guard.
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	FNotificationInfo Info(Title);
	Info.bFireAndForget = false;
	Info.bUseSuccessFailIcons = true;
	Info.bUseThrobber = true;
	Info.bUseLargeFont = false;
	Info.FadeOutDuration = 1.0f;
	Info.ExpireDuration = 4.0f;

	ActiveItem = FSlateNotificationManager::Get().AddNotification(Info);

	if (ActiveItem.IsValid())
	{
		ActiveItem->SetCompletionState(SNotificationItem::CS_Pending);
		ActiveItem->SetSubText(LOCTEXT("DepthStarting", "Starting..."));
	}
}

void FMetaHumanDepthGeneratorNotifier::FImpl::AttachButton(const FText& InButtonText, FSimpleDelegate InButtonDelegate)
{
	check(IsInGameThread());

	if (!ActiveItem.IsValid())
	{
		return;
	}

	SNotificationItem::ECompletionState CompletionState = ActiveItem->GetCompletionState();
	if (CompletionState != SNotificationItem::CS_Pending)
	{
		return;
	}

	ActiveItem->SetHyperlink(InButtonDelegate, InButtonText);
}

bool FMetaHumanDepthGeneratorNotifier::FImpl::StoreProgress(int32 InCompletedFrameCount)
{
	// Stored unconditionally even when the update is throttled away, so whichever flush does run reports
	// the newest count rather than the one that happened to win a window.
	CompletedFrameCount.store(InCompletedFrameCount, std::memory_order_relaxed);

	if (bFinished.load(std::memory_order_acquire))
	{
		return false;
	}

	const double Now = FPlatformTime::Seconds();
	double AllowedFrom = NextUpdateTime.load(std::memory_order_acquire);

	if (Now < AllowedFrom)
	{
		return false;
	}

	// Claims the window, so concurrent reporters cannot both schedule from the same one. Losing the
	// exchange means another thread just took it, which is exactly the flush this call wanted.
	if (!NextUpdateTime.compare_exchange_strong(AllowedFrom, Now + UpdateThrottleSeconds, std::memory_order_acq_rel))
	{
		return false;
	}

	return !bUpdateQueued.exchange(true, std::memory_order_acq_rel);
}

bool FMetaHumanDepthGeneratorNotifier::FImpl::StoreTotalFrameCount(int32 InTotalFrameCount)
{
	TotalFrameCount.store(InTotalFrameCount, std::memory_order_relaxed);

	if (bFinished.load(std::memory_order_acquire))
	{
		return false;
	}

	return !bUpdateQueued.exchange(true, std::memory_order_acq_rel);
}

bool FMetaHumanDepthGeneratorNotifier::FImpl::ClaimFinish()
{
	return !bFinished.exchange(true, std::memory_order_acq_rel);
}

FText FMetaHumanDepthGeneratorNotifier::FImpl::BuildProgressText() const
{
	const int32 Completed = CompletedFrameCount.load(std::memory_order_relaxed);
	const int32 Total = TotalFrameCount.load(std::memory_order_relaxed);

	if (Total > 0)
	{
		return FText::Format(
			LOCTEXT("DepthProgressRatioFmt", "Processed {0} / {1} frames..."),
			FText::AsNumber(Completed),
			FText::AsNumber(Total));
	}

	return FText::Format(LOCTEXT("DepthProgressFmt", "Processed {0} frames..."), FText::AsNumber(Completed));
}

void FMetaHumanDepthGeneratorNotifier::FImpl::FlushProgress()
{
	check(IsInGameThread());

	// Cleared before the early returns below so that a report arriving during this flush can still queue
	// the next one; dropping the flag late would strand the most recent count.
	bUpdateQueued.store(false, std::memory_order_release);

	if (!ActiveItem.IsValid() || bFinished.load(std::memory_order_acquire))
	{
		return;
	}

	ActiveItem->SetSubText(BuildProgressText());
}

void FMetaHumanDepthGeneratorNotifier::FImpl::Finish(const FText& InMessage, bool bInSucceeded)
{
	check(IsInGameThread());

	if (!ActiveItem.IsValid())
	{
		return;
	}

	const double ElapsedSeconds = FPlatformTime::Seconds() - StartTime;

	ActiveItem->SetCompletionState(bInSucceeded ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	ActiveItem->SetText(InMessage);
	ActiveItem->SetSubText(FText::Format(
		LOCTEXT("DepthElapsedFmt", "{0} frames in {1}s."),
		FText::AsNumber(CompletedFrameCount.load(std::memory_order_relaxed)),
		FText::AsNumber(FMath::RoundToInt(ElapsedSeconds))));

	if (!bInSucceeded)
	{
		// TryGet rather than a checked load: the link is clicked long after this runs, and a missing
		// output log should do nothing rather than take the editor down over a diagnostic convenience.
		ActiveItem->SetHyperlink(FSimpleDelegate::CreateLambda([]()
		{
			if (FOutputLogModule* OutputLogModule = FOutputLogModule::TryGet())
			{
				OutputLogModule->FocusOutputLog();
			}
		}), LOCTEXT("DepthOpenOutputLog", "Open Output Log"));
	}
	else
	{
		ActiveItem->SetHyperlink(nullptr);
	}

	ActiveItem->ExpireAndFadeout();
	ActiveItem.Reset();
}

#undef LOCTEXT_NAMESPACE
