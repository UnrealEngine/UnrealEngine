// Copyright Epic Games, Inc. All Rights Reserved.

#include "ULiveLinkHubImportClient.h"

#include "LiveLinkHubDiscoveryModule.h"
#include "CaptureCommunicationManagerModule.h"

#include "Network/NetworkMisc.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubScriptedIngest"

static const FText TimedOutWaitingForClientText = LOCTEXT("TimedOutWaitingForClient", "Timed out waiting for client");
static const FText FailedToDetermineLocalIpAddressText = LOCTEXT("FailedToDetermineLocalIpAddress", "Failed to determine local IP address");

struct ULiveLinkHubImportClient::FImpl
{
	static TSharedRef<UE::CaptureManager::FDiscoveryRequester> GetDiscoveryRequester();
	static TSharedRef<FCommunicationManager> GetCommunicationManager();

	FImpl();

	FLiveLinkHubScriptStatus Start(int32 InTimeoutSeconds);
	FLiveLinkHubScriptStatus Stop();

	TValueOrError<UE::CaptureManager::FDiscoveredClient, FText> WaitForLocalClientDiscovery(double InTimeoutSeconds);
	bool ConnectToClient(const UE::CaptureManager::FDiscoveredClient& InClient, double InTimeoutSeconds);
	TOptional<UE::CaptureManager::FDiscoveredClient> FindExistingClientByIpAddress(const FString& InIpAddress);

	TSharedRef<FCommunicationManager> CommunicationManager;
};

TSharedRef<UE::CaptureManager::FDiscoveryRequester> ULiveLinkHubImportClient::FImpl::GetDiscoveryRequester()
{
	FLiveLinkHubDiscovery& LiveLinkHubDiscovery =
		FModuleManager::LoadModuleChecked<FLiveLinkHubDiscovery>("LiveLinkHubDiscovery");

	return LiveLinkHubDiscovery.GetDiscoveryRequster();
}

TSharedRef<FCommunicationManager> ULiveLinkHubImportClient::FImpl::GetCommunicationManager()
{
	FCaptureCommunicationManagerModule& CaptureCommunicationManagerModule =
		FModuleManager::LoadModuleChecked<FCaptureCommunicationManagerModule>("CaptureCommunicationManager");

	return CaptureCommunicationManagerModule.GetManager();
}

ULiveLinkHubImportClient::FImpl::FImpl() :
	CommunicationManager(GetCommunicationManager())
{
}

FLiveLinkHubScriptStatus ULiveLinkHubImportClient::FImpl::Start(const int32 InTimeoutSeconds)
{
	using namespace UE::CaptureManager;

	if (CommunicationManager->IsConnected())
	{
		return FLiveLinkHubScriptStatus::Success();
	}

	const double ExpiresAt = FPlatformTime::Seconds() + InTimeoutSeconds;

	TValueOrError<FDiscoveredClient, FText> LocalClient = WaitForLocalClientDiscovery(InTimeoutSeconds);

	if (LocalClient.HasError())
	{
		return FLiveLinkHubScriptStatus::Error(LocalClient.StealError());
	}

	const double ConnectionTimeout = ExpiresAt - FPlatformTime::Seconds();

	if (ConnectionTimeout <= 0.0)
	{
		return FLiveLinkHubScriptStatus::Error(TimedOutWaitingForClientText);
	}

	const bool bIsConnected = ConnectToClient(LocalClient.GetValue(), ConnectionTimeout);

	if (bIsConnected)
	{
		return FLiveLinkHubScriptStatus::Success();
	}

	return FLiveLinkHubScriptStatus::Error(TimedOutWaitingForClientText);
}

FLiveLinkHubScriptStatus ULiveLinkHubImportClient::FImpl::Stop()
{
	return FLiveLinkHubScriptStatus::Success();
}

