// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputReplayMessageEndpoint.h"

#include "InputReplayLog.h"
#include "InputReplayService.h"
#include "MessageEndpointBuilder.h"
#include "Misc/App.h"
#include "Misc/Base64.h"

FInputReplayMessageEndpoint::~FInputReplayMessageEndpoint()
{
	Shutdown();
}

void FInputReplayMessageEndpoint::Initialize()
{
	check(IsInGameThread());

	Endpoint = FMessageEndpoint::Builder(TEXT("FInputReplayMessageEndpoint"))
		.Handling<FPlayerInputDebuggerReplayStartRecordingRequest>(this, &FInputReplayMessageEndpoint::HandleStartRecording)
		.Handling<FPlayerInputDebuggerReplayStopRecordingRequest>(this, &FInputReplayMessageEndpoint::HandleStopRecording)
		.Handling<FPlayerInputDebuggerReplayStartPlaybackRequest>(this, &FInputReplayMessageEndpoint::HandleStartPlayback)
		.Handling<FPlayerInputDebuggerReplayStopPlaybackRequest>(this, &FInputReplayMessageEndpoint::HandleStopPlayback)
		.Handling<FPlayerInputDebuggerReplayStatusRequest>(this, &FInputReplayMessageEndpoint::HandleStatusRequest)
		.Handling<FPlayerInputDebuggerReplayUpload>(this, &FInputReplayMessageEndpoint::HandleUpload)
		.ReceivingOnThread(ENamedThreads::GameThread);

	if (Endpoint.IsValid())
	{
		// Requests arrive as bus-wide publishes (tools only know the capture
		// service's address), so every request type needs a subscription.
		Endpoint->Subscribe<FPlayerInputDebuggerReplayStartRecordingRequest>();
		Endpoint->Subscribe<FPlayerInputDebuggerReplayStopRecordingRequest>();
		Endpoint->Subscribe<FPlayerInputDebuggerReplayStartPlaybackRequest>();
		Endpoint->Subscribe<FPlayerInputDebuggerReplayStopPlaybackRequest>();
		Endpoint->Subscribe<FPlayerInputDebuggerReplayStatusRequest>();
		Endpoint->Subscribe<FPlayerInputDebuggerReplayUpload>();

		UE_LOGF(LogInputReplay, Log, "Input replay message endpoint listening (instance %ls).",
			*FApp::GetInstanceId().ToString());
	}
	else
	{
		UE_LOGF(LogInputReplay, Warning, "Input replay failed to create a message endpoint.");
	}
}

void FInputReplayMessageEndpoint::Shutdown()
{
	// Detach from the service's delegates first. They are bound weakly (BindSP),
	// so a stale binding is already a safe no-op, but the service outlives this
	// endpoint in module teardown and can fire these during its own destruction,
	// so unbind explicitly. TryGet (not Get) must never resurrect the singleton.
	if (FInputReplayService* Service = FInputReplayService::TryGet())
	{
		if (bFeedDelegateBound)
		{
			Service->OnEventFeedBatch().Unbind();
			bFeedDelegateBound = false;
		}
		if (bStreamDelegatesBound)
		{
			Service->OnRecordingStreamBegin().Unbind();
			Service->OnRecordingStreamBatch().Unbind();
			Service->OnRecordingStreamEnd().Unbind();
			bStreamDelegatesBound = false;
		}
	}

	if (Endpoint.IsValid())
	{
		FMessageEndpoint::SafeRelease(Endpoint);
	}
}

bool FInputReplayMessageEndpoint::IsForThisInstance(const FGuid& InstanceId)
{
	return InstanceId == FApp::GetInstanceId();
}

/* Message handlers
 *****************************************************************************/

