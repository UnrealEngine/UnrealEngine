// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Discovery/DiscoveryMessenger.h"
#include "Control/ControlMessenger.h"

class FMetaHumanNetworkDiscovery: public TSharedFromThis<FMetaHumanNetworkDiscovery>
{
public:
	struct FDiscoveredServer
	{
		FString Id;
		FString Name;
		FString Ip;
		uint16 ControlPort;
	};

	enum DiscoveryEventType {
		CameOnline,
		Updated,
		GoingOffline
	};
	
	DECLARE_DELEGATE_TwoParams(FOnMetaHumanNetworkDiscoveryEvent, DiscoveryEventType EventType, FDiscoveredServer DiscoveryResult);

public:
	void Start();
	void Stop();

	void SendDiscoveryRequest();

	void SetNotificationHandler(FOnMetaHumanNetworkDiscoveryEvent InOnDiscoveryEventHandler);

	TArray<FDiscoveredServer> GetDiscoveredServers() const;

private:
	void OnNotify(TSharedPtr<FMetaHumanNetworkDiscovery> Discovery, FString InServerIp, UE::CaptureManager::FDiscoveryNotify InNotification);
	
	void OnResponse(TSharedPtr<FMetaHumanNetworkDiscovery> Discovery, FString InServerIp, UE::CaptureManager::FDiscoveryResponse InResponse);

	void AddDiscoveredServer(FString InServerId, FString InServerIp, uint16 InControlPort);
	void RemoveServer(FString InServerId);
	
	void GetServerName(const FString& InServerId, const FString& InServerIp, uint16 InControlPort);

private:
	UE::CaptureManager::FDiscoveryMessenger Discovery;

	mutable FCriticalSection Mutex;
	
	TMap<FString, FDiscoveredServer> DiscoveredServers;

	FOnMetaHumanNetworkDiscoveryEvent OnDiscoveryEventHandler;
};
