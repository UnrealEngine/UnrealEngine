// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILiveLinkSource.h"

#include "Interfaces/IPv4/IPv4Endpoint.h"

#include "LiveLinkOpenTrackIOConnectionSettings.h"
#include "LiveLinkOpenTrackIOSourceSettings.h"
#include "LiveLinkOpenTrackIOUdpSocketReceiver.h"

#include "LiveLinkOpenTrackIOParser.h"

#include "Containers/MpscQueue.h"
#include "Templates/UniquePtr.h"
#include "Templates/PimplPtr.h"

#include "Delegates/IDelegateInstance.h"
#include "HAL/ThreadSafeBool.h"
#include "HAL/Runnable.h"

struct ULiveLinkOpenTrackIOSettings;

class IOpenTrackIO;
class ILiveLinkClient;
class FArrayReader;
enum class ESPMode : uint8;
template<class ObjectType, ESPMode InMode> class TSharedPtr;

struct FLiveLinkOpenTrackIOData;
struct FLiveLinkOpenTrackIODatagramHeader;
struct FLiveLinkOpenTrackIOCache;

enum class ELiveLinkOpenTrackIOState : uint8
{
	/** Default state on source initialization. */
	NotStarted = 0,

	/** We have parsed the endpoints data from the source settings and will prepare to open receiving connections */
	EndpointsReady,

	/** Sockets have been opened and we are listening for data. */
	Receiving,

	/** The user has changed endpoints or user requested a socket reset. */
	ResetRequested
};

class LIVELINKOPENTRACKIO_API FLiveLinkOpenTrackIOSource : public ILiveLinkSource, public FRunnable, public TSharedFromThis<FLiveLinkOpenTrackIOSource>
{
public:

	FLiveLinkOpenTrackIOSource(FLiveLinkOpenTrackIOConnectionSettings ConnectionSettings);

	virtual ~FLiveLinkOpenTrackIOSource();

	// Begin ILiveLinkSource Interface
	virtual void ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid) override;
	virtual void InitializeSettings(ULiveLinkSourceSettings* Settings) override;
	virtual void OnSettingsChanged(ULiveLinkSourceSettings* Settings, const FPropertyChangedEvent& PropertyChangedEvent) override;

	virtual bool IsSourceStillValid() const override;

	virtual bool RequestSourceShutdown() override;

	virtual void Update() override;
	
	virtual FText GetSourceType() const override { return SourceType; };
	virtual FText GetSourceMachineName() const override { return SourceMachineName; }
	virtual FText GetSourceStatus() const override { return SourceStatus; }

	virtual TSubclassOf<ULiveLinkSourceSettings> GetSettingsClass() const override { return ULiveLinkOpenTrackIOSourceSettings::StaticClass(); }
	// End ILiveLinkSource Interface

	// Begin FRunnable Interface
	virtual bool Init() override { return true; }
	virtual uint32 Run() override;
	void Start();
	virtual void Stop() override;
	virtual void Exit() override { }
	// End FRunnable Interface

private:

	/** Create listening sockets for OpenTrack channels. Returns true if socket handles were successfully opened and receivers started. */
	bool OpenSockets();

	/** Create Multicast socket (called by OpenSockets) */
	bool OpenMulticastSocket();

	/** Create Uniicast socket (called by OpenSockets) */
	bool OpenUnicastSocket();

	/** Close any open sockets. */
	void CloseSockets();

	/** Time in seconds to wait before polling the device values again. */
	double DevicePollWaitTime() const;

	/** Read the source settings and assign the endpoint addresses. */
	void ParseEndpointFromSourceSettings();

	/** Trigger the reset mechanism. New sockets will be recreated. */
	void ResetSockets();

	/** Delegate for handling inbound segments. */
	void HandleInboundData(const TSharedPtr<FArrayReader, ESPMode::ThreadSafe>& Data, const FIPv4Endpoint& InSender);

	/** Consume inbound data. Fetch any data packets off of the inbound socket queue and process them. Returns true if data was processed. */
	bool ConsumeInboundData();

	/** Copy the open track data into Live Link equivalent data. This will establish any static data if the InData specifies it. */
	void PushDataToLiveLink_AnyThread(const FLiveLinkOpenTrackIODatagramHeader& Header, FLiveLinkOpenTrackIOData InData);

