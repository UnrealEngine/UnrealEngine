// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkOpenTrackIOSource.h"

#include "Engine/Engine.h"

#include "LiveLinkOpenTrackIOConversions.h"

#include "LiveLinkTypes.h"
#include "ILiveLinkClient.h"

#include "LiveLinkOpenTrackIOTypes.h"
#include "LiveLinkOpenTrackIOLiveLinkTypes.h"

#include "LiveLinkOpenTrackIO.h"
#include "LiveLinkOpenTrackIOSourceSettings.h"
#include "LiveLinkOpenTrackIOParser.h"
#include "LiveLinkOpenTrackIOTranscoder.h"
#include "LiveLinkOpenTrackIOUdpSocketReceiver.h"

#include "Roles/LiveLinkCameraRole.h"
#include "LiveLinkOpenTrackIORole.h"

#include "HAL/Platform.h"
#include "Misc/CoreDelegates.h"

#include "Common/UdpSocketBuilder.h"

#include "Roles/LiveLinkTransformRole.h"
#include "Roles/LiveLinkTransformTypes.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"

#define LOCTEXT_NAMESPACE "LiveLinkOpenTrackIOSource"

namespace UE::LiveLinkOpenTrackIO::Private
{

TOptional<FIPv4Endpoint> ParseEndpoint(const FString& InEndpointString)
{
	FIPv4Endpoint Endpoint;
	bool bParsedAddr = FIPv4Endpoint::Parse(InEndpointString, Endpoint);
	if (!bParsedAddr)
	{
		bParsedAddr = FIPv4Endpoint::FromHostAndPort(InEndpointString, Endpoint);
	}
	if (bParsedAddr)
	{
		// Detect 169.254.x.x addresses.
		if (Endpoint.Address.A == 169 && Endpoint.Address.B == 254)
		{
			UE_LOG(LogLiveLinkOpenTrackIO, Warning, TEXT("Detected IPv4 address in the form of 169.254.x.x. This is a link assigned address and may prevent you from reaching external endpoints. "));
		}

		return Endpoint;
	}

	return {};
}

void DoJoinMulticastGroup(const TSharedRef<FInternetAddr>& MulticastAddr, const TSharedPtr<FInternetAddr>& IpAddr, FSocket* MulticastSocket)
{
	if (!IpAddr.IsValid())
	{
		return;
	}
	const bool bJoinedGroup = MulticastSocket->JoinMulticastGroup(*MulticastAddr, *IpAddr);
	if (bJoinedGroup)
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Display, TEXT("Added local interface '%s' to multicast group '%s'"),
			   *IpAddr->ToString(false), *MulticastAddr->ToString(true));
	}
	else
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Warning, TEXT("Failed to join multicast group '%s' on detected local interface '%s'"),
			   *MulticastAddr->ToString(true), *IpAddr->ToString(false));
	}
}

void JoinedToGroup(const FIPv4Endpoint& UnicastEndpoint, const FIPv4Endpoint& MulticastEndpoint, FSocket* MulticastSocket)
{
#if PLATFORM_SUPPORTS_UDP_MULTICAST_GROUP
	TSharedRef<FInternetAddr> MulticastAddr = MulticastEndpoint.ToInternetAddr();
	if (UnicastEndpoint.Address == FIPv4Address::Any)
	{
		TArray<TSharedPtr<FInternetAddr>> LocapIps;
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLocalAdapterAddresses(LocapIps);
		for (const TSharedPtr<FInternetAddr>& LocalIp : LocapIps)
		{
			DoJoinMulticastGroup(MulticastAddr, LocalIp, MulticastSocket);
		}

		// GetLocalAdapterAddresses returns empty list when all network adapters are offline
		if (LocapIps.Num() == 0)
		{
			bool bCanBindAll = false;
			DoJoinMulticastGroup(MulticastAddr, ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLocalHostAddr(*GLog, bCanBindAll), MulticastSocket);
		}
	}
	else
	{
		TSharedRef<FInternetAddr> UnicastAddr = UnicastEndpoint.ToInternetAddr();
		DoJoinMulticastGroup(MulticastAddr, UnicastAddr , MulticastSocket);
	}
#endif
}

