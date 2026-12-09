// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputReplayRecorder.h"

#include "Containers/StringConv.h"
#include "GenericPlatform/AsyncInputConsumer.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProperties.h"
#include "HAL/InputThread.h"
#include "HAL/PlatformTime.h"
#include "InputReplayLog.h"
#include "InputReplaySerialization.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/Archive.h"

/**
 * Registered with FGenericPlatformInputPump for one channel. Events are
 * delivered pre-timestamped by the producer; this just hands the whole
 * wrapper record to the recorder, sampling the OS cursor at drain time for
 * MouseMove (the payload carries no position and Slate will resolve the live
 * cursor on dispatch - drain-time is the closest available approximation).
 */
class FInputReplayRecorder::FPipelineConsumer final : public FAsyncInputConsumer
{
public:
	explicit FPipelineConsumer(FInputReplayRecorder& InRecorder)
		: Recorder(InRecorder)
	{
		// Keep every raw analog sample; coalescing exists for per-frame gameplay
		// consumers, and a recorder is exactly the documented telemetry case that
		// must not drop samples.
		bCoalesceAnalogAxisInput = false;
	}

	virtual void HandleInputEvent(const FGenericPlatformInputEvent& InEvent) override
	{
		TOptional<FVector2D> CursorSnapshot;
		if (InEvent.Payload.IsType<FInputEventMouseMove>() || InEvent.Payload.IsType<FInputEventCursorSet>())
		{
			TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
			if (App.IsValid() && App->Cursor.IsValid())
			{
				CursorSnapshot = App->Cursor->GetPosition();
			}
		}
		Recorder.RecordRawInputEvent(InEvent, CursorSnapshot);
	}

protected:
	virtual const TCHAR* GetConsumerName() const override
	{
		return TEXT("InputReplayRecorder");
	}

private:
	FInputReplayRecorder& Recorder;
};

FInputReplayRecorder::~FInputReplayRecorder()
{
	Stop();
}

bool FInputReplayRecorder::Start(const FString& InFilePath, bool bInWriteToFile, FString& OutError)
{
	check(IsInGameThread());

	if (bRecording)
	{
		OutError = TEXT("Already recording.");
		return false;
	}

	TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
	if (!App.IsValid())
	{
		OutError = TEXT("No platform application registered (headless process?).");
		return false;
	}

	bWriteToFile = bInWriteToFile;

	if (bWriteToFile)
	{
		// Distinguish "directory not writable" from "file not openable" so a console
		// storage-permission problem is diagnosable from the error alone.
		const FString Directory = FPaths::GetPath(InFilePath);
		if (!IFileManager::Get().MakeDirectory(*Directory, /*Tree*/ true) && !IFileManager::Get().DirectoryExists(*Directory))
		{
			OutError = FString::Printf(TEXT("Recording directory '%s' is not writable on this platform. Set Input.Replay.Directory to a writable path."), *Directory);
			return false;
		}

		FileWriter.Reset(IFileManager::Get().CreateFileWriter(*InFilePath, FILEWRITE_AllowRead));
		if (!FileWriter.IsValid())
		{
			OutError = FString::Printf(TEXT("Could not open '%s' for writing (directory exists but the file could not be created). Set Input.Replay.Directory to a writable path."), *InFilePath);
			return false;
		}
	}

	FilePath = InFilePath;
	StartCycles = FPlatformTime::Cycles64();
	EventCount = 0;
	LastFlushSeconds = 0.0;
	bHasUnflushedBytes = false;
	{
		// A straggler from the previous session would otherwise carry a
		// timestamp computed against the old StartCycles into this file.
		FScopeLock Lock(&PendingEventsLock);
		PendingEvents.Reset();
	}

	RecordingHeader = FInputReplayFileHeader();
	RecordingHeader.BuildVersion = FApp::GetBuildVersion();
	RecordingHeader.Platform = FPlatformProperties::IniPlatformName();
	RecordingHeader.RecordedAtUtc = FDateTime::UtcNow().ToIso8601();
	RecordingHeader.bInputThreadWasRunning = FInputThread::IsRunning();

	FDisplayMetrics DisplayMetrics;
	FDisplayMetrics::RebuildDisplayMetrics(DisplayMetrics);
	RecordingHeader.PrimaryDisplaySize = FIntPoint(DisplayMetrics.PrimaryDisplayWidth, DisplayMetrics.PrimaryDisplayHeight);

	if (bWriteToFile)
	{
		const FString HeaderLine = UE::InputReplay::HeaderToJsonLine(RecordingHeader) + LINE_TERMINATOR;
		const FTCHARToUTF8 HeaderUtf8(*HeaderLine);
		FileWriter->Serialize(const_cast<ANSICHAR*>(HeaderUtf8.Get()), HeaderUtf8.Length());
	}

	bRecording = true;
	ArmSource();

	UE_LOGF(LogInputReplay, Log, "Recording input to '%ls' (%ls source).", *FilePath, bPipelineSourceActive ? TEXT("input-thread pipeline") : TEXT("direct handler"));
	return true;
}