void FInputReplayMessageEndpoint::HandleStartRecording(const FPlayerInputDebuggerReplayStartRecordingRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!IsForThisInstance(Message.InstanceId))
	{
		return;
	}

	if (!FInputReplayService::IsAvailable())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Input replay is unavailable in this process."), Context->GetSender());
		return;
	}

	FInputReplayStartOptions Options;
	Options.DelaySeconds = Message.DelaySeconds;
	Options.DurationSeconds = Message.DurationSeconds;
	Options.bStreamToRequester = Message.bStreamToRequester;

	// Snapshot the current stream routing before retargeting it. StartRecording
	// can reject this request (already recording / a countdown is running), and a
	// rejected stream request must not steal an in-flight stream's delegates.
	const FMessageAddress PreviousStreamRecipient = StreamRecipient;
	FString PreviousStreamSuggestedFileName = StreamSuggestedFileName;

	if (Message.bStreamToRequester)
	{
		// Route stream begin/batch/end to this requester; the service fires the
		// begin delegate synchronously from StartRecording (immediate) or later
		// from the delayed-start tick, so the routing must be in place first.
		StreamRecipient = Context->GetSender();
		// Name the streamed file from THIS target's project/platform/target-type
		// when the tool did not specify one, so the tool's file says where it came from.
		StreamSuggestedFileName = Message.OptionalFileName.IsEmpty()
			? FInputReplayService::MakeAutoRecordingFileName()
			: Message.OptionalFileName;
		BindStreamDelegates();
	}

	FString ResultMessage;
	const bool bSuccess = FInputReplayService::Get().StartRecording(Message.OptionalFileName, ResultMessage, Options);

	if (Message.bStreamToRequester && !bSuccess)
	{
		// Rejected: restore the previous stream's routing so the tool that owns
		// the in-flight stream keeps receiving its batches/end under its name,
		// instead of this failed requester silently hijacking them.
		StreamRecipient = PreviousStreamRecipient;
		StreamSuggestedFileName = MoveTemp(PreviousStreamSuggestedFileName);
	}

	SendCommandAck(Message.CommandId, bSuccess, MoveTemp(ResultMessage), Context->GetSender());
	SendStatusResponse(Context->GetSender());
}

void FInputReplayMessageEndpoint::HandleStopRecording(const FPlayerInputDebuggerReplayStopRecordingRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!IsForThisInstance(Message.InstanceId))
	{
		return;
	}

	if (!FInputReplayService::IsAvailable())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Input replay is unavailable in this process."), Context->GetSender());
		return;
	}

	FString ResultMessage;
	const bool bSuccess = FInputReplayService::Get().StopRecording(ResultMessage);
	SendCommandAck(Message.CommandId, bSuccess, MoveTemp(ResultMessage), Context->GetSender());
	SendStatusResponse(Context->GetSender());
}

void FInputReplayMessageEndpoint::HandleStartPlayback(const FPlayerInputDebuggerReplayStartPlaybackRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!IsForThisInstance(Message.InstanceId))
	{
		return;
	}

	if (!FInputReplayService::IsAvailable())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Input replay is unavailable in this process."), Context->GetSender());
		return;
	}

	if (Message.FileName.IsEmpty())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Playback file name must not be empty."), Context->GetSender());
		return;
	}

	FInputReplayStartOptions Options;
	Options.DelaySeconds = Message.DelaySeconds;

	FString ResultMessage;
	const bool bSuccess = FInputReplayService::Get().StartPlayback(Message.FileName, ResultMessage, Options);
	SendCommandAck(Message.CommandId, bSuccess, MoveTemp(ResultMessage), Context->GetSender());
	SendStatusResponse(Context->GetSender());
}

void FInputReplayMessageEndpoint::HandleStopPlayback(const FPlayerInputDebuggerReplayStopPlaybackRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!IsForThisInstance(Message.InstanceId))
	{
		return;
	}

	if (!FInputReplayService::IsAvailable())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Input replay is unavailable in this process."), Context->GetSender());
		return;
	}

	FString ResultMessage;
	const bool bSuccess = FInputReplayService::Get().StopPlayback(ResultMessage);
	SendCommandAck(Message.CommandId, bSuccess, MoveTemp(ResultMessage), Context->GetSender());
	SendStatusResponse(Context->GetSender());
}

