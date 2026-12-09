// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MessageBusInputDebugSession.h"

#include "HAL/FileManager.h"
#include "MessageEndpointBuilder.h"
#include "Misc/App.h"
#include "Misc/Base64.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "UObject/Class.h"

#define LOCTEXT_NAMESPACE "MessageBusInputDebugSession"

DEFINE_LOG_CATEGORY_STATIC(LogPlayerInputDebuggerUI, Log, All);

namespace UE::PlayerInputDebugger
{
	TSharedRef<IInputDebugSession> CreateMessageBusSession(
		const FPlayerInputDebuggerServicePong& InstanceInfo, const FMessageAddress& ServiceAddress)
	{
		return MakeShared<FMessageBusInputDebugSession>(InstanceInfo, ServiceAddress);
	}
}

FMessageBusInputDebugSession::FMessageBusInputDebugSession(const FPlayerInputDebuggerServicePong& InInstanceInfo, const FMessageAddress& InServiceAddress)
	: InstanceInfo(InInstanceInfo)
	, ServiceAddress(InServiceAddress)
{
	CapabilityFlags = InInstanceInfo.CapabilityFlags;
}

FMessageBusInputDebugSession::~FMessageBusInputDebugSession()
{
	Disconnect();
}

void FMessageBusInputDebugSession::Connect()
{
	check(IsInGameThread());

	if (Endpoint.IsValid())
	{
		return;
	}

	Endpoint = FMessageEndpoint::Builder(TEXT("FMessageBusInputDebugSession"))
		.Handling<FPlayerInputDebuggerSubscribeAck>(this, &FMessageBusInputDebugSession::HandleSubscribeAck)
		.Handling<FPlayerInputDebuggerEventBatch>(this, &FMessageBusInputDebugSession::HandleEventBatch)
		.Handling<FPlayerInputDebuggerDeviceSnapshot>(this, &FMessageBusInputDebugSession::HandleDeviceSnapshot)
		.Handling<FPlayerInputDebuggerEnhancedInputSnapshot>(this, &FMessageBusInputDebugSession::HandleEnhancedInputSnapshot)
		.Handling<FPlayerInputDebuggerGlobalSnapshot>(this, &FMessageBusInputDebugSession::HandleGlobalSnapshot)
		.Handling<FPlayerInputDebuggerPlayerControllerList>(this, &FMessageBusInputDebugSession::HandlePlayerControllerList)
		.Handling<FPlayerInputDebuggerCommandAck>(this, &FMessageBusInputDebugSession::HandleCommandAck)
		.Handling<FPlayerInputDebuggerEnhancedInputCommandResponse>(this, &FMessageBusInputDebugSession::HandleEnhancedInputCommandResponse)
		.Handling<FPlayerInputDebuggerReplayStatusResponse>(this, &FMessageBusInputDebugSession::HandleReplayStatus)
		.Handling<FPlayerInputDebuggerReplayCommandAck>(this, &FMessageBusInputDebugSession::HandleReplayCommandAck)
		.Handling<FPlayerInputDebuggerReplayEventFeed>(this, &FMessageBusInputDebugSession::HandleReplayEventFeed)
		.Handling<FPlayerInputDebuggerReplayStreamBegin>(this, &FMessageBusInputDebugSession::HandleReplayStreamBegin)
		.Handling<FPlayerInputDebuggerReplayStreamBatch>(this, &FMessageBusInputDebugSession::HandleReplayStreamBatch)
		.Handling<FPlayerInputDebuggerReplayStreamEnd>(this, &FMessageBusInputDebugSession::HandleReplayStreamEnd)
		.ReceivingOnThread(ENamedThreads::GameThread);

	if (!Endpoint.IsValid())
	{
		LastError = TEXT("Failed to create a message endpoint (is messaging available?).");
		SetState(EInputDebugSessionState::Disconnected);
		return;
	}

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateSP(this, &FMessageBusInputDebugSession::Tick), 0.5f);

	// A reconnect must not show the previous session's replay state while the
	// first status poll is in flight.
	ReplayStatus = FPlayerInputDebuggerReplayStatusResponse();
	LastReplayResultText = FText::GetEmpty();
	ReplayEventFeed.Reset();
	++ReplayEventFeedVersion;

	LastReceiveTime = FPlatformTime::Seconds();
	SetState(EInputDebugSessionState::Connecting);
	SendSubscribeRequest();
}

