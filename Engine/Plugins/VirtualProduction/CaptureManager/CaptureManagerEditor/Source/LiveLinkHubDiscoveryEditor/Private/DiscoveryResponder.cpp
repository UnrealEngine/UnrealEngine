// Copyright Epic Games, Inc. All Rights Reserved.

#include "DiscoveryResponder.h"

#include "LiveLinkHubExportServerModule.h"
#include "LiveLinkHubWorkerManagerModule.h"

#include "MessageEndpointBuilder.h"

#include "Misc/CoreDelegates.h"

#include "Network/NetworkMisc.h"

DEFINE_LOG_CATEGORY(LogLiveLinkHubDiscoveryEditor)

namespace UE::CaptureManager::Private
{
static FString GetExportServerErrorMessage(const FLiveLinkHubExportServer::EServerError InServerError)
{
	using EServerError = FLiveLinkHubExportServer::EServerError;

	switch (InServerError)
	{
	case EServerError::NotRunning:
		return TEXT("Server not running");

	case EServerError::InvalidIPAddress:
		return TEXT("Invalid IP address");

	case EServerError::InvalidPort:
		return TEXT("Invalid port");

	default:
		check(false);
		return TEXT("Unknown error");
	}
}
} // UE::CaptureManager::Private

namespace UE::CaptureManager
{

TValueOrError<FLiveLinkHubExportServer::FServerInfo, FLiveLinkHubExportServer::EServerError> FDiscoveryResponder::GetExportServerInfo()
{
	FLiveLinkHubExportServerModule& LiveLinkHubExportServerModule = FModuleManager::LoadModuleChecked<FLiveLinkHubExportServerModule>("LiveLinkHubExportServer");
	return LiveLinkHubExportServerModule.GetExportServerInfo();
}

TSharedRef<FLiveLinkHubWorkerManager> FDiscoveryResponder::GetWorkerManager()
{
	FLiveLinkHubWorkerManagerModule& LiveLinkHubWorkerManagerModule = FModuleManager::LoadModuleChecked<FLiveLinkHubWorkerManagerModule>("LiveLinkHubWorkerManager");
	return LiveLinkHubWorkerManagerModule.GetManager();
}


FDiscoveryResponder::FDiscoveryResponder()
	: Manager(GetWorkerManager())
	, bStarted(false)
{
	using FServerInfo = FLiveLinkHubExportServer::FServerInfo;
	using EServerError = FLiveLinkHubExportServer::EServerError;

	TOptional<FString> HostNameOpt = GetLocalIpAddress();

	if (HostNameOpt.IsSet())
	{
		HostName = MoveTemp(HostNameOpt.GetValue());
	}
	else
	{
		UE_LOG(
			LogLiveLinkHubDiscoveryEditor,
			Display,
			TEXT("Failed to determine the Host Name for the discovery responder, responding to the LLH discovery messages has been disabled")
		);
	}

	MessageEndpoint = FMessageEndpoint::Builder("DiscoveryResponder")
		.Handling<FDiscoveryRequest>(this, &FDiscoveryResponder::HandleDiscoveryRequest)
		.ReceivingOnAnyThread()
		;

	MessageEndpoint->Subscribe<FDiscoveryRequest>();

	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FDiscoveryResponder::StartDiscoveryResponder);
}

FDiscoveryResponder::~FDiscoveryResponder()
{
	MessageEndpoint->Unsubscribe();

	FMessageEndpoint::SafeRelease(MessageEndpoint);
}

void FDiscoveryResponder::HandleDiscoveryRequest(
	const FDiscoveryRequest& InRequest,
	const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& InContext
)
{
	if (!bStarted)
	{
		return;
	}

	if (InRequest.MessageVersion != 1)
	{
		return;
	}

	using FServerInfo = FLiveLinkHubExportServer::FServerInfo;
	using EServerError = FLiveLinkHubExportServer::EServerError;

	TValueOrError<FServerInfo, EServerError> Info = GetExportServerInfo();
	if (Info.HasError())
	{
		return;
	}

	if (HostName.IsEmpty())
	{
		TOptional<FString> HostNameOpt = GetLocalIpAddress();

		if (!HostNameOpt.IsSet())
		{
			return;
		}

		HostName = MoveTemp(HostNameOpt.GetValue());
	}
	
	FDiscoveryResponse* Response = FMessageEndpoint::MakeMessage<FDiscoveryResponse>();
	Response->ExportPort = Info.GetValue().Port;
	Response->IPAddress = Info.GetValue().IPAddress;
	Response->HostName = HostName;

	Manager->SendDiscoveryResponse(Response, InContext->GetSender());

	UE_LOG(LogLiveLinkHubDiscoveryEditor, Verbose, TEXT("Discovery request from %s with endpoint ID: %s"), *InRequest.HostName, *InContext->GetSender().ToString());
}

void FDiscoveryResponder::StartDiscoveryResponder()
{
	bStarted = true;
}

} // namespace UE::CaptureManager