/**
 * Makes the Multicast Endpoint to use per the opentrackio spec.
 * Source Number will be clamped to 1..200 per opentrackio.org.
 * 
 * @param InSourceNumber  OpenTrackIO Source Number to encode into the fourth octet.
 * @param InPortNumber    UDP multicast port number.
 *
 * @return FIPv4Endpoint  The multicast address (235.135.1.<SourceNumber>:<PortNumber>).
 */
FIPv4Endpoint MakeMulticastAddressFromSourceNumber(uint8 InSourceNumber, uint16 InPortNumber = 55555)
{
	const uint8 SourceNumber = FMath::Clamp(InSourceNumber, 1, 200);
	return FIPv4Endpoint(FIPv4Address(235, 135, 1, SourceNumber), InPortNumber);
}

}

FLiveLinkOpenTrackIOSource::FLiveLinkOpenTrackIOSource(FLiveLinkOpenTrackIOConnectionSettings InConnectionSettings)
	: ConnectionSettings(MoveTemp(InConnectionSettings))
{
	SourceType = LOCTEXT("SourceType_OpenTrackIO", "OpenTrack I/O");
	SourceStatus = LOCTEXT("Startup", "Waiting for startup...");

	DeferredStartDelegateHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FLiveLinkOpenTrackIOSource::Start);
}

FLiveLinkOpenTrackIOSource::~FLiveLinkOpenTrackIOSource()
{
	CloseSockets();

	if (DeferredStartDelegateHandle.IsValid())
	{
		FCoreDelegates::OnEndFrame.Remove(DeferredStartDelegateHandle);
	}
}

void FLiveLinkOpenTrackIOSource::ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid)
{
	Client = InClient;
	SourceGuid = InSourceGuid;
}

bool FLiveLinkOpenTrackIOSource::IsSourceStillValid() const
{
	const bool bIsSourceValid = !Stopping && GameThreadConnectionState == ELiveLinkOpenTrackIOState::Receiving; 
	return true;
}

bool FLiveLinkOpenTrackIOSource::RequestSourceShutdown()
{
	Stop();

	return true;
}

void FLiveLinkOpenTrackIOSource::Update()
{
	if (GameThreadConnectionState != ConnectionState)
	{
		GameThreadConnectionState = ConnectionState;

		switch (GameThreadConnectionState)
		{
			case ELiveLinkOpenTrackIOState::ResetRequested:
				SourceStatus = LOCTEXT("Resetting", "Resetting source.");
				break;
			case ELiveLinkOpenTrackIOState::EndpointsReady:
				SourceStatus = LOCTEXT("EndpointsReady", "Starting socket setup.");
				break;
			case ELiveLinkOpenTrackIOState::Receiving:
				break;
			default:
				SourceStatus = LOCTEXT("NotStarted", "Not started");
		};
	}

	if (GameThreadConnectionState == ELiveLinkOpenTrackIOState::Receiving)
	{
		if (OpenTrackIOPacketCount > 0)
		{
			SourceStatus = LOCTEXT("Receiving", "Receiving.");
		}
		else
		{
			SourceStatus = LOCTEXT("WaitingForData", "Waiting for data.");
		}
	}
}

void FLiveLinkOpenTrackIOSource::Start()
{
	check(DeferredStartDelegateHandle.IsValid());

	FCoreDelegates::OnEndFrame.Remove(DeferredStartDelegateHandle);
	DeferredStartDelegateHandle.Reset();

	SourceStatus = LOCTEXT("Initialization", "Initializing receivers...");
	ThreadName = "LiveLinkOpenTrackIO Receiver";
	ThreadName.AppendInt(FAsyncThreadIndex::GetNext());

	Thread.Reset(FRunnableThread::Create(this, *ThreadName, 128 * 1024, TPri_Normal, FPlatformAffinity::GetPoolThreadMask()));
}