void FMessageBusInputDebugSession::Disconnect()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	// The instance never answers commands from a dropped subscription.
	PendingEnhancedInputCommandIds.Reset();

	// A streamed recording in flight loses its source; keep the partial file
	// (truncated final line = clean EOF) rather than deleting it.
	if (StreamFileWriter.IsValid())
	{
		const FString Path = ActiveStreamPath;
		const int32 LinesWritten = StreamLinesWritten;
		CloseStreamFile();
		LastReplayResultText = FText::Format(
			NSLOCTEXT("PlayerInputDebugger", "StreamDisconnected", "Disconnected mid-recording; kept {0} events in '{1}' (incomplete)."),
			FText::AsNumber(LinesWritten), FText::FromString(Path));
	}

	if (Endpoint.IsValid())
	{
		if (State == EInputDebugSessionState::Connected || State == EInputDebugSessionState::Connecting)
		{
			Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerUnsubscribe>(), ServiceAddress);
		}
		FMessageEndpoint::SafeRelease(Endpoint);
	}

	if (State != EInputDebugSessionState::Disconnected)
	{
		SetState(EInputDebugSessionState::Disconnected);
	}
}

FText FMessageBusInputDebugSession::GetStatusText() const
{
	switch (State)
	{
	case EInputDebugSessionState::Connecting:
		return LOCTEXT("StatusConnecting", "Connecting...");
	case EInputDebugSessionState::Connected:
		return LOCTEXT("StatusConnected", "Connected");
	case EInputDebugSessionState::Lost:
		return LOCTEXT("StatusLost", "Connection lost — waiting for the instance to respond...");
	case EInputDebugSessionState::Disconnected:
	default:
		return LastError.IsEmpty()
			? LOCTEXT("StatusDisconnected", "Disconnected")
			: FText::Format(LOCTEXT("StatusDisconnectedErrorFmt", "Disconnected: {0}"), FText::FromString(LastError));
	}
}

void FMessageBusInputDebugSession::SetTargetPlayerController(int32 PlayerControllerId)
{
	if (TargetPlayerControllerId != PlayerControllerId)
	{
		TargetPlayerControllerId = PlayerControllerId;
		SendSubscriptionUpdate();
	}
}

void FMessageBusInputDebugSession::SetEventFilterFlags(uint32 InEventFilterFlags)
{
	if (EventFilterFlags != InEventFilterFlags)
	{
		EventFilterFlags = InEventFilterFlags;
		SendSubscriptionUpdate();
	}
}

void FMessageBusInputDebugSession::SetSimulatedDeviceDescriptor(int32 InputDeviceId, FName InputClassName, FName HardwareDeviceIdentifierName, bool bClear)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerSetSimulatedDeviceRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSetSimulatedDeviceRequest>();
		Request->CommandId                    = FGuid::NewGuid();
		Request->InputDeviceId                = InputDeviceId;
		Request->InputClassName               = InputClassName;
		Request->HardwareDeviceIdentifierName = HardwareDeviceIdentifierName;
		Request->bClear                       = bClear;
		Endpoint->Send(Request, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::SetKeyProfile(int32 PlayerControllerId, const FString& ProfileId, bool bResetToDefault)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerSetKeyProfileRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSetKeyProfileRequest>();
		Request->CommandId          = FGuid::NewGuid();
		Request->PlayerControllerId = PlayerControllerId;
		Request->ProfileId          = ProfileId;
		Request->bResetToDefault    = bResetToDefault;
		Endpoint->Send(Request, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::ExecuteConsoleCommand(const FString& Command)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerConsoleCommandRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerConsoleCommandRequest>();
		Request->CommandId = FGuid::NewGuid();
		Request->Command   = Command;
		Endpoint->Send(Request, ServiceAddress);
	}
}

