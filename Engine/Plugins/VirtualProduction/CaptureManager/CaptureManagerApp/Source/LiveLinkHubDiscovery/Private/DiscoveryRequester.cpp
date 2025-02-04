// Copyright Epic Games, Inc. All Rights Reserved.

#include "Discovery/DiscoveryRequester.h"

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

FDiscoveredClient::FDiscoveredClient(FString InHostName,
									 FString InIPAddress,
									 uint16 InExportPort,
									 FMessageAddress InMessageAddress)
	: HostName(MoveTemp(InHostName))
	, IPAddress(MoveTemp(InIPAddress))
	, ExportPort(InExportPort)
	, MessageAddress(MoveTemp(InMessageAddress))
{
}

FDiscoveredClient::FDiscoveredClient(const FDiscoveredClient& InOther)
	: HostName(InOther.HostName)
	, IPAddress(InOther.IPAddress)
	, ExportPort(InOther.ExportPort)
	, MessageAddress(InOther.MessageAddress)
	, LastDiscoveryResponse(InOther.LastDiscoveryResponse.load())
{
}

FDiscoveredClient::FDiscoveredClient(FDiscoveredClient&& InOther)
	: HostName(MoveTemp(InOther.HostName))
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

	FClientDiscovered ClientDiscovered;

	std::atomic_bool bStarted = false;

private:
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

		FCoreDelegates::OnPostEngineInit.AddRaw(this, &FDiscoveryRequester::FImpl::StartDiscoveryRequester);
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

TArray<FDiscoveredClient> FDiscoveryRequester::GetDiscoveredClients() const
{
	return ImplPtr->GetDiscoveredClients();
}

FDelegateHandle FDiscoveryRequester::AddClientDiscoveredListener(FClientDiscovered::FDelegate InListener)
{
	return ImplPtr->ClientDiscovered.Add(MoveTemp(InListener));
}

void FDiscoveryRequester::RemoveClientDiscoveredListener(FDelegateHandle InListenerHandle)
{
	ImplPtr->ClientDiscovered.Remove(InListenerHandle);
}

void FDiscoveryRequester::FImpl::OnTick()
{
	if (!bStarted)
	{
		return;
	}

	FDiscoveryRequest* Message = FMessageEndpoint::MakeMessage<FDiscoveryRequest>();
	Message->HostName = HostName;

	MessageEndpoint->Publish(Message);
}

void FDiscoveryRequester::FImpl::HandleDiscoveryResponse(
	const FDiscoveryResponse& InResponse,
	const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& InContext
)
{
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

	FDiscoveredClient Client(InResponse.HostName, InResponse.IPAddress, InResponse.ExportPort, InContext->GetSender());
	Client.SetLastDiscoveryResponse(FPlatformTime::Seconds());

	KnownClients.Emplace(Client);

	Mutex.Unlock();

	UE_LOG(LogLiveLinkHubDiscovery, Display, TEXT("New client discovered %s with IP address %s and endpoint ID: %s"), *Client.GetHostName(), *Client.GetIPAddress(), *Client.GetMessageAddress().ToString());
	ClientDiscovered.Broadcast(Client);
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

} // namespace UE::CaptureManager