void FLiveLinkOpenTrackIOSource::Stop()
{
	Stopping = true;
}

void FLiveLinkOpenTrackIOSource::ParseEndpointFromSourceSettings()
{
	check(IsValid(SavedSourceSettings));
	
	using namespace UE::LiveLinkOpenTrackIO::Private; 
	if (TOptional<FIPv4Endpoint> InUniEndpoint = ParseEndpoint(SavedSourceSettings->UnicastEndpoint))
	{
		UnicastEndpoint = *InUniEndpoint;

		// Note: The Unicast port number is not used when using multicast, only the address (which is used as an interface address to bind to).
		UnicastEndpoint.Port = ConnectionSettings.UnicastPort;

		MulticastEndpoint = MakeMulticastAddressFromSourceNumber(ConnectionSettings.SourceNumber, SavedSourceSettings->MulticastPort);
		ConnectionState = ELiveLinkOpenTrackIOState::EndpointsReady;
	}
}

void FLiveLinkOpenTrackIOSource::InitializeSettings(ULiveLinkSourceSettings* Settings)
{
	ILiveLinkSource::InitializeSettings(Settings);

	if (ULiveLinkOpenTrackIOSourceSettings* OpenTrackIOSettings = Cast<ULiveLinkOpenTrackIOSourceSettings>(Settings))
	{
		// Cache this for details to properties with the right context.
		OpenTrackIOSettings->Protocol = ConnectionSettings.Protocol;

		SavedSourceSettings = OpenTrackIOSettings;

		ParseEndpointFromSourceSettings();
	}
	else
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Error, TEXT("Invalid source settings."));
	}
}

void FLiveLinkOpenTrackIOSource::ResetSockets()
{
	SourceStatus = LOCTEXT("Resetting", "Resetting source.");
	ConnectionState = ELiveLinkOpenTrackIOState::ResetRequested;
	if (IsValid(SavedSourceSettings))
	{
		SavedSourceSettings->AssignedUnicastEndpoint = TEXT("");
	}

	OpenTrackIOPacketCount = 0;
}

void FLiveLinkOpenTrackIOSource::OnSettingsChanged(ULiveLinkSourceSettings* Settings, const FPropertyChangedEvent& PropertyChangedEvent)
{
	ILiveLinkSource::OnSettingsChanged(Settings, PropertyChangedEvent);

	const FProperty* const MemberProperty = PropertyChangedEvent.MemberProperty;
	const FProperty* const Property = PropertyChangedEvent.Property;
	if (Property && MemberProperty && (PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive))
	{
		if (ensureMsgf(IsValid(SavedSourceSettings), TEXT("The LiveLinkOpenTrackIO source settings have become invalid.  Please re-create the source.")))
		{
			// If the user has changed the endpoint addresses then we need to reset the socket connection and re-establish receivers. 
			const FName PropertyName = Property->GetFName();
			const FName MemberPropertyName = MemberProperty->GetFName();
			if (PropertyName == GET_MEMBER_NAME_CHECKED(ULiveLinkOpenTrackIOSourceSettings, UnicastEndpoint)
				|| PropertyName == GET_MEMBER_NAME_CHECKED(ULiveLinkOpenTrackIOSourceSettings, MulticastPort))
			{
				// Start the reset process.
				ResetSockets();
			}
		}
	}
}
	
double FLiveLinkOpenTrackIOSource::DevicePollWaitTime() const
{
	const double UpdateRateInHz = LocalUpdateRateInHz > 0 ? (double) LocalUpdateRateInHz : 60.0;
	return 1.0 / UpdateRateInHz;
}

void FLiveLinkOpenTrackIOSource::HandleInboundData(const TSharedPtr<FArrayReader, ESPMode::ThreadSafe>& Data, const FIPv4Endpoint& InSender)
{
	if (Stopping)
	{
		return;
	}

	Inbound.Enqueue(FInboundMessage{ Data, InSender });

	/** TODO Rather than a busy loop we should use FEvent to trigger thread wake-up. */
}

