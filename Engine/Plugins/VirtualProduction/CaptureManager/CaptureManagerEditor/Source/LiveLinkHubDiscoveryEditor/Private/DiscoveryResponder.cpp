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

TSharedRef<FLiveLinkHubExportServer> FDiscoveryResponder::GetExportServer()
{
	FLiveLinkHubExportServerModule& LiveLinkHubExportServerModule = FModuleManager::LoadModuleChecked<FLiveLinkHubExportServerModule>("LiveLinkHubExportServer");
	return LiveLinkHubExportServerModule.GetExportServer();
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

	if (!HostNameOpt.IsSet())
	{
		UE_LOG(
			LogLiveLinkHubDiscoveryEditor,
			Warning,
			TEXT("Failed to determine the Host Name for the discovery responder, capture source discovery has been disabled")
		)
			return;
	}

	TSharedRef<FLiveLinkHubExportServer> ExportServer = GetExportServer();
	TValueOrError<FServerInfo, EServerError> ServerInfo = ExportServer->GetServerInfo();

	if (ServerInfo.HasValue())
	{
		ExportIpAddress = ServerInfo.GetValue().IPAddress;
		ExportPort = ServerInfo.GetValue().Port;
	}
	else
	{
		UE_LOG(
			LogLiveLinkHubDiscoveryEditor,
			Warning,
			TEXT("Failed to get export server information: %s"),
			*Private::GetExportServerErrorMessage(ServerInfo.GetError())
		);
	}

	MessageEndpoint = FMessageEndpoint::Builder("DiscoveryResponder")
		.Handling<FDiscoveryRequest>(this, &FDiscoveryResponder::HandleDiscoveryRequest)
		.ReceivingOnAnyThread()
		;

	HostName = MoveTemp(HostNameOpt.GetValue());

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

	FDiscoveryResponse* Response = FMessageEndpoint::MakeMessage<FDiscoveryResponse>();
	Response->ExportPort = ExportPort;
	Response->IPAddress = ExportIpAddress;
	Response->HostName = HostName;

	Manager->SendDiscoveryResponse(Response, InContext->GetSender());

	UE_LOG(LogLiveLinkHubDiscoveryEditor, Verbose, TEXT("Discovery request from %s with endpoint ID: %s"), *InRequest.HostName, *InContext->GetSender().ToString());
}

void FDiscoveryResponder::StartDiscoveryResponder()
{
	bStarted = true;
}

} // namespace UE::CaptureManager