void FInputReplayRecorder::Stop()
{
	check(IsInGameThread());

	if (!bRecording)
	{
		return;
	}

	const double ElapsedSeconds = GetElapsedSeconds();

	DisarmSource();
	WritePendingEvents();

	// Null in streaming mode (no file was opened); guard rather than deref.
	if (FileWriter.IsValid())
	{
		FileWriter->Close();
		FileWriter.Reset();
	}
	bRecording = false;

	UE_LOGF(LogInputReplay, Log, "Stopped recording '%ls' (%d events, %.2fs).", *FilePath, EventCount, ElapsedSeconds);
}

double FInputReplayRecorder::GetElapsedSeconds() const
{
	if (!bRecording)
	{
		return 0.0;
	}
	return FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles);
}

void FInputReplayRecorder::Tick()
{
	check(IsInGameThread());

	// Drain parked consumers here on the game thread and release each once we
	// are the last holder, so queued window-carrying events never get destroyed
	// on the input thread. Runs even when idle - retirements can outlive the
	// recording that created them.
	//
	// Flag the drain so RecordRawInputEvent discards stragglers that predate the
	// current recording: their producer timestamps are older than StartCycles and
	// would otherwise be clamped to 0.0 and written into a newer file.
	bDrainingRetiredConsumers = true;
	for (int32 Index = PendingConsumerRelease.Num() - 1; Index >= 0; --Index)
	{
		PendingConsumerRelease[Index]->ProcessQueuedEvents();
		if (PendingConsumerRelease[Index].GetSharedReferenceCount() == 1)
		{
			PendingConsumerRelease.RemoveAtSwap(Index);
		}
	}
	bDrainingRetiredConsumers = false;

	if (!bRecording)
	{
		return;
	}

	// Re-arm when input.UseInputThread was toggled since the last frame. Polling
	// the actual thread state (not the CVar) keeps us ordered after
	// FInputThread::ReconcileInputPipeline, which runs on the game thread too.
	const bool bPipelineNow = FInputThread::IsRunning();
	if (bPipelineNow != bPipelineSourceActive)
	{
		UE_LOGF(LogInputReplay, Log, "input.UseInputThread changed mid-recording; switching to %ls source.", bPipelineNow ? TEXT("input-thread pipeline") : TEXT("direct handler"));
		DisarmSource();
		ArmSource();
	}
	else if (!bSourceArmed)
	{
		// The previous attempt failed (platform application transiently
		// unavailable); keep retrying rather than silently recording nothing.
		ArmSource();
	}

	if (PlatformConsumer.IsValid())
	{
		PlatformConsumer->ProcessQueuedEvents();
	}
	if (GameConsumer.IsValid())
	{
		GameConsumer->ProcessQueuedEvents();
	}

	WritePendingEvents();
}