bool FLiveLinkOpenTrackIOSource::ConsumeInboundData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(OpenTrackIO::ConsumeInboundData);

	bool bProcessedData = false;
	FInboundMessage Message;

	while (Inbound.Dequeue(Message))
	{
		if (!Message.Data.IsValid())
		{
			continue;
		}

		TArrayView<const uint8> MessageData(Message.Data->GetData(), Message.Data->Num());

		FOpenTrackIOHeaderWithPayload& PayloadContainer = WorkingPayloads.FindOrAdd(Message.Sender);
		if (UE::OpenTrackIO::Private::GetHeaderAndPayloadFromBytes(MessageData, PayloadContainer))
		{
			// Update Source Machine so the user can identify the sending machine.
			if (LastSender_RunnableThread != Message.Sender)
			{
				LastSender_RunnableThread = Message.Sender;
				AsyncTask(ENamedThreads::GameThread, [this, Sender = Message.Sender]() {
						SourceMachineName = Sender.Address.ToText();
				});
			}

			bProcessedData = true;
			OpenTrackIOPacketCount++;

			if (PayloadContainer.GetHeader().IsLastSegment())
			{
				{
					// Scoped because want to prevent access to const & Header beyond this use.
					const FLiveLinkOpenTrackIODatagramHeader& Header = PayloadContainer.GetHeader();
					TOptional<FLiveLinkOpenTrackIOData> Data = UE::OpenTrackIO::Private::ParsePayload(PayloadContainer);
					if (Data)
					{
						// This is a sink and we give up FLiveLinkOpenTrackData to optimize moving the OpenTrack data around.
						PushDataToLiveLink_AnyThread(Header, MoveTemp(*Data));
					}
				}
				// Remove the working payload from our table. This must happen 
				WorkingPayloads.Remove(Message.Sender);
			}
		}
		else
		{
			UE_LOG(LogLiveLinkOpenTrackIO, Display, TEXT("Failed to handle inbound data."));
		}
	}
	return bProcessedData;
}

void FLiveLinkOpenTrackIOSource::RemoveAllTransformSubjects(FLiveLinkOpenTrackIOCache* Cache)
{
	// Remove any transform subjects based on this name change. 
	for (FName TransformSubjectName : Cache->TransformSubjectNames)
	{
		Client->RemoveSubject_AnyThread({ SourceGuid, TransformSubjectName });
	}
	Cache->TransformSubjectNames.Reset();
}

void FLiveLinkOpenTrackIOSource::ConditionallyPushLiveLinkTransformData(FLiveLinkOpenTrackIOCache* Cache, const FLiveLinkOpenTrackIOData& InData)
{
	const bool bEnableTransformSubjects = IsValid(SavedSourceSettings) ? SavedSourceSettings->ShouldExtractTransformSubjects() : false; 
	if (!bEnableTransformSubjects)
	{
		RemoveAllTransformSubjects(Cache);
		return;
	}

	for (const FLiveLinkOpenTrackIOTransform& Transform : InData.Transforms)
	{
		FName TransformName = Cache->GetTransformName(Transform);
		if (!Cache->TransformSubjectNames.Contains(TransformName))
		{
			FLiveLinkStaticDataStruct StaticData(FLiveLinkTransformStaticData::StaticStruct());
			FLiveLinkTransformStaticData& NewStaticData = *StaticData.Cast<FLiveLinkTransformStaticData>();
			NewStaticData.bIsLocationSupported = true;
			NewStaticData.bIsRotationSupported = true;
			NewStaticData.bIsScaleSupported = true;
			
			Client->PushSubjectStaticData_AnyThread({ SourceGuid, TransformName }, ULiveLinkTransformRole::StaticClass(), MoveTemp(StaticData));
		}

		Cache->TransformSubjectNames.Add(TransformName);
		FLiveLinkFrameDataStruct FrameData(FLiveLinkTransformFrameData::StaticStruct());
		FLiveLinkTransformFrameData& NewFrameData = *FrameData.Cast<FLiveLinkTransformFrameData>();

		NewFrameData.Transform = LiveLinkOpenTrackIOConversions::ToUnrealTransform(Transform);
		Client->PushSubjectFrameData_AnyThread({SourceGuid,TransformName}, MoveTemp(FrameData));
	}
}