private:
	/** Remove all transform subjects from the LL source. */
	void RemoveAllTransformSubjects(FLiveLinkOpenTrackIOCache* Cache);

	/** Push transform data to Live Link if the user has asked for it in the SavedSourceSettings. New subjects will get created automatically. */
	void ConditionallyPushLiveLinkTransformData(FLiveLinkOpenTrackIOCache* Cache, const FLiveLinkOpenTrackIOData& InData);
	
	struct FInboundMessage
	{
		/** Holds the segment data. */
		TSharedPtr<FArrayReader, ESPMode::ThreadSafe> Data;

		/** Holds the sender's network endpoint. */
		FIPv4Endpoint Sender;
	};

	/** Pointer to implementation of our OpenTrackIO cache so that we can track camera and lens information. */
	using FOpenTrackIOCachePtr = TPimplPtr<FLiveLinkOpenTrackIOCache>;

	/** Keep track of payloads per endpoint. This is used to keep track of segmented data per endpoint.  */
	TMap<FIPv4Endpoint, FOpenTrackIOHeaderWithPayload> WorkingPayloads;

	/** Cache of data relevant to open track protocol. It is keyed by the sourceId. We can support multiple source ids */
	TMap<FString, FOpenTrackIOCachePtr> OpenTrackIOCacheMap;
	
	/** Holds the queue of inbound messages. */
	TMpscQueue<FInboundMessage> Inbound;

	/** The LiveLink client provided via ReceiveClient*/
	ILiveLinkClient* Client = nullptr;

	/** Our identifier in LiveLink */
	FGuid SourceGuid;

	/** Text objects that are reflected back in the Live Link UI. */
	FText SourceType;
	FText SourceMachineName;
	FText SourceStatus;

	/** Handle the source settings for this source. The IP addresses are stored so that they can be changed after source creation. */
	TObjectPtr<ULiveLinkOpenTrackIOSourceSettings> SavedSourceSettings;

	/** Holds the connection settings to use for this source. This is established when the source is first created. */
	FLiveLinkOpenTrackIOConnectionSettings ConnectionSettings;

	/** Holds the multicast socket. */
	FSocket* MulticastSocket = nullptr;

	/** Holds the unicast socket receiver. */
	TUniquePtr<FLiveLinkOpenTrackIOUdpSocketReceiver> UnicastReceiver;
	
	/** Holds the multicast socket receiver. */
	TUniquePtr<FLiveLinkOpenTrackIOUdpSocketReceiver> MulticastReceiver;

	/** Holds the unicast socket. */
	FSocket* UnicastSocket = nullptr;

	/** Holds the local endpoint to receive messages. */
	FIPv4Endpoint UnicastEndpoint;

	/** Multicast Endpoint endpoint to receive messages. */
	FIPv4Endpoint MulticastEndpoint;
	
	/** Threadsafe Bool for terminating the main thread loop */
	FThreadSafeBool Stopping;
	
	/** Thread to run updates on */
	TUniquePtr<FRunnableThread> Thread;

	/** Name of the running updates thread. Stored for debuggablity across multiple sources. */
	FString ThreadName;

	/** We don't start immediately after source contruction. We wait for the first engine tick. */
	FDelegateHandle DeferredStartDelegateHandle;

	/** Rate at which we poll the inbound queues. */
	uint32 LocalUpdateRateInHz = 60;

	/** Bool to indicate if we have started listening connections. Only used in running thread. */
	bool bHasStartedSockets = false;

	/** Variable to track the connection state from the game thread so that we can update the source status text. */
	ELiveLinkOpenTrackIOState GameThreadConnectionState = ELiveLinkOpenTrackIOState::NotStarted;

	/** Connection status */
	std::atomic<ELiveLinkOpenTrackIOState> ConnectionState = ELiveLinkOpenTrackIOState::NotStarted;

	/** Counter to track the number of inbound OpenTrackIO packets received. */
	std::atomic<uint64> OpenTrackIOPacketCount = 0;

	/** Cached sender ip address, used to update the UI */
	FIPv4Endpoint LastSender_RunnableThread;
};