void FInputReplayRecorder::RecordRawInputEvent(const FGenericPlatformInputEvent& Event, const TOptional<FVector2D>& CursorSnapshot)
{
	// See the class comment: both sources deliver on the game thread. Fire
	// once and loudly if a platform ever violates that; the lock below keeps
	// the violation memory-safe in the meantime.
	ensureMsgf(IsInGameThread(), TEXT("Input replay recording sink called off the game thread; recording order is no longer guaranteed."));

	// A straggler drained from a retired consumer belongs to whatever recording
	// was active when it was produced. Drop it unless it falls inside the current
	// recording's window; otherwise its pre-StartCycles (or unstamped) timestamp
	// would be clamped to 0.0 and written into a newer file - the contamination
	// Start()'s PendingEvents reset exists to prevent.
	if (bDrainingRetiredConsumers && (!bRecording || Event.EventTimestamp == 0u || Event.EventTimestamp <= StartCycles))
	{
		return;
	}

	FInputReplayEvent ReplayEvent;

	// A zero timestamp means the producer never stamped it; fall back to now.
	const uint64 Timestamp = (Event.EventTimestamp != 0u) ? Event.EventTimestamp : FPlatformTime::Cycles64();
	ReplayEvent.TimeSeconds = (Timestamp > StartCycles) ? FPlatformTime::ToSeconds64(Timestamp - StartCycles) : 0.0;
	ReplayEvent.Channel = Event.Channel;
	ReplayEvent.Payload = Event.Payload;
	ReplayEvent.CursorSnapshot = CursorSnapshot;

	// Window pointers cannot be persisted and must not outlive this scope (the
	// game thread owns the canonical FGenericWindow strong ref). Note the
	// window's presence, then drop the reference.
	if (FInputEventMouseDown* MouseDown = ReplayEvent.Payload.TryGet<FInputEventMouseDown>())
	{
		ReplayEvent.bHadWindow = MouseDown->Window.IsValid();
		MouseDown->Window.Reset();
	}
	else if (FInputEventMouseDoubleClick* DoubleClick = ReplayEvent.Payload.TryGet<FInputEventMouseDoubleClick>())
	{
		ReplayEvent.bHadWindow = DoubleClick->Window.IsValid();
		DoubleClick->Window.Reset();
	}
	else if (FInputEventTouch* Touch = ReplayEvent.Payload.TryGet<FInputEventTouch>())
	{
		ReplayEvent.bHadWindow = Touch->Window.IsValid();
		Touch->Window.Reset();
	}

	OnEventCaptured.ExecuteIfBound(ReplayEvent);

	FScopeLock Lock(&PendingEventsLock);
	PendingEvents.Add(MoveTemp(ReplayEvent));
}

void FInputReplayRecorder::WritePendingEvents()
{
	TArray<FInputReplayEvent> EventsToWrite;
	{
		FScopeLock Lock(&PendingEventsLock);
		EventsToWrite = MoveTemp(PendingEvents);
		PendingEvents.Reset();
	}

	if (!FileWriter.IsValid())
	{
		return;
	}

	if (!EventsToWrite.IsEmpty())
	{
		FString Batch;
		for (const FInputReplayEvent& Event : EventsToWrite)
		{
			const FString Line = UE::InputReplay::EventToJsonLine(Event);
			UE_LOGF(LogInputReplay, Verbose, "Recorded %ls", *Line);
			Batch += Line;
			Batch += LINE_TERMINATOR;
		}

		const FTCHARToUTF8 BatchUtf8(*Batch);
		FileWriter->Serialize(const_cast<ANSICHAR*>(BatchUtf8.Get()), BatchUtf8.Length());
		EventCount += EventsToWrite.Num();
		bHasUnflushedBytes = true;
	}

	// Flush at most a few times a second, not every frame: a per-frame flush to
	// console storage stalls the game thread badly. This runs even on idle frames
	// (empty batch) so the last batch's bytes still reach disk within the interval
	// before a crash - the ~0.5s guarantee holds when input goes quiet, not just
	// while it keeps arriving.
	if (bHasUnflushedBytes)
	{
		constexpr double FlushIntervalSeconds = 0.5;
		const double NowSeconds = FPlatformTime::Seconds();
		if (NowSeconds - LastFlushSeconds >= FlushIntervalSeconds)
		{
			FileWriter->Flush();
			LastFlushSeconds = NowSeconds;
			bHasUnflushedBytes = false;
		}
	}
}