void FLiveLinkOpenTrackIOSource::PushDataToLiveLink_AnyThread(const FLiveLinkOpenTrackIODatagramHeader& Header, FLiveLinkOpenTrackIOData InData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(OpenTrackIO::PushDataToLiveLink_AnyThread);

	FLiveLinkOpenTrackIOCache* Cache;

	// Find the right cache for this OpenTrackIO source id and number
	{
		const FString OpenTrackIOStreamKey = FString::Printf(TEXT("%s:%d"), *InData.SourceId, InData.SourceNumber);

		if (OpenTrackIOCacheMap.Contains(OpenTrackIOStreamKey))
		{
			Cache = OpenTrackIOCacheMap.FindChecked(OpenTrackIOStreamKey).Get();
		}
		else
		{
			Cache = OpenTrackIOCacheMap.Add(OpenTrackIOStreamKey, MakePimpl<FLiveLinkOpenTrackIOCache>()).Get();
		}
	}

	if (!Cache->IsPacketInSequence(Header.SequenceNumber, InData.Timing.SampleRate.GetFrameRate()))
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Warning, TEXT("Received packet for %s is out of sequence. Discarding %d."), *InData.SourceId, Header.SequenceNumber);
		return;
	}
	
	// Update the OpenTrackIO static camera data (make, model, etc.)
	if (InData.Static.Camera.IsValid())
	{
		Cache->StaticCamera = InData.Static.Camera;
	}

	// Update the OpenTrackIO static lens data
	if (InData.Static.Lens.IsValid())
	{
		Cache->StaticLens = InData.Static.Lens;
	}

	// Detect if the new OpenTrackIO data changes the Subject Name
	bool bSubjectNameChanged = false;
	{
		const FName SubjectName = Cache->GetSubjectNameFromData(ConnectionSettings.SubjectName, InData);

		if (Cache->SubjectName != SubjectName)
		{
			// Flag this because we'll need to push static data to add the new subject name.
			bSubjectNameChanged = true;

			// Remove the previous Live Link subject, since the name is different.
			if (!Cache->SubjectName.IsNone())
			{
				Client->RemoveSubject_AnyThread({ SourceGuid, Cache->SubjectName });
			}
			RemoveAllTransformSubjects(Cache);

			Cache->SubjectName = SubjectName;
		}
	}

	const bool bShouldApplyTransform = IsValid(SavedSourceSettings) && SavedSourceSettings->ShouldApplyXformToCamera();
	
	// Update the static data if it has changed or if the subject name was updated.
	{
		FLiveLinkStaticDataStruct StaticData = Cache->MakeStaticData(InData, bShouldApplyTransform);
		const bool bStaticDataChanged = Cache->StaticData != StaticData;

		if (bSubjectNameChanged || bStaticDataChanged)
		{
			Cache->StaticData.InitializeWith(StaticData);
			Client->PushSubjectStaticData_AnyThread({ SourceGuid, Cache->SubjectName }, ULiveLinkOpenTrackIORole::StaticClass(), MoveTemp(StaticData));
		}
	}
	
	ConditionallyPushLiveLinkTransformData(Cache, InData);

	// Push the per-frame data
	FLiveLinkFrameDataStruct FrameData = Cache->MakeFrameData(InData, bShouldApplyTransform);
	FLiveLinkOpenTrackIOFrameData& OpenTrackIOData = *FrameData.Cast<FLiveLinkOpenTrackIOFrameData>();

	// Note we are moving the InData into the LL data.
	OpenTrackIOData.OpenTrackData = MoveTemp(InData);
	
	Client->PushSubjectFrameData_AnyThread(	{ SourceGuid, Cache->SubjectName },	MoveTemp(FrameData) );
	
	Cache->UpdateLastKnownSequenceNumber(Header.SequenceNumber);
}

