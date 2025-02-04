// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MessageEndpoint.h"

DECLARE_LOG_CATEGORY_EXTERN(LogLiveLinkHubDiscovery, Log, All)

namespace UE::CaptureManager
{

class LIVELINKHUBDISCOVERY_API FDiscoveredClient
{
public:

	FDiscoveredClient(FString InHostName, 
					  FString InIPAddress, 
					  uint16 InPort, 
					  FMessageAddress InMessageAddress);

	FDiscoveredClient(const FDiscoveredClient& InOther);
	FDiscoveredClient(FDiscoveredClient&& InOther);

	bool IsActive() const;

	FString GetHostName() const;
	FString GetIPAddress() const;
	uint16 GetExportPort() const;
	FMessageAddress GetMessageAddress() const;

	void SetLastDiscoveryResponse(double InLastDiscoveryResponse);

	friend bool operator==(const FDiscoveredClient& InLeft, const FDiscoveredClient& InRight);

private:

	static constexpr double InactiveTimeout = 5.0f;

	FString HostName;
	FString IPAddress;
	uint16 ExportPort;

	FMessageAddress MessageAddress;

	std::atomic<double> LastDiscoveryResponse = 0.0f;
};

class LIVELINKHUBDISCOVERY_API FDiscoveryRequester
{
public:
	DECLARE_TS_MULTICAST_DELEGATE_OneParam(FClientDiscovered, const FDiscoveredClient& InClient);

	FDiscoveryRequester();
	~FDiscoveryRequester();

	TArray<FDiscoveredClient> GetDiscoveredClients() const;

	FDelegateHandle AddClientDiscoveredListener(FClientDiscovered::FDelegate InListener);
	void RemoveClientDiscoveredListener(FDelegateHandle InListenerHandle);

private:

	struct FImpl;
	TUniquePtr<FImpl> ImplPtr;
};

} // namespace UE::CaptureManager
