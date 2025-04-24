// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkFaceDiscovery.h"

#include "Control/ControlMessenger.h"

#define LOCTEXT_NAMESPACE "LiveLinkFaceDiscovery"


void FLiveLinkFaceDiscovery::Start()
{
	using namespace UE::CaptureManager;

	Discovery.SetResponseHandler(
		FDiscoveryMessenger::FOnResponseArrived::CreateLambda([WeakDiscovery(AsWeak())](FString InServerIp, UE::CaptureManager::FDiscoveryResponse InResponse)
			{
				if (TSharedPtr<FLiveLinkFaceDiscovery> SharedPtrDiscovery = WeakDiscovery.Pin())
				{
					SharedPtrDiscovery->OnResponse(SharedPtrDiscovery, InServerIp, InResponse);
				}

			}));
	Discovery.SetNotifyHandler(FDiscoveryMessenger::FOnNotifyArrived::CreateLambda([WeakDiscovery(AsWeak())](FString InServerIp, UE::CaptureManager::FDiscoveryNotify InNotification)
		{
			if (TSharedPtr<FLiveLinkFaceDiscovery> SharedPtrDiscovery = WeakDiscovery.Pin())
			{
				SharedPtrDiscovery->OnNotify(SharedPtrDiscovery, InServerIp, InNotification);
			}
		}));
	Discovery.Start();
}

void FLiveLinkFaceDiscovery::Stop()
{
	Discovery.SetResponseHandler(nullptr);
	Discovery.SetNotifyHandler(nullptr);
	Discovery.Stop();
}

void FLiveLinkFaceDiscovery::SendDiscoveryRequest()
{
	FScopeLock Lock(&Mutex);
	DiscoveredServers.Empty();
	Lock.Unlock();
	Discovery.SendMulticastRequest();
}

void FLiveLinkFaceDiscovery::SetNotificationHandler(FOnLiveLinkFaceDiscoveryEvent InOnDiscoveryEventHandler)
{
	OnDiscoveryEventHandler = MoveTemp(InOnDiscoveryEventHandler);
}

TArray<FLiveLinkFaceDiscovery::FDiscoveredServer> FLiveLinkFaceDiscovery::GetDiscoveredServers() const
{
	TArray<FDiscoveredServer> Servers;
	FScopeLock Lock(&Mutex);
	DiscoveredServers.GenerateValueArray(Servers);
	return Servers;
}

void FLiveLinkFaceDiscovery::OnNotify(TSharedPtr<FLiveLinkFaceDiscovery> ThisDiscovery, FString InServerIp, UE::CaptureManager::FDiscoveryNotify InNotification)
{
	using namespace UE::CaptureManager;

	FDiscoveryResponse::FServerId ServerIdBytes = InNotification.GetServerId();
	FString ServerId = FString::ConstructFromPtrSize((const UTF8CHAR*)ServerIdBytes.GetData(), ServerIdBytes.Num());

	if (InNotification.GetConnectionState() == FDiscoveryNotify::EConnectionState::Online)
	{
		uint16 ControlPort = InNotification.GetControlPort();
		AddDiscoveredServer(MoveTemp(ServerId), InServerIp, ControlPort);
	}
	else if (InNotification.GetConnectionState() == FDiscoveryNotify::EConnectionState::Offline)
	{
		RemoveServer(MoveTemp(ServerId));
	}
}

void FLiveLinkFaceDiscovery::OnResponse(TSharedPtr<FLiveLinkFaceDiscovery> ThisDiscovery, FString InServerIp, UE::CaptureManager::FDiscoveryResponse InResponse)
{
	using namespace UE::CaptureManager;

	FDiscoveryResponse::FServerId ServerIdBytes = InResponse.GetServerId();
	FString ServerId = FString::ConstructFromPtrSize((const UTF8CHAR*)ServerIdBytes.GetData(), ServerIdBytes.Num());
	uint16 ControlPort = InResponse.GetControlPort();

	AddDiscoveredServer(ServerId, InServerIp, ControlPort);
}

void FLiveLinkFaceDiscovery::AddDiscoveredServer(FString InServerId, FString InServerIp, uint16 InControlPort)
{
	GetServerName(InServerId, InServerIp, InControlPort);

	FDiscoveredServer DiscoveredServer{ InServerId, InServerIp, MoveTemp(InServerIp), InControlPort };
	{
		FScopeLock Lock(&Mutex);
		DiscoveredServers.Add(InServerId, DiscoveredServer);
	}

	OnDiscoveryEventHandler.ExecuteIfBound(DiscoveryEventType::CameOnline, MoveTemp(DiscoveredServer));
}

void FLiveLinkFaceDiscovery::RemoveServer(FString InServerId)
{
	FDiscoveredServer Server;

	FScopeLock Lock(&Mutex);
	bool IsFound = DiscoveredServers.RemoveAndCopyValue(InServerId, Server);
	Lock.Unlock();

	if (IsFound)
	{
		OnDiscoveryEventHandler.ExecuteIfBound(DiscoveryEventType::GoingOffline, MoveTemp(Server));
	}
}

void FLiveLinkFaceDiscovery::GetServerName(const FString& InServerId, const FString& InServerIp, uint16 InControlPort)
{
	using namespace UE::CaptureManager;

	TSharedPtr<FControlMessenger> ControlMessenger = MakeShared<UE::CaptureManager::FControlMessenger>();
	ControlMessenger->Start(InServerIp, InControlPort);

	ControlMessenger->SendAsyncRequest(FGetServerInformationRequest(),
		FControlMessenger::FOnControlResponse<FGetServerInformationRequest>::CreateLambda([WeakDiscovery(AsWeak()), InServerId, ControlMessenger](TProtocolResult<FGetServerInformationResponse> InResult)
			{
				if (InResult.IsValid())
				{
					if (TSharedPtr<FLiveLinkFaceDiscovery> SharedPtrDiscovery = WeakDiscovery.Pin())
					{
						FScopeLock Lock(&SharedPtrDiscovery->Mutex);
						FDiscoveredServer& ServerRef = SharedPtrDiscovery->DiscoveredServers[InServerId];
						ServerRef.Name = InResult.GetValue().GetName();
						FDiscoveredServer Server(ServerRef);
						Lock.Unlock();
						SharedPtrDiscovery->OnDiscoveryEventHandler.ExecuteIfBound(DiscoveryEventType::Updated, Server);
					}
				}

				 ControlMessenger->Stop();

				// Instantiate task on GameThread that will destroy `ControlMessenger` shared pointer.
				// We need this because thread that is executing this function is owned by `ControlMessenger`
				AsyncTask(ENamedThreads::GameThread, [MoveTemp(ControlMessenger)]()
					{
					// Do nothing, just let shared ptr of Discovery be destroyed
					});
			}));
}

#undef LOCTEXT_NAMESPACE