void FInputReplayMessageEndpoint::HandleStatusRequest(const FPlayerInputDebuggerReplayStatusRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!IsForThisInstance(Message.InstanceId))
	{
		return;
	}

	RefreshFeedConsumer(Context->GetSender());
	SendStatusResponse(Context->GetSender());
}

void FInputReplayMessageEndpoint::HandleUpload(const FPlayerInputDebuggerReplayUpload& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!IsForThisInstance(Message.InstanceId))
	{
		return;
	}

	if (!FInputReplayService::IsAvailable())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Input replay is unavailable in this process."), Context->GetSender());
		return;
	}

	// Matches the sender-side cap; the whole file rides one (transport-segmented)
	// message, so an oversized recording is refused rather than silently split.
	constexpr int32 MaxBase64Length = 16 * 1024 * 1024;
	if (Message.Base64Data.Len() > MaxBase64Length)
	{
		SendCommandAck(Message.CommandId, false, TEXT("Uploaded recording is too large; reference it by a target-side path instead."), Context->GetSender());
		return;
	}

	TArray<uint8> Bytes;
	if (!FBase64::Decode(Message.Base64Data, Bytes))
	{
		SendCommandAck(Message.CommandId, false, TEXT("Uploaded recording failed to decode."), Context->GetSender());
		return;
	}

	FString ResultMessage;
	if (Message.bPlayWhenComplete)
	{
		// Play from memory - never write the recording to the target's disk,
		// which may be read-only (a console devkit). This is the playback-side
		// parallel of the stream-to-desktop recording path.
		FInputReplayStartOptions Options;
		Options.DelaySeconds = Message.DelaySeconds;
		const bool bSuccess = FInputReplayService::Get().StartPlaybackFromMemory(Bytes, ResultMessage, Options);
		SendCommandAck(Message.CommandId, bSuccess, MoveTemp(ResultMessage), Context->GetSender());
	}
	else
	{
		// Caching-only uploads write to disk; if that fails on this platform the
		// caller should use the play-from-memory path instead.
		FString CachePath;
		const bool bSaved = FInputReplayService::Get().SaveUploadedRecording(Message.FileName, Bytes, CachePath, ResultMessage);
		SendCommandAck(Message.CommandId, bSaved, bSaved ? FString::Printf(TEXT("Uploaded to '%s'."), *CachePath) : MoveTemp(ResultMessage), Context->GetSender());
	}

	SendStatusResponse(Context->GetSender());
}

void FInputReplayMessageEndpoint::RefreshFeedConsumer(const FMessageAddress& Recipient)
{
	if (!FInputReplayService::IsAvailable())
	{
		return;
	}

	FeedRecipient = Recipient;

	FInputReplayService& Service = FInputReplayService::Get();
	if (!bFeedDelegateBound)
	{
		// Weak binding: the service can fire this during its own teardown, after
		// this endpoint may already be gone (see Shutdown / module ordering).
		Service.OnEventFeedBatch().BindSP(AsShared(), &FInputReplayMessageEndpoint::SendEventFeedBatch);
		bFeedDelegateBound = true;
	}
	Service.NotifyFeedConsumerActive();
}