FGuid FMessageBusInputDebugSession::SendEnhancedInputCommand(FPlayerInputDebuggerEnhancedInputCommandRequest Request)
{
	if (!Endpoint.IsValid() || !(InstanceInfo.CapabilityFlags & UE::PlayerInputDebugger::ECapability::EnhancedInputCommands))
	{
		return FGuid();
	}

	Request.CommandId = FGuid::NewGuid();
	PendingEnhancedInputCommandIds.Add(Request.CommandId);
	Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerEnhancedInputCommandRequest>(MoveTemp(Request)), ServiceAddress);
	return PendingEnhancedInputCommandIds.Last();
}

bool FMessageBusInputDebugSession::TryGetEnhancedInputCommandResponse(const FGuid& CommandId, FPlayerInputDebuggerEnhancedInputCommandResponse& OutResponse) const
{
	const FPlayerInputDebuggerEnhancedInputCommandResponse* Response = EnhancedInputCommandResponses.FindByPredicate(
		[&CommandId](const FPlayerInputDebuggerEnhancedInputCommandResponse& Candidate) { return Candidate.CommandId == CommandId; });
	if (!Response)
	{
		return false;
	}
	OutResponse = *Response;
	return true;
}

/* Input replay control
 *
 * The replay endpoint on the instance is separate from the capture service and
 * its address is never discovered, so requests are published bus-wide with the
 * instance id as the target filter (matching the ping/pong discovery pattern).
 *****************************************************************************/

void FMessageBusInputDebugSession::StartReplayRecording(const FString& OptionalFileName, float DelaySeconds, float DurationSeconds)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerReplayStartRecordingRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStartRecordingRequest>();
		Request->InstanceId       = InstanceInfo.InstanceId;
		Request->CommandId        = FGuid::NewGuid();
		Request->OptionalFileName = OptionalFileName;
		Request->DelaySeconds     = DelaySeconds;
		Request->DurationSeconds  = DurationSeconds;
		Endpoint->Publish(Request);
	}
}

void FMessageBusInputDebugSession::StartReplayRecordingToDesktop(const FString& SuggestedFileName, float DelaySeconds, float DurationSeconds)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerReplayStartRecordingRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStartRecordingRequest>();
		Request->InstanceId        = InstanceInfo.InstanceId;
		Request->CommandId         = FGuid::NewGuid();
		Request->OptionalFileName  = SuggestedFileName;
		Request->DelaySeconds      = DelaySeconds;
		Request->DurationSeconds   = DurationSeconds;
		Request->bStreamToRequester = true;
		Endpoint->Publish(Request);
	}
}

void FMessageBusInputDebugSession::StopReplayRecording()
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerReplayStopRecordingRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStopRecordingRequest>();
		Request->InstanceId = InstanceInfo.InstanceId;
		Request->CommandId  = FGuid::NewGuid();
		Endpoint->Publish(Request);
	}
}

void FMessageBusInputDebugSession::StartReplayPlayback(const FString& FileName, float DelaySeconds)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerReplayStartPlaybackRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStartPlaybackRequest>();
		Request->InstanceId   = InstanceInfo.InstanceId;
		Request->CommandId    = FGuid::NewGuid();
		Request->FileName     = FileName;
		Request->DelaySeconds = DelaySeconds;
		Endpoint->Publish(Request);
	}
}

