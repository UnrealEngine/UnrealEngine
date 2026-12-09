// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "MessageEndpoint.h"
#include "PlayerInputDebuggerMessages.h"

/**
 * Tool-side discovery of Player Input Debugger capture services: periodically
 * publishes pings and collects the pongs from every reachable instance —
 * including the local process, which answers in-process without any network
 * transport.
 */
class FInputDebugInstanceDiscovery : public TSharedFromThis<FInputDebugInstanceDiscovery>
{
public:
	struct FInstanceEntry
	{
		FPlayerInputDebuggerServicePong Info;
		FMessageAddress ServiceAddress;
		double LastPongTime = 0.0;

		bool IsThisProcess() const;
	};

	~FInputDebugInstanceDiscovery();

	/** Creates the endpoint and starts pinging. Game thread only. */
	void Initialize();
	void Shutdown();

	void RefreshNow();

	const TArray<FInstanceEntry>& GetInstances() const { return Instances; }
	FSimpleMulticastDelegate& OnInstancesChanged() { return InstancesChangedEvent; }

	/**
	 * Registers a unicast UDP endpoint ("ip:port") with the messaging transport
	 * so devices that multicast discovery cannot reach (devkits on another
	 * subnet) become pingable. Returns false when no transport is available.
	 *
	 * Blocking: a host name (not a literal IP) is resolved synchronously via
	 * getaddrinfo, which can stall for seconds. Call AddStaticEndpointAsync from
	 * the UI so the game thread never waits on it.
	 */
	static bool AddStaticEndpoint(const FString& Endpoint);

	/**
	 * AddStaticEndpoint off the game thread, then re-ping on the game thread so
	 * the new endpoint is queried promptly. Game thread only.
	 */
	void AddStaticEndpointAsync(const FString& EndpointString);

private:
	void HandlePong(const FPlayerInputDebuggerServicePong& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	bool Tick(float DeltaTime);

	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> Endpoint;
	FTSTicker::FDelegateHandle TickerHandle;
	TArray<FInstanceEntry> Instances;
	FSimpleMulticastDelegate InstancesChangedEvent;

	static constexpr double PingIntervalSeconds = 2.0;
	/** Instances silent for this long are dropped from the list. */
	static constexpr double InstanceExpirySeconds = 10.0;
};
