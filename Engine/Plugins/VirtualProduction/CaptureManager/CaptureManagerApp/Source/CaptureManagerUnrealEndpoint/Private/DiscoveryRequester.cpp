// Copyright Epic Games, Inc. All Rights Reserved.

#include "DiscoveryRequester.h"

#include "LiveLinkHubCaptureMessages.h"

#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"

#include "Async/CaptureTimerManager.h"

#include "CaptureUtilsModule.h"
#include "Network/NetworkMisc.h"

#include "Misc/CoreDelegates.h"

#include "HAL/PlatformTime.h"

DEFINE_LOG_CATEGORY(LogLiveLinkHubDiscovery)

namespace UE::CaptureManager
{

FDiscoveredClient::FDiscoveredClient(FGuid InClientID,
	FString InHostName,
	FString InIPAddress,
	uint16 InExportPort,
	FMessageAddress InMessageAddress)
	: ClientID(MoveTemp(InClientID))
	, HostName(MoveTemp(InHostName))
	, IPAddress(MoveTemp(InIPAddress))
	, ExportPort(InExportPort)
	, MessageAddress(MoveTemp(InMessageAddress))
{
}

FDiscoveredClient::FDiscoveredClient(const FDiscoveredClient& InOther)
	: ClientID(InOther.ClientID)
	, HostName(InOther.HostName)
	, IPAddress(InOther.IPAddress)
	, ExportPort(InOther.ExportPort)
	, MessageAddress(InOther.MessageAddress)
	, LastDiscoveryResponse(InOther.LastDiscoveryResponse.load())
{
}

FDiscoveredClient::FDiscoveredClient(FDiscoveredClient&& InOther)
	: ClientID(MoveTemp(InOther.ClientID))
	, HostName(MoveTemp(InOther.HostName))
	, IPAddress(MoveTemp(InOther.IPAddress))
	, ExportPort(InOther.ExportPort)
	, MessageAddress(MoveTemp(InOther.MessageAddress))
	, LastDiscoveryResponse(InOther.LastDiscoveryResponse.load())
{
}

bool FDiscoveredClient::IsActive() const
{
	const double CurrentLastDiscoveryResponse = LastDiscoveryResponse.load();
	const double CurrentTime = FPlatformTime::Seconds();

	return CurrentTime - CurrentLastDiscoveryResponse < InactiveTimeout;
}

FGuid FDiscoveredClient::GetClientID() const
{
	return ClientID;
}

FString FDiscoveredClient::GetHostName() const
{
	return HostName;
}

FString FDiscoveredClient::GetIPAddress() const
{
	return IPAddress;
}

uint16 FDiscoveredClient::GetExportPort() const
{
	return ExportPort;
}

FMessageAddress FDiscoveredClient::GetMessageAddress() const
{
	return MessageAddress;
}

void FDiscoveredClient::SetLastDiscoveryResponse(double InLastDiscoveryResponse)
{
	LastDiscoveryResponse.store(InLastDiscoveryResponse);
}

bool operator==(const FDiscoveredClient& InLeft, const FDiscoveredClient& InRight)
{
	return InLeft.MessageAddress == InRight.MessageAddress;
}

struct FDiscoveryRequester::FImpl
{
	static TSharedRef<FCaptureTimerManager> GetTimerManager();

	FImpl();
	~FImpl();

	void OnTick();
	void HandleDiscoveryResponse(
		const FDiscoveryResponse& InResponse,
		const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& InContext
	);

	void StartDiscoveryRequester();
	TArray<FDiscoveredClient> GetDiscoveredClients() const;

	FString LocalHostIPAddress;
	FString HostName;

	static constexpr float DiscoveryRequestPeriod = 3.0f;
	float TimeSinceLastDiscoveryRequest = 0.0f;

	FCaptureTimerManager::FTimerHandle TickerHandle;
	TSharedPtr<FMessageEndpoint> MessageEndpoint;

	FClientFound ClientFoundDelegate;
	FClientLost ClientLostDelegate;

	std::atomic_bool bStarted = false;

private:
	void RemoveStaleClients();
	mutable FCriticalSection Mutex;
	TArray<FDiscoveredClient> KnownClients;