void FLiveLinkOpenTrackIOSource::CloseSockets()
{
	// Stop the receivers

	if (MulticastReceiver)
	{
		MulticastReceiver->Stop();
	}
	
	if (UnicastReceiver)
	{
		UnicastReceiver->Stop();
	}

	// Wait until they are confirmed to not be using the sockets.

	if (MulticastReceiver)
	{
		MulticastReceiver->WaitForStop();
	}

	if (UnicastReceiver)
	{
		UnicastReceiver->WaitForStop();
	}

	MulticastReceiver.Reset();
	UnicastReceiver.Reset();

	// Destroy the sockets

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	check(SocketSubsystem);

	if (MulticastSocket)
	{
		SocketSubsystem->DestroySocket(MulticastSocket);
		MulticastSocket = nullptr;
	}
	if (UnicastSocket)
	{
		SocketSubsystem->DestroySocket(UnicastSocket);
		UnicastSocket = nullptr;
	}

	OpenTrackIOCacheMap.Reset();
}

bool FLiveLinkOpenTrackIOSource::OpenMulticastSocket()
{
	// Create an IPv4 TCP Socket
	const uint32 ReceiveBufferSize = 2 * 1024 * 1024;

	/** Create a multicast socket. */
	MulticastSocket = FUdpSocketBuilder(TEXT("UdpOpenTrackIO_MulticastSocket"))
		.AsNonBlocking()
		.AsReusable()
#if PLATFORM_WINDOWS

		/**
		 * If multiple bus instances bind the same unicast ip:port combination (allowed as the socket is marked as reusable), then for each packet
		 * sent to that ip:port combination, only one of the instances (at the discretion of the OS) will receive it. The instance that receives the
		 * packet may vary over time, seemingly based on the congestion of its socket. This isn't the intended usage.
		 *
		 * To allow traffic to be sent directly to unicast for discovery, set the interface and port for the unicast endpoint
		 * However for legacy reason, keep binding this as well, although it might be unreliable in some cases
		 */
		.BoundToAddress(UnicastEndpoint.Address)
#endif
		.BoundToPort(MulticastEndpoint.Port)
#if PLATFORM_SUPPORTS_UDP_MULTICAST_GROUP
		.WithMulticastLoopback()
		.WithMulticastInterface(UnicastEndpoint.Address)
#endif
		.WithReceiveBufferSize(ReceiveBufferSize);

	if (!MulticastSocket)
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Warning, TEXT("StartTransport failed to create multicast socket on %s, joined to %s"), *UnicastEndpoint.ToString(), *MulticastEndpoint.ToString());
		return false;
	}

	UE::LiveLinkOpenTrackIO::Private::JoinedToGroup(UnicastEndpoint, MulticastEndpoint, MulticastSocket);

	// Create receiver for socket above

	const FTimespan ThreadWaitTime = FTimespan::FromMilliseconds(100);

	MulticastReceiver = MakeUnique<FLiveLinkOpenTrackIOUdpSocketReceiver>(MulticastSocket, ThreadWaitTime, TEXT("LiveLinkOpenTransportIO_MulticastReceiver"));
	MulticastReceiver->OnDataReceived().BindRaw(this, &FLiveLinkOpenTrackIOSource::HandleInboundData);
	MulticastReceiver->SetMaxReadBufferSize(2048);
	MulticastReceiver->Start();

	return true;
}

