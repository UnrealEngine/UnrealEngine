// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#if WITH_CHAOS_VISUAL_DEBUGGER
#include "ChaosVDRemoteSessionsManager.h"
#include "ChaosVDTraceRelayTransport.h"
#include "Containers/Map.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"

enum class ERelayThrottlingState : uint8;
class IMessageContext;
class FMessageEndpoint;
class IMessageBus;

namespace Chaos::VD
{
/**
 * CVD Trace Relay implementation that sends the trace data using Message bus messages
 */
class FBusTraceRelayTransport : public ITraceDataRelayTransport
{
public:

	virtual ~FBusTraceRelayTransport() override = default;

	virtual void Initialize() override;
	virtual void Shutdown() override;

	/** Sets the message bus instance to use
	 * @param NewMessageBus Weakptr to the desired message bus instance
	 */
	void SetMessageBus(TWeakPtr<IMessageBus> NewMessageBus);

	/**
	 * Registers a Relayed data receiver callback, to which any received trace data for a specific session id, will be fowarded to.
	 * @param RemoteSessionID Session ID of the data that needs to handled
	 * @param InProcessDataDelegate Callback to forward the data to
	 */
	virtual void RegisterRelayDataReceiverForSessionID(FGuid RemoteSessionID, const FProcessReceivedRelayDataDelegate& InProcessDataDelegate) override;
	virtual void UnregisterRelayDataReceiverForSessionID(FGuid RemoteSessionID) override;

	/**
	 * Process pending data in the provided relay writer instance and sends it if able
	 * @param InRelayTraceWriter Reference to the active relay trace writer instance
	 */
	virtual void RelayTraceDataFromWriter(FRelayTraceWriter& InRelayTraceWriter) override;

	/**
	 * Registers an external callback that will be used to know if we need to stop sending data temporarily
	 * @param InExternalThrottleHandler External callback that determines if we can send data or not
	 */
	virtual void RegisterExternalDataThrottleHandler(const FCanSendDataDelegate& InExternalThrottleHandler) override;

	/**
	 *  Deregisters an external callback that will be used to know if we need to stop sending data temporarily
	 */
	virtual void UnregisterExternalDataThrottleHandler() override;

protected:

	TWeakPtr<IMessageBus> MessageBus;
	TSharedPtr<FMessageEndpoint> MessageEndpoint;

	/**
	 * Sends the data contained in the message via message bus
	 * @param InRelayData Message containing the data to send
	 */
	virtual void SendRelayedTraceData(const FChaosVDRelayTraceDataMessage& InRelayData) override;

	/**
	 * Handles any new trace data messaged that was sent via message bus
	 * @param InMessage Message containing the data
	 * @param InContext Message bus context
	 */
	void HandleRelayTraceDataReceivedMessage(const FChaosVDRelayTraceDataMessage& InMessage, const TSharedRef<IMessageContext>& InContext);

	/**
	 * Forwards a trace data message
	 * @param InTraceDataPacket Data to forwards to the correct data handler based on the message's session id
	 */
	virtual void ForwardReceivedTraceData(const FChaosVDRelayTraceDataMessage& InTraceDataPacket) override;

	/**
	 * Handles a received status message
	 * @param InMessage Received status message
	 * @param InContext Message bus context
	 */
	void HandleRelayTraceStatusMessage(const FChaosVDRelayTraceStatusMessage& InMessage, const TSharedRef<IMessageContext>& InContext);

	void HandleCVDRecordingStarted();
	void HandleCVDRecordingStopped();

	/**
	 * Broadcasts the last known relay status
	 * @param DeltaTime Current delta time
	 * @return true if we should keep ticking the callback that sends the status
	 */
	bool PublishRelayStatus(float DeltaTime);

	/**
	 * Updates the last known relay status with info from the trace writer and if we are currently throttling the data transfer 
	 * @param InRelayTraceWriter Relay Writer instance
	 * @param ThrottlingState Current throttling state
	 */
	void UpdateLastKnownRelayStatus(const FRelayTraceWriter& InRelayTraceWriter, ERelayThrottlingState ThrottlingState);

	TMap<FGuid, FProcessReceivedRelayDataDelegate> ReceivedDataHandlerBySessionID;

	FChaosVDRelayTraceStatusMessage LastKnownStatus;

	FCanSendDataDelegate ExternalDataThrottleDelegate;
	FDelegateHandle RecordingStartedHandle;
	FDelegateHandle RecordingStoppedHandle;
	FTSTicker::FDelegateHandle PublishStatusTickerDelegate;
};
}
#endif // WITH_CHAOS_VISUAL_DEBUGGER

