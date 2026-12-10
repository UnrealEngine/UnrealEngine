// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HostPort.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

/**
 * Client-side probing of a server's addresses before connecting: one echo to every address per round, a few rounds apart, the lowest reply time
 * per address pushed into FAddressRttTable so the connection that follows picks by measured round-trip time. The echo is the QoS UDP ping
 * datagram (FUDPPing::UDPEchoMany), which the game server answers (Net/EchoResponder.h); nothing probes unless a caller asks.
 */
namespace UE::Net::AddressSelection
{
	class FAddressRttTable;

	struct FProbeConfig
	{
		// 0 probes nothing and completes at once.
		int32 Rounds = 3;
		double RoundSpacingSeconds = 0.050;
		// A reply slower than this is not a path worth choosing, and the wait bounds how long a dead address holds up a round's completion.
		double TimeoutSeconds = 0.300;

		// net.AddressProbe.Rounds, .RoundSpacing, .Timeout.
		[[nodiscard]] ENGINE_API static FProbeConfig FromConsoleVariables();
		// Clamps the fields to their supported ranges; ProbeAddresses clamps its own copy.
		ENGINE_API void Sanitize();
	};

	struct FProbeOutcome
	{
		// Distinct addresses the targets were sent to (a link-local address once per interface), and how many of them answered at least once.
		int32 NumAddresses = 0;
		int32 NumAnswered = 0;
		TOptional<double> MinRttIPv6Seconds;
		TOptional<double> MinRttIPv4Seconds;
	};

	using FProbeComplete = TFunction<void(const FProbeOutcome&)>;

	/**
	 * Probes the targets for Config.Rounds rounds, pushing each reply into the table as it arrives, and calls OnComplete once the last round has
	 * reported. An unscoped link-local IPv6 target becomes one target per local link-local interface, as the race's candidates do. Game thread;
	 * nothing waits on it, a connection that starts earlier races instead. Replies go to FAddressRttTable::Get(), which the races read.
	 */
	ENGINE_API void ProbeAddresses(TArray<FHostPort> Targets, const FProbeConfig& Config, FProbeComplete OnComplete = nullptr);
	/**
	 * The same for a connect string ("host:port,[v6]:port", with or without a scheme), configured by the net.AddressProbe cvars, logging the
	 * outcome. Skips a list of fewer than two entries without calling OnComplete.
	 */
	ENGINE_API void ProbeAddresses(const FString& ConnectString, FProbeComplete OnComplete = nullptr);

	namespace Private
	{
		// One target's result. Target is the host text the target was sent to (it may carry a zone, which the resolved text does not);
		// ResolvedAddress is empty when the target could not be resolved; RttSeconds unset when it did not answer.
		struct FProbeReply
		{
			FString Target;
			FString ResolvedAddress;
			TOptional<double> RttSeconds;
		};

		using FProbeReplyCallback = TFunction<void(const FProbeReply&)>;
		using FProbeRoundComplete = TFunction<void()>;
		/**
		 * Sends one echo to each target. Calls OnReply, on the game thread, for each target as its reply arrives or its wait ends, so an address
		 * that answers is in the table before a dead one has timed out; then OnComplete once every target has reported or TimeoutSeconds has passed.
		 */
		using FEchoTransport = TFunction<void(const TArray<FHostPort>& Targets, double TimeoutSeconds, FProbeReplyCallback OnReply, FProbeRoundComplete OnComplete)>;

		// ProbeAddresses with the echo replaced, and a table of the test's own.
		ENGINE_API void ProbeAddresses(TArray<FHostPort> Targets, FEchoTransport Transport, const FProbeConfig& Config, FProbeComplete OnComplete = nullptr,
			FAddressRttTable* Table = nullptr);
	}
}