bool FLiveLinkOpenTrackIOSource::OpenUnicastSocket()
{
	// Create an IPv4 TCP Socket
	const uint32 ReceiveBufferSize = 2 * 1024 * 1024;

	UnicastSocket = FUdpSocketBuilder(TEXT("UdpOpenTrackIO_UnicastSocket"))
		.AsNonBlocking()
		.BoundToEndpoint(UnicastEndpoint)
		.WithMulticastLoopback()
		.WithReceiveBufferSize(ReceiveBufferSize);

	if (!UnicastSocket)
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Error, TEXT("Failed to create OpenTrackIO socket on %s"), *UnicastEndpoint.ToString());
		return false;
	}

	const int32 PortNo = UnicastSocket->GetPortNo();
	FString IpPortStr = FString::Format(TEXT("{0}:{1}"), { UnicastEndpoint.Address.ToString(), PortNo });
	UE_LOG(LogLiveLinkOpenTrackIO, Display, TEXT("OpenTrackIO unicast socket socket bound to '%s'."), *IpPortStr);

	AsyncTask(ENamedThreads::GameThread, [IpPortStr, this]() {

		if (IsValid(SavedSourceSettings))
		{
			SavedSourceSettings->AssignedUnicastEndpoint = IpPortStr;
		}
		});

	// Create receiver for socket above

	const FTimespan ThreadWaitTime = FTimespan::FromMilliseconds(100);

	UnicastReceiver = MakeUnique<FLiveLinkOpenTrackIOUdpSocketReceiver>(UnicastSocket, ThreadWaitTime, TEXT("LiveLinkOpenTransportIO_UnicastReceiver"));
	UnicastReceiver->OnDataReceived().BindRaw(this, &FLiveLinkOpenTrackIOSource::HandleInboundData);
	UnicastReceiver->SetMaxReadBufferSize(2048);
	UnicastReceiver->Start();

	return true;
}


bool FLiveLinkOpenTrackIOSource::OpenSockets()
{
	if (ConnectionState != ELiveLinkOpenTrackIOState::EndpointsReady)
	{
		return false;
	}

	switch (ConnectionSettings.Protocol)
	{
	case ELiveLinkOpenTrackIONetworkProtocol::Unicast:
	{
		if (!OpenUnicastSocket())
		{
			return false;
		}

		break;
	}
	case ELiveLinkOpenTrackIONetworkProtocol::Multicast:
	{
		if (!OpenMulticastSocket())
		{
			return false;
		}

		break;
	}
	default:
	{
		return false;
	}
	}

	ConnectionState = ELiveLinkOpenTrackIOState::Receiving;
	
	return true;
}

uint32 FLiveLinkOpenTrackIOSource::Run()
{
	double SleepDeltaTime = DevicePollWaitTime();

	double LastDataReadTime = FPlatformTime::Seconds();
	while (!Stopping)
	{
		// Make sure we do not exceed our local update rate.
		ON_SCOPE_EXIT{
			FPlatformProcess::Sleep(SleepDeltaTime);
		};

		if (!GIsRunning)
		{
			continue;
		}

		if (!bHasStartedSockets)
		{
			bHasStartedSockets = OpenSockets();
			continue;
		}

		/** Read the incoming data queue and push that into Live Link. */
		if (ConsumeInboundData())
		{
			LastDataReadTime = FPlatformTime::Seconds();
		}

		/** If the user has requested a connection reset. Close the socket and attempt to re-open on the next loop iteration. */
		if (ConnectionState == ELiveLinkOpenTrackIOState::ResetRequested)
		{
			CloseSockets();

			/** Re-parse the endpoints to reset the connection. This will set the flag to allow the socket to reconnect. */
			ParseEndpointFromSourceSettings();
			bHasStartedSockets = false;
		}

		if ((FPlatformTime::Seconds() - LastDataReadTime) > 1.0)
		{
			/** We have lost in-bound data.  Reset the socket read count. */
			OpenTrackIOPacketCount = 0;
		}

		SleepDeltaTime = DevicePollWaitTime();
	}

	CloseSockets();
	
	return 0;
}

#undef LOCTEXT_NAMESPACE
