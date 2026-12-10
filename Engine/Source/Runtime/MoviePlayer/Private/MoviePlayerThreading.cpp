// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MoviePlayerThreading.h"
#include "MoviePlayer.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/ScopeLock.h"
#include "Framework/Application/SlateApplication.h"
#include "DefaultGameMoviePlayer.h"
#include "HAL/PlatformApplicationMisc.h"
#include "DynamicRHI.h"
#include "HAL/IConsoleManager.h"
#include "RenderingThread.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Timespan.h"
#include "MoviePlayerProxy.h"

FThreadSafeCounter FSlateLoadingSynchronizationMechanism::LoadingThreadInstanceCounter;

static TAutoConsoleVariable<bool> CVarMoviePlayerFrameExactLoadingThread(
	TEXT("MoviePlayer.FrameExactLoadingThread"),
	false,
	TEXT("Loading thread shows every movie picture exactly once and hands back without delay: it ticks the movie streamer right before each draw (off: the render thread ticks it whenever it gets to it, before or after the draw, dropping or repeating a picture), and its shutdown wakes it instead of waiting out its frame sleep."),
	ECVF_Default);

bool IsFrameExactLoadingThread()
{
	return CVarMoviePlayerFrameExactLoadingThread.GetValueOnAnyThread();
}

/**
 * The Slate thread is simply run on a worker thread.
 * Slate is run on another thread because the game thread (where Slate is usually run)
 * is blocked loading things. Slate is very modular, which makes it very easy to run on another
 * thread with no adverse effects.
 * It does not enqueue render commands, because the RHI is not thread safe. Thus, it waits to
 * enqueue render commands until the render thread tickables ticks, and then it calls them there.
 */
class FSlateLoadingThreadTask : public FRunnable
{
public:
	FSlateLoadingThreadTask(class FSlateLoadingSynchronizationMechanism& InSyncMechanism)
		: SyncMechanism(&InSyncMechanism)
	{
	}

	/** FRunnable interface */
	virtual bool Init() override;
	virtual uint32 Run() override;
	virtual void Exit() override;
	virtual void Stop() override;
private:
	/** Hold a handle to our parent sync mechanism which handles all of our threading locks */
	class FSlateLoadingSynchronizationMechanism* SyncMechanism;
};



FSlateLoadingSynchronizationMechanism::FSlateLoadingSynchronizationMechanism(
	TSharedPtr<FMoviePlayerWidgetRenderer, ESPMode::ThreadSafe> InWidgetRenderer, 
	const TSharedPtr<IMovieStreamer, ESPMode::ThreadSafe>& InMovieStreamer, bool bInRequireMovieFrame)
	: WidgetRenderer(InWidgetRenderer)
	, MovieStreamer(InMovieStreamer)
	, bRequireMovieFrame(bInRequireMovieFrame)
{
	// Only waited on when MoviePlayer.FrameExactLoadingThread is on, so for everyone else these events change nothing.
	SlateLoopWakeEvent = FPlatformProcess::GetSynchEventFromPool(false);
	DrawPassTakenEvent = FPlatformProcess::GetSynchEventFromPool(false);
}

FSlateLoadingSynchronizationMechanism::~FSlateLoadingSynchronizationMechanism()
{
	DestroySlateThread();
	FPlatformProcess::ReturnSynchEventToPool(SlateLoopWakeEvent);
	FPlatformProcess::ReturnSynchEventToPool(DrawPassTakenEvent);
}

void FSlateLoadingSynchronizationMechanism::Initialize()
{
	check(IsInGameThread());

	ResetSlateDrawPassEnqueued();
	SetSlateMainLoopRunning();

	bMainLoopRunning = true;

	FString ThreadName = "SlateLoadingThread";
	ThreadName.AppendInt(LoadingThreadInstanceCounter.Increment());

	SlateRunnableTask = new FSlateLoadingThreadTask( *this );
	SlateLoadingThread = FRunnableThread::Create(SlateRunnableTask, *ThreadName);
}