void FMessageBusInputDebugSession::UploadAndPlayReplay(const FString& LocalFilePath, float DelaySeconds)
{
	if (!Endpoint.IsValid())
	{
		return;
	}

	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *LocalFilePath))
	{
		LastReplayResultText = FText::Format(NSLOCTEXT("PlayerInputDebugger", "UploadReadFail", "Could not read '{0}' on this machine."), FText::FromString(LocalFilePath));
		ReplayStatusChangedEvent.Broadcast();
		return;
	}

	// Reject oversized recordings from the raw byte count, before paying to
	// base64-encode a blob we would only throw away (encoding peaks at ~4/3 the
	// file size on top of the raw bytes). The target enforces the same cap on the
	// encoded length; MaxRawBytes is the largest input that stays within it.
	constexpr int32 MaxBase64Length = 16 * 1024 * 1024;
	constexpr int32 MaxRawBytes = (MaxBase64Length / 4) * 3;
	if (Bytes.Num() > MaxRawBytes)
	{
		LastReplayResultText = NSLOCTEXT("PlayerInputDebugger", "UploadTooLarge", "Recording is too large to upload; copy it to the target and play by path instead.");
		ReplayStatusChangedEvent.Broadcast();
		return;
	}

	const FString Base64 = FBase64::Encode(Bytes);

	FPlayerInputDebuggerReplayUpload* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayUpload>();
	Request->InstanceId       = InstanceInfo.InstanceId;
	Request->CommandId        = FGuid::NewGuid();
	Request->FileName         = FPaths::GetCleanFilename(LocalFilePath);
	Request->Base64Data       = Base64;
	Request->bPlayWhenComplete = true;
	Request->DelaySeconds     = DelaySeconds;
	Endpoint->Publish(Request);
}

void FMessageBusInputDebugSession::StopReplayPlayback()
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerReplayStopPlaybackRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStopPlaybackRequest>();
		Request->InstanceId = InstanceInfo.InstanceId;
		Request->CommandId  = FGuid::NewGuid();
		Endpoint->Publish(Request);
	}
}

/* Message handlers
 *****************************************************************************/