TValueOrError<UE::CaptureManager::FDiscoveredClient, FText> ULiveLinkHubImportClient::FImpl::WaitForLocalClientDiscovery(
	const double InTimeoutSeconds
)
{
	using namespace UE::CaptureManager;

	TOptional<FString> LocalIpAddress = GetLocalIpAddress();
	check(LocalIpAddress);

	if (!LocalIpAddress)
	{
		return MakeError(FailedToDetermineLocalIpAddressText);
	}

	FEventRef LocalClientDiscoveredEvent;
	TOptional<FDiscoveredClient> LocalClient;

	// Register a discovery listener BEFORE we query the already discovered clients - as it may fire while we are 
	// processing that information.
	FDelegateHandle ClientDiscoveredListener = GetDiscoveryRequester()->AddClientDiscoveredListener(
		FDiscoveryRequester::FClientDiscovered::FDelegate::CreateLambda(
			[&LocalClientDiscoveredEvent, &LocalIpAddress, &LocalClient](const FDiscoveredClient& Client)
			{
				if (Client.GetIPAddress() == *LocalIpAddress)
				{
					LocalClient = Client;
					LocalClientDiscoveredEvent->Trigger();
				}
			}
		)
	);

	ON_SCOPE_EXIT
	{
		GetDiscoveryRequester()->RemoveClientDiscoveredListener(ClientDiscoveredListener);
	};

	TOptional<FDiscoveredClient> ExistingLocalClient = FindExistingClientByIpAddress(*LocalIpAddress);

	if (ExistingLocalClient)
	{
		return MakeValue(*ExistingLocalClient);
	}

	// Local client has not been discovered yet, so wait for it
	LocalClientDiscoveredEvent->Wait(FTimespan::FromSeconds(InTimeoutSeconds));

	if (LocalClient)
	{
		return MakeValue(*LocalClient);
	}

	return MakeError(TimedOutWaitingForClientText);
}

bool ULiveLinkHubImportClient::FImpl::ConnectToClient(
	const UE::CaptureManager::FDiscoveredClient& InClient,
	const double InTimeoutSeconds
)
{
	FEventRef ClientConnectedEvent;

	FDelegateHandle ClientConnectedDelegateHandle = CommunicationManager->AddConnectionStateListener(
		FCommunicationManager::FConnectionStateChanged::FDelegate::CreateLambda(
			[&ClientConnectedEvent](FMessageAddress MessageAddress, bool bIsConnected)
			{
				if (bIsConnected)
				{
					ClientConnectedEvent->Trigger();
				}
			}
		)
	);

	CommunicationManager->Connect(InClient.GetMessageAddress(), InClient.GetIPAddress(), InClient.GetExportPort());

	ON_SCOPE_EXIT
	{
		CommunicationManager->RemoveConnectionStateListener(ClientConnectedDelegateHandle);
	};

	return ClientConnectedEvent->Wait(FTimespan::FromSeconds(InTimeoutSeconds));
}

TOptional<UE::CaptureManager::FDiscoveredClient> ULiveLinkHubImportClient::FImpl::FindExistingClientByIpAddress(
	const FString& InIpAddress
)
{
	using namespace UE::CaptureManager;

	TArray<FDiscoveredClient> DiscoveredClients = GetDiscoveryRequester()->GetDiscoveredClients();

	FDiscoveredClient* ClientPtr = DiscoveredClients.FindByPredicate(
		[&InIpAddress](const FDiscoveredClient& InClient)
		{
			return InClient.GetIPAddress() == InIpAddress;
		}
	);

	if (ClientPtr)
	{
		FDiscoveredClient Client = MoveTemp(*ClientPtr);
		return Client;
	}

	return {};
}

ULiveLinkHubImportClient::ULiveLinkHubImportClient() :
	ImplPtr(MakePimpl<FImpl>())
{
}

ULiveLinkHubImportClient::~ULiveLinkHubImportClient() = default;

FLiveLinkHubScriptStatus ULiveLinkHubImportClient::Start(const int32 InTimeoutSeconds)
{
	return ImplPtr->Start(InTimeoutSeconds);
}

FLiveLinkHubScriptStatus ULiveLinkHubImportClient::Stop()
{
	return ImplPtr->Stop();
}

#undef LOCTEXT_NAMESPACE