void FSlateLoadingSynchronizationMechanism::DestroySlateThread()
{
	check(IsInGameThread());

	if (SlateLoadingThread)
	{
		IsRunningSlateMainLoop.Reset();

		// Opt-in behavior (MoviePlayer.FrameExactLoadingThread): wake the loop right away so the switch back to the game does not wait out up to a frame of sleep.
		if (IsFrameExactLoadingThread())
		{
			SlateLoopWakeEvent->Trigger();
		}

		while (bMainLoopRunning)
		{
			FPlatformApplicationMisc::PumpMessages(false);

			FPlatformProcess::Sleep(0.001f);
		}

		delete SlateLoadingThread;
		delete SlateRunnableTask;
		SlateLoadingThread = nullptr;
		SlateRunnableTask = nullptr;
	}
}

void FSlateLoadingSynchronizationMechanism::RequestSlateThreadStop()
{
	IsRunningSlateMainLoop.Reset();

	if (SlateLoopWakeEvent != nullptr)
	{
		SlateLoopWakeEvent->Trigger();
	}
}

bool FSlateLoadingSynchronizationMechanism::IsSlateDrawPassEnqueued()
{
	return IsSlateDrawEnqueued.GetValue() != 0;
}

void FSlateLoadingSynchronizationMechanism::SetSlateDrawPassEnqueued()
{
	IsSlateDrawEnqueued.Set(1);
}

void FSlateLoadingSynchronizationMechanism::ResetSlateDrawPassEnqueued()
{
	IsSlateDrawEnqueued.Reset();

	// Nobody waits on this unless MoviePlayer.FrameExactLoadingThread is on, so the trigger is free otherwise.
	DrawPassTakenEvent->Trigger();
}

bool FSlateLoadingSynchronizationMechanism::IsSlateMainLoopRunning()
{
	return IsRunningSlateMainLoop.GetValue() != 0;
}

void FSlateLoadingSynchronizationMechanism::SetSlateMainLoopRunning()
{
	IsRunningSlateMainLoop.Set(1);
}

void FSlateLoadingSynchronizationMechanism::ResetSlateMainLoopRunning()
{
	IsRunningSlateMainLoop.Reset();
}

void FSlateLoadingSynchronizationMechanism::SlateThreadInitFailed()
{
	bMainLoopRunning = false;
}

bool FSlateLoadingSynchronizationMechanism::IsLoadingThreadIdle()
{
	if (bStreamerTickInFlight || !RenderCycleCS.TryLock())
	{
		return false;
	}

	RenderCycleCS.Unlock();
	return true;
}