void FMessageBusInputDebugSession::HandleSubscribeAck(const FPlayerInputDebuggerSubscribeAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	if (!Message.bAccepted)
	{
		LastError = Message.Error;
		UE_LOGF(LogPlayerInputDebuggerUI, Warning, "Subscription rejected by %ls: %ls", *InstanceInfo.InstanceName, *Message.Error);
		Disconnect();
		return;
	}

	CapabilityFlags = Message.CapabilityFlags;
	PlayerControllers = Message.PlayerControllers;
	SetState(EInputDebugSessionState::Connected);
	PlayerControllersChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleEventBatch(const FPlayerInputDebuggerEventBatch& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	if (Message.DroppedEventCount > 0)
	{
		UE_LOGF(LogPlayerInputDebuggerUI, Verbose, "Capture dropped %u events before batch %llu.", Message.DroppedEventCount, Message.BatchSerial);
	}
	LastEventBatchSerial = Message.BatchSerial;

	EventRecordsEvent.Broadcast(MakeArrayView(Message.Events));
}

void FMessageBusInputDebugSession::HandleDeviceSnapshot(const FPlayerInputDebuggerDeviceSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	DeviceSnapshot = Message;
	DevicesChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleEnhancedInputSnapshot(const FPlayerInputDebuggerEnhancedInputSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	EnhancedInputSnapshot = Message;
	EnhancedInputChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleGlobalSnapshot(const FPlayerInputDebuggerGlobalSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	GlobalSnapshot = Message;
	GlobalInfoChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandlePlayerControllerList(const FPlayerInputDebuggerPlayerControllerList& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	PlayerControllers = Message.PlayerControllers;
	PlayerControllersChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleCommandAck(const FPlayerInputDebuggerCommandAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	// Successful commands are reflected by follow-up snapshots; failures only get logged.
	if (!Message.bSuccess)
	{
		UE_LOGF(LogPlayerInputDebuggerUI, Warning, "Command %ls failed on %ls: %ls",
			*Message.CommandId.ToString(), *InstanceInfo.InstanceName, *Message.Error);
	}
}

void FMessageBusInputDebugSession::HandleEnhancedInputCommandResponse(const FPlayerInputDebuggerEnhancedInputCommandResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	// Only answers to this session's own requests are kept; a stale instance
	// could still answer a previous session at the same address.
	if (PendingEnhancedInputCommandIds.RemoveSingle(Message.CommandId) == 0)
	{
		return;
	}

	EnhancedInputCommandResponses.Add(Message);
	if (EnhancedInputCommandResponses.Num() > MaxRetainedEnhancedInputCommandResponses)
	{
		EnhancedInputCommandResponses.RemoveAt(0, EnhancedInputCommandResponses.Num() - MaxRetainedEnhancedInputCommandResponses, EAllowShrinking::No);
	}

	if (!Message.bSuccess)
	{
		UE_LOGF(LogPlayerInputDebuggerUI, Warning, "Enhanced Input command %ls failed on %ls: %ls",
			*StaticEnum<EInputDebugEnhancedInputOperation>()->GetNameStringByValue(static_cast<int64>(Message.Operation)), *InstanceInfo.InstanceName, *Message.Error);
	}
	EnhancedInputCommandResponseEvent.Broadcast(Message);
}

void FMessageBusInputDebugSession::HandleReplayStatus(const FPlayerInputDebuggerReplayStatusResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	ReplayStatus = Message;
	ReplayStatusChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleReplayEventFeed(const FPlayerInputDebuggerReplayEventFeed& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	for (const FString& Line : Message.Lines)
	{
		ReplayEventFeed.Add(MakeShared<FString>(Line));
	}
	if (Message.DroppedCount > 0)
	{
		ReplayEventFeed.Add(MakeShared<FString>(FString::Printf(TEXT("(+%d more events this frame not shown)"), Message.DroppedCount)));
	}

	// Ring-buffer: keep the tail; the feed is a live tap, not a full record
	// (the recording file is the full record).
	constexpr int32 MaxReplayEventFeedLines = 512;
	if (ReplayEventFeed.Num() > MaxReplayEventFeedLines)
	{
		ReplayEventFeed.RemoveAt(0, ReplayEventFeed.Num() - MaxReplayEventFeedLines, EAllowShrinking::No);
	}

	++ReplayEventFeedVersion;
}

FString FMessageBusInputDebugSession::GetLocalRecordingsDirectory()
{
	// The ProjectPersistentDownloadDir/InputRecordings fallback the local recorder
	// uses. This ignores the Input.Replay.Directory override that
	// FInputReplayService::GetDefaultRecordingDirectory honours first, so streamed
	// files land next to locally-recorded ones only while that CVar is unset.
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectPersistentDownloadDir(), TEXT("InputRecordings")));
}

void FMessageBusInputDebugSession::WriteStreamLine(const FString& Line)
{
	if (!StreamFileWriter.IsValid())
	{
		return;
	}
	const FString Text = Line + LINE_TERMINATOR;
	const FTCHARToUTF8 Utf8(*Text);
	StreamFileWriter->Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
	++StreamLinesWritten;
}

void FMessageBusInputDebugSession::CloseStreamFile()
{
	if (StreamFileWriter.IsValid())
	{
		StreamFileWriter->Close();
		StreamFileWriter.Reset();
	}
	ActiveStreamId.Invalidate();
	StreamReorderBuffer.Reset();
}

void FMessageBusInputDebugSession::HandleReplayStreamBegin(const FPlayerInputDebuggerReplayStreamBegin& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	// A prior stream should have ended; if not, close it (its partial file is
	// still valid - a truncated final line parses as clean EOF).
	CloseStreamFile();

	const FString Directory = GetLocalRecordingsDirectory();
	IFileManager::Get().MakeDirectory(*Directory, /*Tree*/ true);

	FString FileName = FPaths::GetCleanFilename(Message.SuggestedFileName);
	if (FileName.IsEmpty())
	{
		FileName = FString::Printf(TEXT("InputReplay_%s.jsonl"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
	}
	if (FPaths::GetExtension(FileName).IsEmpty())
	{
		FileName += TEXT(".jsonl");
	}

	// Don't clobber an existing recording: CreateFileWriter truncates, so
	// recording twice with the same name would silently destroy the first file.
	// Uniquify with a numeric suffix instead.
	ActiveStreamPath = FPaths::Combine(Directory, FileName);
	if (IFileManager::Get().FileExists(*ActiveStreamPath))
	{
		const FString BaseName = FPaths::GetBaseFilename(FileName);
		const FString Extension = FPaths::GetExtension(FileName, /*bIncludeDot*/ true);
		int32 Suffix = 2;
		do
		{
			ActiveStreamPath = FPaths::Combine(Directory, FString::Printf(TEXT("%s_%d%s"), *BaseName, Suffix, *Extension));
			++Suffix;
		}
		while (IFileManager::Get().FileExists(*ActiveStreamPath));
	}

	StreamFileWriter.Reset(IFileManager::Get().CreateFileWriter(*ActiveStreamPath, FILEWRITE_AllowRead));
	if (!StreamFileWriter.IsValid())
	{
		LastReplayResultText = FText::Format(NSLOCTEXT("PlayerInputDebugger", "StreamOpenFail", "Could not open '{0}' for writing on this machine."), FText::FromString(ActiveStreamPath));
		ReplayStatusChangedEvent.Broadcast();
		return;
	}

	ActiveStreamId = Message.StreamId;
	StreamExpectedSerial = 0;
	StreamLinesWritten = 0;
	StreamReorderBuffer.Reset();

	// Line 1 is the target-authored header (its platform/display/input-thread state).
	WriteStreamLine(Message.HeaderLine);
	StreamLinesWritten = 0; // header is not an event line

	LastReplayResultText = FText::Format(NSLOCTEXT("PlayerInputDebugger", "StreamRecording", "Recording to '{0}' (streaming from the target)..."), FText::FromString(ActiveStreamPath));
	ReplayStatusChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleReplayStreamBatch(const FPlayerInputDebuggerReplayStreamBatch& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	if (Message.StreamId != ActiveStreamId || !StreamFileWriter.IsValid())
	{
		return;
	}

	if (Message.Serial < StreamExpectedSerial)
	{
		return; // duplicate / already-written
	}

	if (Message.Serial == StreamExpectedSerial)
	{
		for (const FString& Line : Message.Lines)
		{
			WriteStreamLine(Line);
		}
		++StreamExpectedSerial;

		// Drain any buffered batches that are now contiguous.
		while (const TArray<FString>* Buffered = StreamReorderBuffer.Find(StreamExpectedSerial))
		{
			for (const FString& Line : *Buffered)
			{
				WriteStreamLine(Line);
			}
			StreamReorderBuffer.Remove(StreamExpectedSerial);
			++StreamExpectedSerial;
		}
	}
	else
	{
		// Out of order (a preceding batch has not arrived yet). Hold it briefly.
		// The bound guards memory if the missing batch never comes.
		constexpr int32 MaxReorderBatches = 256;
		if (StreamReorderBuffer.Num() < MaxReorderBatches)
		{
			StreamReorderBuffer.Add(Message.Serial, Message.Lines);
		}
	}
}

void FMessageBusInputDebugSession::HandleReplayStreamEnd(const FPlayerInputDebuggerReplayStreamEnd& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	if (Message.StreamId != ActiveStreamId || !StreamFileWriter.IsValid())
	{
		return;
	}

	// Contiguous batches written = StreamExpectedSerial (0..StreamExpectedSerial-1).
	// Any serial <= FinalSerial not yet written is a lost batch (a hole also strands
	// later buffered batches, which stay unwritten).
	int32 MissingBatches = 0;
	if (Message.bAnyBatches && StreamExpectedSerial <= Message.FinalSerial)
	{
		MissingBatches = static_cast<int32>((Message.FinalSerial + 1) - StreamExpectedSerial);
	}

	const FString Path = ActiveStreamPath;
	const int32 LinesWritten = StreamLinesWritten;
	CloseStreamFile();

	if (MissingBatches > 0)
	{
		LastReplayResultText = FText::Format(
			NSLOCTEXT("PlayerInputDebugger", "StreamDoneIncomplete", "Recorded {0} events to '{1}' (INCOMPLETE: {2} batch(es) lost in transit)."),
			FText::AsNumber(LinesWritten), FText::FromString(Path), FText::AsNumber(MissingBatches));
	}
	else
	{
		LastReplayResultText = FText::Format(
			NSLOCTEXT("PlayerInputDebugger", "StreamDone", "Recorded {0} events to '{1}' on this machine."),
			FText::AsNumber(LinesWritten), FText::FromString(Path));
	}
	ReplayStatusChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleReplayCommandAck(const FPlayerInputDebuggerReplayCommandAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	// Shown in the replay tab's result line (resolved file path or failure reason).
	LastReplayResultText = FText::FromString(Message.Message);
	ReplayStatusChangedEvent.Broadcast();

	if (!Message.bSuccess)
	{
		UE_LOGF(LogPlayerInputDebuggerUI, Warning, "Replay command %ls failed on %ls: %ls",
			*Message.CommandId.ToString(), *InstanceInfo.InstanceName, *Message.Message);
	}
}

/* Connection upkeep
 *****************************************************************************/

bool FMessageBusInputDebugSession::Tick(float DeltaTime)
{
	const double Now = FPlatformTime::Seconds();

	if (State == EInputDebugSessionState::Connected && (Now - LastReceiveTime) > TrafficTimeoutSeconds)
	{
		// Keep buffers — a frozen client is exactly what we may be debugging.
		SetState(EInputDebugSessionState::Lost);
	}

	if (Endpoint.IsValid())
	{
		if ((Now - LastHeartbeatSendTime) >= HeartbeatIntervalSeconds)
		{
			LastHeartbeatSendTime = Now;
			Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerHeartbeat>(), ServiceAddress);
		}

		// While unacknowledged or lost, keep re-subscribing; the service treats it as an upsert.
		if ((State == EInputDebugSessionState::Connecting || State == EInputDebugSessionState::Lost)
			&& (Now - LastSubscribeSendTime) >= ResubscribeIntervalSeconds)
		{
			SendSubscribeRequest();
		}

		// The replay endpoint has no push channel, so the status is polled.
		if (State == EInputDebugSessionState::Connected
			&& (Now - LastReplayStatusRequestTime) >= ReplayStatusPollIntervalSeconds)
		{
			SendReplayStatusRequest();
		}
	}

	return true;
}

void FMessageBusInputDebugSession::SetState(EInputDebugSessionState NewState)
{
	if (State != NewState)
	{
		State = NewState;
		StateChangedEvent.Broadcast();
	}
}

void FMessageBusInputDebugSession::SendSubscribeRequest()
{
	if (Endpoint.IsValid())
	{
		LastSubscribeSendTime = FPlatformTime::Seconds();

		FPlayerInputDebuggerSubscribeRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSubscribeRequest>();
		Request->ProtocolVersion          = UE::PlayerInputDebugger::ProtocolVersion;
		Request->TopicMask                = UE::PlayerInputDebugger::ETopic::All;
		Request->EventFilterFlags         = EventFilterFlags;
		Request->SnapshotRateHz           = SnapshotRateHz;
		Request->TargetPlayerControllerId = TargetPlayerControllerId;
		Request->ToolFeatureFlags         = UE::PlayerInputDebugger::EToolFeature::All;
		Endpoint->Send(Request, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::SendSubscriptionUpdate()
{
	if (Endpoint.IsValid() && State != EInputDebugSessionState::Disconnected)
	{
		FPlayerInputDebuggerSubscriptionUpdate* Update = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSubscriptionUpdate>();
		Update->TopicMask                = UE::PlayerInputDebugger::ETopic::All;
		Update->EventFilterFlags         = EventFilterFlags;
		Update->SnapshotRateHz           = SnapshotRateHz;
		Update->TargetPlayerControllerId = TargetPlayerControllerId;
		Endpoint->Send(Update, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::SendReplayStatusRequest()
{
	if (Endpoint.IsValid())
	{
		LastReplayStatusRequestTime = FPlatformTime::Seconds();

		FPlayerInputDebuggerReplayStatusRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStatusRequest>();
		Request->InstanceId = InstanceInfo.InstanceId;
		Endpoint->Publish(Request);
	}
}

void FMessageBusInputDebugSession::NoteTraffic()
{
	LastReceiveTime = FPlatformTime::Seconds();

	if (State == EInputDebugSessionState::Lost)
	{
		SetState(EInputDebugSessionState::Connected);
	}
}

#undef LOCTEXT_NAMESPACE
