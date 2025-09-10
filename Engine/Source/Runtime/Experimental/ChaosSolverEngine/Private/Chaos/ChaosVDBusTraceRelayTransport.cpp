// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/ChaosVDBusTraceRelayTransport.h"

#if WITH_CHAOS_VISUAL_DEBUGGER

#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"
#include "Chaos/ChaosVDRemoteSessionsManager.h"
#include "Serialization/BitWriter.h"
#include "Serialization/BufferArchive.h"
#include "Trace/RelayTraceWriter.h"

namespace Chaos::VD
{

void FBusTraceRelayTransport::Initialize()
{
	FChaosVDRuntimeModule& CVDRuntimeModule = FChaosVDRuntimeModule::Get();
	CVDRuntimeModule.RegisterExternalRelayExecutor(FChaosVDRelayTraceDataDelegate::CreateRaw(this, &FBusTraceRelayTransport::RelayTraceDataFromWriter));

	RecordingStartedHandle = CVDRuntimeModule.RegisterRecordingStartedCallback(FChaosVDRecordingStateChangedDelegate::FDelegate::CreateRaw(this, &FBusTraceRelayTransport::HandleCVDRecordingStarted));
	RecordingStoppedHandle = CVDRuntimeModule.RegisterRecordingStopCallback(FChaosVDRecordingStateChangedDelegate::FDelegate::CreateRaw(this, &FBusTraceRelayTransport::HandleCVDRecordingStopped));

	if (CVDRuntimeModule.IsRecording())
	{
		HandleCVDRecordingStarted();
	}
}

void FBusTraceRelayTransport::Shutdown()
{
	if (MessageEndpoint)
	{
		MessageEndpoint->Disable();
		MessageEndpoint = nullptr;
	}

	MessageBus = nullptr;

	if (FChaosVDRuntimeModule::IsLoaded())
	{
		FChaosVDRuntimeModule& CVDRuntimeModule = FChaosVDRuntimeModule::Get();
		CVDRuntimeModule.UnregisterCurrentExternalRelayExecutor();
		CVDRuntimeModule.RemoveRecordingStartedCallback(RecordingStartedHandle);
		CVDRuntimeModule.RemoveRecordingStopCallback(RecordingStoppedHandle);
	}
	
	FTSTicker::RemoveTicker(PublishStatusTickerDelegate);
}

void FBusTraceRelayTransport::SetMessageBus(TWeakPtr<IMessageBus> NewMessageBus)
{
	if (MessageEndpoint)
	{
		MessageEndpoint->Disable();
		MessageEndpoint = nullptr;
	}

	MessageBus = NewMessageBus;

	TSharedPtr<IMessageBus> MessageBusPtr = MessageBus.Pin();
	if (!MessageBusPtr)
	{
		return;
	}

	FMessageEndpointBuilder EndPointBuilder = FMessageEndpoint::Builder(FName("TraceRelayTransportEndPoint"), MessageBusPtr.ToSharedRef());
	
#if WITH_EDITOR
		EndPointBuilder.Handling<FChaosVDRelayTraceDataMessage>(this, &FBusTraceRelayTransport::HandleRelayTraceDataReceivedMessage);
		EndPointBuilder.Handling<FChaosVDRelayTraceStatusMessage>(this, &FBusTraceRelayTransport::HandleRelayTraceStatusMessage);
#endif

	MessageEndpoint = EndPointBuilder.Build();

	if (!MessageEndpoint)
	{
		return;
	}

#if WITH_EDITOR
		MessageEndpoint->Subscribe<FChaosVDRelayTraceDataMessage>();
		MessageEndpoint->Subscribe<FChaosVDRelayTraceStatusMessage>();
#endif

	MessageEndpoint->Enable();
}

void FBusTraceRelayTransport::RegisterRelayDataReceiverForSessionID(FGuid RemoteSessionID, const FProcessReceivedRelayDataDelegate& InProcessDataDelegate)
{
	if (!ensure(!ReceivedDataHandlerBySessionID.Contains(RemoteSessionID)))
	{
		return;
	}

	ReceivedDataHandlerBySessionID.Add(RemoteSessionID, InProcessDataDelegate);
}

void FBusTraceRelayTransport::UnregisterRelayDataReceiverForSessionID(FGuid RemoteSessionID)
{
	ReceivedDataHandlerBySessionID.Remove(RemoteSessionID);
}

bool FBusTraceRelayTransport::PublishRelayStatus(float DeltaTime)
{
	constexpr bool bContinueTicking = true;
	if (!MessageEndpoint)
	{
		// The message bus endpoint might be created later, so keep ticking
		return bContinueTicking;
	}

	MessageEndpoint->Publish(FMessageEndpoint::MakeMessage<FChaosVDRelayTraceStatusMessage>(LastKnownStatus), EMessageScope::Network);

	return bContinueTicking;
}

void FBusTraceRelayTransport::UpdateLastKnownRelayStatus(const FRelayTraceWriter& InRelayTraceWriter, ERelayThrottlingState ThrottlingState)
{
	LastKnownStatus.InstanceId = FChaosVDRemoteSessionsManager::LocalSessionID;
	LastKnownStatus.QueuedDataBytesNum = InRelayTraceWriter.GetQueuedBytesNum();
	LastKnownStatus.ThrottlingState = ThrottlingState;
}

void FBusTraceRelayTransport::RelayTraceDataFromWriter(FRelayTraceWriter& InRelayTraceWriter)
{
	while (InRelayTraceWriter.HasPendingBunches())
	{
		if (ExternalDataThrottleDelegate.IsBound())
		{
			if (!ExternalDataThrottleDelegate.Execute(InRelayTraceWriter.NextPendingBunchSize()))
			{
				UpdateLastKnownRelayStatus(InRelayTraceWriter, ERelayThrottlingState::Active);
				return;
			}
		}

		TOptional<TUniquePtr<FBufferArchive>> PendingBytesBunch = InRelayTraceWriter.DequeuePendingBunch();

		if (PendingBytesBunch.IsSet())
		{
			FChaosVDRelayTraceDataMessage DataPacket;
			DataPacket.InstanceId = FChaosVDRemoteSessionsManager::LocalSessionID;
			DataPacket.DataBuffer = TArray<uint8>(PendingBytesBunch.GetValue()->GetData(), PendingBytesBunch.GetValue()->Num());

			SendRelayedTraceData(DataPacket);
		}
	}

	UpdateLastKnownRelayStatus(InRelayTraceWriter, ERelayThrottlingState::Inactive);
}

void FBusTraceRelayTransport::SendRelayedTraceData(const FChaosVDRelayTraceDataMessage& InRelayData)
{
	if (ensure(MessageEndpoint))
	{
		MessageEndpoint->Publish(FMessageEndpoint::MakeMessage<FChaosVDRelayTraceDataMessage>(InRelayData), EMessageScope::Network);
	}
}

void FBusTraceRelayTransport::HandleRelayTraceDataReceivedMessage(const FChaosVDRelayTraceDataMessage& InMessage, const TSharedRef<IMessageContext>& InContext)
{
	ForwardReceivedTraceData(InMessage);
}

void FBusTraceRelayTransport::ForwardReceivedTraceData(const FChaosVDRelayTraceDataMessage& InTraceDataPacket)
{
	FProcessReceivedRelayDataDelegate* FoundDataHandler = ReceivedDataHandlerBySessionID.Find(InTraceDataPacket.InstanceId);

	if (!ensure(FoundDataHandler))
	{
		return;
	}

	FoundDataHandler->ExecuteIfBound(InTraceDataPacket);
}

void FBusTraceRelayTransport::HandleRelayTraceStatusMessage(const FChaosVDRelayTraceStatusMessage& InMessage, const TSharedRef<IMessageContext>& InContext)
{
	UE_LOG(LogChaosVDRemoteSession, Verbose, TEXT("Remaining Trace Data to be relayed [%lld] | Throttling State [%s]"), InMessage.QueuedDataBytesNum, *UEnum::GetValueAsString(InMessage.ThrottlingState));
}

void FBusTraceRelayTransport::HandleCVDRecordingStarted()
{
	constexpr float DelayBetweenTicks = 2.0f;
	PublishStatusTickerDelegate = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FBusTraceRelayTransport::PublishRelayStatus), DelayBetweenTicks);
}

void FBusTraceRelayTransport::HandleCVDRecordingStopped()
{
	FTSTicker::RemoveTicker(PublishStatusTickerDelegate);
}

void FBusTraceRelayTransport::RegisterExternalDataThrottleHandler(const FCanSendDataDelegate& InExternalThrottleHandler)
{
	ExternalDataThrottleDelegate = InExternalThrottleHandler;
}

void FBusTraceRelayTransport::UnregisterExternalDataThrottleHandler()
{
	ExternalDataThrottleDelegate = FCanSendDataDelegate();
}
}
#endif // WITH_CHAOS_VISUAL_DEBUGGER