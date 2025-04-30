// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkFaceDiscovery.h"

#include "Async/Async.h"

using namespace UE::CaptureManager;

FLiveLinkFaceDiscovery::~FLiveLinkFaceDiscovery()
{
	Stop();
}

void FLiveLinkFaceDiscovery::Start()
{
	if (DiscoveryMessenger.IsValid())
	{
		return;
	}
	
	DiscoveryMessenger = MakeUnique<FDiscoveryMessenger>();
	FDiscoveryMessenger::FOnResponseArrived OnResponseArrived = FDiscoveryMessenger::FOnResponseArrived::CreateLambda([this](const FString& InServerAddress, const FDiscoveryResponse& InResponse)
	{
		const FServer Server = CreateServer(InServerAddress, InResponse.GetServerId(), InResponse.GetServerName(), InResponse.GetControlPort());
		Servers.Add(Server);
		UpdateDelegate();
	});
	DiscoveryMessenger->SetResponseHandler(MoveTemp(OnResponseArrived));
	
	FDiscoveryMessenger::FOnNotifyArrived OnNotifyArrived = FDiscoveryMessenger::FOnNotifyArrived::CreateLambda([this](const FString& InServerAddress, const FDiscoveryNotify& InNotification)
	{
		const FServer Server = CreateServer(InServerAddress, InNotification.GetServerId(), InNotification.GetServerName(), InNotification.GetControlPort());
		
		if (InNotification.GetConnectionState() == FDiscoveryNotify::EConnectionState::Online)
		{
			// A new server came online whilst discovery was running
			Servers.Add(Server);
		}
		else if (InNotification.GetConnectionState() == FDiscoveryNotify::EConnectionState::Offline)
		{
			// A server went offline, remove it from our set.
			Servers.Remove(Server);
		}
		UpdateDelegate();
	});
	DiscoveryMessenger->SetNotifyHandler(MoveTemp(OnNotifyArrived));
	
	DiscoveryMessenger->Start();
	DiscoveryMessenger->SendMulticastRequest();
}

void FLiveLinkFaceDiscovery::Stop()
{
	if (DiscoveryMessenger.IsValid())
	{
		DiscoveryMessenger->SetResponseHandler(nullptr);
		DiscoveryMessenger->SetNotifyHandler(nullptr);
		DiscoveryMessenger->Stop();
		DiscoveryMessenger.Reset();
		Servers.Reset();
	}
}

uint32 FLiveLinkFaceDiscovery::Pack(const uint8 InA, const uint8 InB, const uint8 InC, const uint8 InD)
{
	return InA << 24 | InB << 16 | InC << 8 | InD;
}

FLiveLinkFaceDiscovery::FServer FLiveLinkFaceDiscovery::CreateServer(const FString& InServerAddress, const TStaticArray<uint8, 16>& InServerId, const FString& InServerName, const uint16 InControlPort)
{
	uint32 A = Pack(InServerId[0], InServerId[1], InServerId[2], InServerId[3]);
	uint32 B = Pack(InServerId[4], InServerId[5], InServerId[6], InServerId[7]);
	uint32 C = Pack(InServerId[8], InServerId[9], InServerId[10], InServerId[11]);
	uint32 D = Pack(InServerId[12], InServerId[13], InServerId[14], InServerId[15]);
	FGuid ServerGuid(A, B, C, D);
	return FServer(ServerGuid, InServerName, InServerAddress, InControlPort);
}

void FLiveLinkFaceDiscovery::UpdateDelegate()
{
	TSet<FServer> ServersCopy = Servers;
	AsyncTask(ENamedThreads::GameThread, [this, ServersCopy]
	{
		OnServersUpdated.ExecuteIfBound(ServersCopy);
	});
}