void FInputReplayRecorder::ArmSource()
{
	if (FInputThread::IsRunning())
	{
		ArmPipelineSource();
	}
	else
	{
		ArmDirectSource();
	}
}

void FInputReplayRecorder::DisarmSource()
{
	if (bPipelineSourceActive)
	{
		DisarmPipelineSource();
	}
	else
	{
		DisarmDirectSource();
	}
}

void FInputReplayRecorder::ArmPipelineSource()
{
	PlatformConsumer = MakeShared<FPipelineConsumer>(*this);
	GameConsumer = MakeShared<FPipelineConsumer>(*this);

	FGenericPlatformInputPump::Get().RegisterConsumer(PlatformConsumer.ToSharedRef(), EInputEventChannel::Platform);
	FGenericPlatformInputPump::Get().RegisterConsumer(GameConsumer.ToSharedRef(), EInputEventChannel::Game);

	bPipelineSourceActive = true;
	bSourceArmed = true;
}

void FInputReplayRecorder::DisarmPipelineSource()
{
	auto RetireConsumer = [this](TSharedPtr<FPipelineConsumer>& Consumer)
	{
		if (Consumer.IsValid())
		{
			FGenericPlatformInputPump::Get().UnregisterConsumer(Consumer.ToSharedRef());
			Consumer->ProcessQueuedEvents();
			// Park instead of release: the pump pins consumers outside its lock,
			// so a producer may still be mid-enqueue and must not become the last
			// holder (see PendingConsumerRelease).
			PendingConsumerRelease.Add(MoveTemp(Consumer));
		}
	};

	RetireConsumer(PlatformConsumer);
	RetireConsumer(GameConsumer);

	bPipelineSourceActive = false;
	bSourceArmed = false;
}

void FInputReplayRecorder::ArmDirectSource()
{
	TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
	if (!App.IsValid())
	{
		UE_LOGF(LogInputReplay, Warning, "Cannot install recording handler: no platform application.");
		return;
	}

	// Suspend brackets the handler swap per the FScopedSuspend contract; a no-op
	// when the thread is already stopped (the only way we get here).
	FInputThread::FScopedSuspend Suspend;

	WrapperHandler = MakeShared<FInputReplayRecordingMessageHandler>(App->GetMessageHandler(), App);
	WrapperHandler->SetSink(this);
	App->SetMessageHandler(WrapperHandler.ToSharedRef());

	bPipelineSourceActive = false;
	bSourceArmed = true;
}

void FInputReplayRecorder::DisarmDirectSource()
{
	bSourceArmed = false;

	if (!WrapperHandler.IsValid())
	{
		return;
	}

	WrapperHandler->SetSink(nullptr);

	TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();
	if (App.IsValid())
	{
		FInputThread::FScopedSuspend Suspend;

		if (&App->GetMessageHandler().Get() == WrapperHandler.Get())
		{
			App->SetMessageHandler(WrapperHandler->GetInnerHandler());
		}
		else
		{
			// Someone re-installed handlers over us (e.g. the input-thread
			// reconciler re-wrapping its captured handler). Removing the wrapper
			// blindly would corrupt the chain, so leave it stranded - but clear
			// consume as well as the sink so it degrades to a pure pass-through
			// rather than a permanent input black hole (see SetSink).
			WrapperHandler->SetConsumeRealInput(false);
			UE_LOGF(LogInputReplay, Warning, "Message handler chain changed while recording; leaving detached pass-through wrapper in place.");
		}
	}

	WrapperHandler.Reset();
}