	TSharedRef<FCaptureTimerManager> TimerManager;
};

TSharedRef<FCaptureTimerManager> FDiscoveryRequester::FImpl::GetTimerManager()
{
	FCaptureUtilsModule& CaptureUtils =
		FModuleManager::LoadModuleChecked<FCaptureUtilsModule>("CaptureUtils");
	return CaptureUtils.GetTimerManager();
}

FDiscoveryRequester::FImpl::FImpl()
	: bStarted(false)
	, TimerManager(GetTimerManager())
{
	TOptional<FString> IPAddress = GetLocalIpAddress();
	TOptional<FString> HostNameOpt = GetLocalHostName();

	if (IPAddress.IsSet() && HostNameOpt.IsSet())
	{
		LocalHostIPAddress = MoveTemp(IPAddress.GetValue());
		HostName = MoveTemp(HostNameOpt.GetValue());

		MessageEndpoint = FMessageEndpoint::Builder("DiscoveryRequester")
			.Handling<FDiscoveryResponse>(this, &FImpl::HandleDiscoveryResponse)
			.ReceivingOnAnyThread()
			;
	}
	else
	{
		UE_LOG(
			LogLiveLinkHubDiscovery,
			Warning,
			TEXT("Failed to determine the IP address or Host Name for the discovery requester, capture source discovery has been disabled")
		);
	}

}

FDiscoveryRequester::FImpl::~FImpl()
{
	FMessageEndpoint::SafeRelease(MessageEndpoint);

	TimerManager->RemoveTimer(TickerHandle);
}

TArray<FDiscoveredClient> FDiscoveryRequester::FImpl::GetDiscoveredClients() const
{
	FScopeLock Lock(&Mutex);
	return KnownClients;
}

void FDiscoveryRequester::FImpl::RemoveStaleClients()
{
	// We store the inactive clients just so we aren't iterating and removing from the array at the same time
	TArray<FDiscoveredClient> InactiveClients;

	// Store the client IDs so we can broadcast them all at the end (outside the scope lock)
	TArray<FGuid> LostClientIDs;

	FScopeLock Lock(&Mutex);

	for (const FDiscoveredClient& KnownClient : KnownClients)
	{
		if (!KnownClient.IsActive())
		{
			InactiveClients.Emplace(KnownClient);
		}
	}

	for (const FDiscoveredClient& InActiveClient : InactiveClients)
	{
		FGuid ClientID = InActiveClient.GetClientID();
		LostClientIDs.Emplace(MoveTemp(ClientID));
		KnownClients.Remove(InActiveClient);
	}

	Lock.Unlock();

	// Broadcast now we don't need the lock anymore
	for (const FGuid& LostClientId : LostClientIDs)
	{
		ClientLostDelegate.Broadcast(LostClientId);
	}
}

TArray<FDiscoveredClient> FDiscoveryRequester::GetDiscoveredClients() const
{
	return ImplPtr->GetDiscoveredClients();
}

FDiscoveryRequester::FClientFound& FDiscoveryRequester::ClientFound()
{
	return ImplPtr->ClientFoundDelegate;
}

FDiscoveryRequester::FClientLost& FDiscoveryRequester::ClientLost()
{
	return ImplPtr->ClientLostDelegate;
}

void FDiscoveryRequester::FImpl::OnTick()
{
	check(!IsInGameThread());

	if (!bStarted)
	{
		return;
	}

	RemoveStaleClients();

	FDiscoveryRequest* Message = FMessageEndpoint::MakeMessage<FDiscoveryRequest>();
	Message->HostName = HostName;

	MessageEndpoint->Publish(Message);
}

void FDiscoveryRequester::FImpl::HandleDiscoveryResponse(
	const FDiscoveryResponse& InResponse,
	const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& InContext
)
{
	check(!IsInGameThread());

	FScopeLock Lock(&Mutex);

	FDiscoveredClient* KnownClient =
		KnownClients.FindByPredicate([MessageAddress = InContext->GetSender()](const FDiscoveredClient& InDiscoveredClient)
			{
				return InDiscoveredClient.GetMessageAddress() == MessageAddress;
			});

	if (KnownClient)
	{
		KnownClient->SetLastDiscoveryResponse(FPlatformTime::Seconds());
		return;
	}

	// We bind the client ID to the message ID. It's just a convenient GUID.
	FGuid ClientID;
	bool bParseOK = FGuid::Parse(InContext->GetSender().ToString(), ClientID);

	check(bParseOK);

	if (bParseOK)
	{
		FDiscoveredClient Client(MoveTemp(ClientID), InResponse.HostName, InResponse.IPAddress, InResponse.ExportPort, InContext->GetSender());
		Client.SetLastDiscoveryResponse(FPlatformTime::Seconds());

		KnownClients.Emplace(Client);
		Mutex.Unlock();

		UE_LOG(LogLiveLinkHubDiscovery, Display, TEXT("New client discovered %s with IP address %s and endpoint ID: %s"), *Client.GetHostName(), *Client.GetIPAddress(), *Client.GetClientID().ToString());
		ClientFoundDelegate.Broadcast(Client);
	}
}

void FDiscoveryRequester::FImpl::StartDiscoveryRequester()
{
	bStarted = true;

	TickerHandle = TimerManager->AddTimer(FTimerDelegate::CreateRaw(this, &FImpl::OnTick), DiscoveryRequestPeriod, true);
}

FDiscoveryRequester::FDiscoveryRequester()
	: ImplPtr(MakeUnique<FImpl>())
{
}

FDiscoveryRequester::~FDiscoveryRequester() = default;

void FDiscoveryRequester::Start()
{
	ImplPtr->StartDiscoveryRequester();
}

} // namespace UE::CaptureManager
