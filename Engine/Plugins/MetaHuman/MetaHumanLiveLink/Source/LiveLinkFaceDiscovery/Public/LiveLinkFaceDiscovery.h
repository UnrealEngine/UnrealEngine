// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Discovery/DiscoveryMessenger.h"

class LIVELINKFACEDISCOVERY_API FLiveLinkFaceDiscovery
{
public:
	struct FServer
	{
		FGuid Id;
		FString Name;
		FString Address;
		uint16 ControlPort;

		FServer(FGuid InId, FString InName, FString InAddress, uint16 InControlPort)
			: Id(InId)
			, Name(MoveTemp(InName))
			, Address(MoveTemp(InAddress))
			, ControlPort(InControlPort)
			{
			}

		bool operator==(const FServer& InOther) const
		{
			return Id == InOther.Id;
		}
		
		friend uint32 GetTypeHash(const FServer& Server)
		{
			return GetTypeHash(Server.Id);
		}
	};
	
	~FLiveLinkFaceDiscovery();

	void Start();
	void Stop();

	DECLARE_DELEGATE_OneParam(FOnServersUpdated, const TSet<FServer>& Servers);
	FOnServersUpdated OnServersUpdated;

private:
	TUniquePtr<UE::CaptureManager::FDiscoveryMessenger> DiscoveryMessenger;
	TSet<FServer> Servers;
	
	static uint32 Pack(const uint8 InA, const uint8 InB, const uint8 InC, const uint8 InD);
	FServer CreateServer(const FString& InServerAddress, const TStaticArray<uint8, 16>& InServerId, const FString& InServerName, const uint16 InControlPort);
	void UpdateDelegate();
};