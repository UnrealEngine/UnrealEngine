// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IMessageContext.h"
#include "MessageEndpoint.h"
#include "PlayerInputDebuggerMessages.h"
#include "Templates/SharedPointer.h"

/**
 * Message bus front-end for FInputReplayService: lets the Player Input Debugger
 * tool (editor tab or standalone program) start/stop input recording and
 * playback on this instance and poll its replay status.
 *
 * Tools only learn the capture service's address from discovery, so replay
 * requests are published bus-wide carrying a target InstanceId; this endpoint
 * subscribes to every request type and ignores requests addressed to other
 * instances. Command replies (ack + fresh status) are unicast to the sender.
 *
 * All message handling happens on the game thread (the endpoint is built with
 * ReceivingOnThread(GameThread)), matching FInputReplayService's game-thread
 * contract.
 */
class FInputReplayMessageEndpoint : public TSharedFromThis<FInputReplayMessageEndpoint>
{
public:
	FInputReplayMessageEndpoint() = default;
	~FInputReplayMessageEndpoint();

	FInputReplayMessageEndpoint(const FInputReplayMessageEndpoint&) = delete;
	FInputReplayMessageEndpoint& operator=(const FInputReplayMessageEndpoint&) = delete;

	/** Creates the message endpoint. Must be called on the game thread after messaging is available. */
	void Initialize();
	void Shutdown();

private:
	// Message handlers (game thread)
	void HandleStartRecording(const FPlayerInputDebuggerReplayStartRecordingRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleStopRecording(const FPlayerInputDebuggerReplayStopRecordingRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleStartPlayback(const FPlayerInputDebuggerReplayStartPlaybackRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleStopPlayback(const FPlayerInputDebuggerReplayStopPlaybackRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleStatusRequest(const FPlayerInputDebuggerReplayStatusRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleUpload(const FPlayerInputDebuggerReplayUpload& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** True when a published request targets this process (matches FApp::GetInstanceId). */
	static bool IsForThisInstance(const FGuid& InstanceId);

	void SendCommandAck(const FGuid& CommandId, bool bSuccess, FString&& Message, const FMessageAddress& Recipient);
	void SendStatusResponse(const FMessageAddress& Recipient);

	/**
	 * Registers this endpoint as the service's live-event-feed consumer (once)
	 * and refreshes feed interest. Called from every status poll, which also
	 * makes the poller the feed recipient - single-consumer by design, and the
	 * 1Hz poll keeps both the recipient address and the collection window fresh.
	 */
	void RefreshFeedConsumer(const FMessageAddress& Recipient);

	/** Bound to FInputReplayService::OnEventFeedBatch; forwards one frame's feed lines to the recipient. */
	void SendEventFeedBatch(const TArray<FString>& Lines, int32 DroppedCount);

	/** Binds the service's streamed-recording delegates (once) to forward to StreamRecipient. */
	void BindStreamDelegates();
	void SendStreamBegin(const FGuid& StreamId, const FString& HeaderLine);
	void SendStreamBatch(const FGuid& StreamId, uint64 Serial, const TArray<FString>& Lines);
	void SendStreamEnd(const FGuid& StreamId, uint64 FinalSerial, int32 TotalLines, bool bAnyBatches);

	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> Endpoint;

	FMessageAddress FeedRecipient;

	bool bFeedDelegateBound = false;

	/**
	 * The tool that owns the current streamed recording; where StreamBegin/Batch/End
	 * go. Retargeted only when the service accepts a start-recording request - a
	 * rejected request restores the previous owner (see HandleStartRecording), so a
	 * failed stream start cannot divert an in-flight stream's remaining batches.
	 */
	FMessageAddress StreamRecipient;

	/** Suggested file name for the current stream (from the start request). */
	FString StreamSuggestedFileName;

	bool bStreamDelegatesBound = false;
};