void FSlateLoadingSynchronizationMechanism::SlateThreadRunMainLoop()
{
	double LastTime = FPlatformTime::Seconds();

	while (IsSlateMainLoopRunning())
	{
		// Test to ensure that we are still the SlateLoadingThread
		checkCode(
			const int32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();
			const int32 PreviousThreadId = FPlatformAtomics::InterlockedCompareExchange((int32*)&GSlateLoadingThreadId, CurrentThreadId, CurrentThreadId);
			check(PreviousThreadId == CurrentThreadId)
		);

		double CurrentTime = FPlatformTime::Seconds();
		double DeltaTime = CurrentTime - LastTime;

		// 60 fps max
		const double MaxTickRate = 1.0/60.0f;

		const double TimeToWait = MaxTickRate - DeltaTime;

		if( TimeToWait > 0 )
		{
			// Cap the loop at 60fps. With MoviePlayer.FrameExactLoadingThread on, shutting it down can wake it early.
			if (IsFrameExactLoadingThread())
			{
				SlateLoopWakeEvent->Wait(FTimespan::FromSeconds(TimeToWait));
			}
			else
			{
				FPlatformProcess::Sleep((float)TimeToWait);
			}

			CurrentTime = FPlatformTime::Seconds();
			DeltaTime = CurrentTime - LastTime;
		}

		if (FSlateApplication::IsInitialized() && !IsSlateDrawPassEnqueued())
		{
			// Tick engine stuff.
			if (MovieStreamer.IsValid())
			{
				// Raised before the suspend check, so SuspendRendering either sees it and waits or this thread sees the suspend.
				bStreamerTickInFlight = true;

				if (!FMoviePlayerProxy::IsRenderingSuspended())
				{
					MovieStreamer->TickPreEngine();
					MovieStreamer->TickPostEngine();
				}

				bStreamerTickInFlight = false;
			}

			// Slate ticks take their own lock before the renderer lock on the game thread too.
			if (!GDynamicRHI || !GDynamicRHI->RHIIsRenderingSuspended())
			{
				FSlateApplication::Get().Tick(ESlateTickType::Time);
			}

			FSlateRenderer* MainSlateRenderer = FSlateApplication::Get().GetRenderer();
			FScopeLock ScopeLock(MainSlateRenderer->GetResourceCriticalSection());
			FScopeLock RenderCycleLock(&RenderCycleCS);

			// No pass is flagged while suspended, so a teardown while suspended has nothing to wait on.
			if (!FMoviePlayerProxy::IsRenderingSuspended())
			{
				// Opt-in behavior (MoviePlayer.FrameExactLoadingThread): the movie moves on exactly once right before each draw, so every picture is shown once. Otherwise the render thread ticks it whenever it gets to it, which can land before or after the draw and drop or repeat a picture.
				if (IsFrameExactLoadingThread())
				{
					ENQUEUE_RENDER_COMMAND(TickMovieStreamerBeforeSlateDraw)([DeltaTime](FRHICommandListImmediate& RHICmdList)
					{
						// The movie player can be torn down while this command is still queued.
						if (FDefaultGameMoviePlayer* DefaultMoviePlayer = FDefaultGameMoviePlayer::Get())
						{
							DefaultMoviePlayer->TickStreamerBeforeSlateDraw(RHICmdList, (float)DeltaTime);
						}
					});
				}

				// Prevent a black flash during video transitions; skipping an empty picture adds no pause to playback.
				const TSharedPtr<ISlateViewport> MovieViewport = bRequireMovieFrame && MovieStreamer.IsValid() ? MovieStreamer->GetViewportInterface() : nullptr;
				const bool bSkipMoviePaint = bRequireMovieFrame && (!MovieViewport.IsValid() || MovieViewport->GetViewportRenderTargetTexture() == nullptr);

				if (!bSkipMoviePaint)
				{
					WidgetRenderer->DrawWindow((float)DeltaTime);
				}

				SetSlateDrawPassEnqueued();

				// Tick after rendering.
				if (MovieStreamer.IsValid())
				{
					MovieStreamer->TickPostRender();
				}
			}
		}

		LastTime = CurrentTime;
	}
	
	while (IsSlateDrawPassEnqueued())
	{
		// Wait for the render thread to take the last draw. With MoviePlayer.FrameExactLoadingThread on, this returns as soon as it does.
		if (IsFrameExactLoadingThread())
		{
			DrawPassTakenEvent->Wait(FTimespan::FromSeconds(1.0 / 60.0));
		}
		else
		{
			FPlatformProcess::Sleep(1.f / 60.f);
		}
	}
	
	bMainLoopRunning = false;
}


bool FSlateLoadingThreadTask::Init()
{
	// First thing to do is set the slate loading thread ID
	// This guarantees all systems know that a slate thread exists
	const int32 PreviousValue = FPlatformAtomics::InterlockedCompareExchange((int32*)&GSlateLoadingThreadId, FPlatformTLS::GetCurrentThreadId(), 0);

	bool bSuccess = PreviousValue == 0;
	ensureMsgf(bSuccess, TEXT("Only one system can use the SlateThread at the same time. GetMoviePlayer is not compatible with PreLoadScreen."));
	if (!bSuccess)
	{
		SyncMechanism->SlateThreadInitFailed();
	}
	return bSuccess;
}

uint32 FSlateLoadingThreadTask::Run()
{
	FTaskTagScope Scope(ETaskTag::ESlateThread);
	check( GSlateLoadingThreadId == FPlatformTLS::GetCurrentThreadId() );

	SyncMechanism->SlateThreadRunMainLoop();

	return 0;
}

void FSlateLoadingThreadTask::Exit()
{
	// Tear down the slate loading thread ID
	const int32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();
	const int32 PreviousThreadId = FPlatformAtomics::InterlockedCompareExchange((int32*)&GSlateLoadingThreadId, 0, CurrentThreadId);
	check(PreviousThreadId == CurrentThreadId);
}

void FSlateLoadingThreadTask::Stop()
{
	SyncMechanism->ResetSlateDrawPassEnqueued();
	SyncMechanism->ResetSlateMainLoopRunning();
}