void FInputReplayMessageEndpoint::SendEventFeedBatch(const TArray<FString>& Lines, int32 DroppedCount)
{
	if (!Endpoint.IsValid() || !FeedRecipient.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerReplayEventFeed* Feed = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayEventFeed>();
	Feed->Lines = Lines;
	Feed->DroppedCount = DroppedCount;
	Endpoint->Send(Feed, FeedRecipient);
}

void FInputReplayMessageEndpoint::BindStreamDelegates()
{
	if (bStreamDelegatesBound || !FInputReplayService::IsAvailable())
	{
		return;
	}

	// Weak bindings: the service fires the End delegate from its destructor (via
	// EndRecordingStream), which can outlive this endpoint in module teardown.
	FInputReplayService& Service = FInputReplayService::Get();
	Service.OnRecordingStreamBegin().BindSP(AsShared(), &FInputReplayMessageEndpoint::SendStreamBegin);
	Service.OnRecordingStreamBatch().BindSP(AsShared(), &FInputReplayMessageEndpoint::SendStreamBatch);
	Service.OnRecordingStreamEnd().BindSP(AsShared(), &FInputReplayMessageEndpoint::SendStreamEnd);
	bStreamDelegatesBound = true;
}

void FInputReplayMessageEndpoint::SendStreamBegin(const FGuid& StreamId, const FString& HeaderLine)
{
	if (!Endpoint.IsValid() || !StreamRecipient.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerReplayStreamBegin* Begin = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStreamBegin>();
	Begin->StreamId = StreamId;
	Begin->HeaderLine = HeaderLine;
	Begin->SuggestedFileName = StreamSuggestedFileName;
	Endpoint->Send(Begin, StreamRecipient);
}

void FInputReplayMessageEndpoint::SendStreamBatch(const FGuid& StreamId, uint64 Serial, const TArray<FString>& Lines)
{
	if (!Endpoint.IsValid() || !StreamRecipient.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerReplayStreamBatch* Batch = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStreamBatch>();
	Batch->StreamId = StreamId;
	Batch->Serial = Serial;
	Batch->Lines = Lines;
	Endpoint->Send(Batch, StreamRecipient);
}

void FInputReplayMessageEndpoint::SendStreamEnd(const FGuid& StreamId, uint64 FinalSerial, int32 TotalLines, bool bAnyBatches)
{
	if (!Endpoint.IsValid() || !StreamRecipient.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerReplayStreamEnd* End = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStreamEnd>();
	End->StreamId = StreamId;
	End->FinalSerial = FinalSerial;
	End->TotalLines = TotalLines;
	End->bAnyBatches = bAnyBatches;
	Endpoint->Send(End, StreamRecipient);
}

/* Replies
 *****************************************************************************/

void FInputReplayMessageEndpoint::SendCommandAck(const FGuid& CommandId, bool bSuccess, FString&& Message, const FMessageAddress& Recipient)
{
	if (!Endpoint.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerReplayCommandAck* Ack = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayCommandAck>();
	Ack->CommandId = CommandId;
	Ack->bSuccess  = bSuccess;
	Ack->Message   = MoveTemp(Message);
	Endpoint->Send(Ack, Recipient);
}

void FInputReplayMessageEndpoint::SendStatusResponse(const FMessageAddress& Recipient)
{
	if (!Endpoint.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerReplayStatusResponse* Response = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerReplayStatusResponse>();

	if (FInputReplayService::IsAvailable())
	{
		const FInputReplayStatus Status = FInputReplayService::Get().GetStatus();

		Response->bAvailable                  = true;
		Response->File                        = Status.File;
		Response->ElapsedSeconds              = Status.ElapsedSeconds;
		Response->EventCount                  = Status.EventCount;
		Response->EventsDispatched            = Status.EventsDispatched;
		Response->bPipelineSource             = Status.bPipelineSource;
		Response->PendingDelayRemainingSeconds = Status.PendingDelayRemainingSeconds;
		Response->PendingDelayTotalSeconds     = Status.PendingDelayTotalSeconds;
		Response->AutoStopRemainingSeconds     = Status.AutoStopRemainingSeconds;
		Response->AutoStopTotalSeconds         = Status.AutoStopTotalSeconds;

		// Explicit mapping so the wire value stays stable if EState is ever reordered.
		switch (Status.State)
		{
		case FInputReplayStatus::EState::Recording:
			Response->State = UE::PlayerInputDebugger::EReplayState::Recording;
			break;
		case FInputReplayStatus::EState::Playing:
			Response->State = UE::PlayerInputDebugger::EReplayState::Playing;
			break;
		case FInputReplayStatus::EState::PendingRecord:
			Response->State = UE::PlayerInputDebugger::EReplayState::PendingRecord;
			break;
		case FInputReplayStatus::EState::PendingPlayback:
			Response->State = UE::PlayerInputDebugger::EReplayState::PendingPlayback;
			break;
		default:
			Response->State = UE::PlayerInputDebugger::EReplayState::Idle;
			break;
		}
	}

	Endpoint->Send(Response, Recipient);
}
