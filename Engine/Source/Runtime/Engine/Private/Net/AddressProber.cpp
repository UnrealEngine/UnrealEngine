// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/AddressProber.h"
#include "Algo/Transform.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "EngineLogs.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Icmp.h"
#include "IPAddress.h"
#include "Math/UnrealMathUtility.h"
#include "Net/AddressSelection.h"
#include "SocketSubsystem.h"
#include "Templates/SharedPointer.h"

static int32 GAddressProbeRounds = 3;
static FAutoConsoleVariableRef CVarAddressProbeRounds(
	TEXT("net.AddressProbe.Rounds"),
	GAddressProbeRounds,
	TEXT("Echo probes sent to each server address before connecting; the prober keeps the lowest reply, which trims the wait a server that cannot "
		"report its own delay adds. 0 sends none. Clamped to [0, 10]."));

static float GAddressProbeRoundSpacingSeconds = 0.050f;
static FAutoConsoleVariableRef CVarAddressProbeRoundSpacing(
	TEXT("net.AddressProbe.RoundSpacing"),
	GAddressProbeRoundSpacingSeconds,
	TEXT("Seconds between probe rounds, so the rounds land in different server ticks, at most 5."));

static float GAddressProbeTimeoutSeconds = 0.3f;
static FAutoConsoleVariableRef CVarAddressProbeTimeout(
	TEXT("net.AddressProbe.Timeout"),
	GAddressProbeTimeoutSeconds,
	TEXT("Seconds a probe waits for its reply, at most 10; a slower path would not be chosen anyway."));

namespace UE::Net::AddressSelection
{
	FProbeConfig FProbeConfig::FromConsoleVariables()
	{
		FProbeConfig Config;
		Config.Rounds = GAddressProbeRounds;
		Config.RoundSpacingSeconds = GAddressProbeRoundSpacingSeconds;
		Config.TimeoutSeconds = GAddressProbeTimeoutSeconds;
		return Config;
	}

	void FProbeConfig::Sanitize()
	{
		Rounds = FMath::Clamp(Rounds, 0, 10);
		RoundSpacingSeconds = FMath::Clamp(RoundSpacingSeconds, 0.0, 5.0);
		TimeoutSeconds = FMath::Clamp(TimeoutSeconds, 0.0, 10.0);
	}

	namespace
	{
		// Lives until its last round has reported; the ticker and transport callbacks hold it.
		class FAddressProber : public TSharedFromThis<FAddressProber>
		{
		public:
			FAddressProber(TArray<FHostPort> InTargets, Private::FEchoTransport InTransport, const FProbeConfig& InConfig,
				FProbeComplete InOnComplete, FAddressRttTable& InTable)
				: Targets(MoveTemp(InTargets))
				, Transport(MoveTemp(InTransport))
				, Config(InConfig)
				, OnComplete(MoveTemp(InOnComplete))
				, Table(InTable)
			{
				Config.Sanitize();
			}

			void Start()
			{
				// The first round goes now: a connection may start before the next tick, and a long frame would hold the probes back. The rest are
				// scheduled up front, so a round that is slow to report does not delay the next and the rounds stay spaced as configured.
				SendRound();
				for (int32 Round = 1; Round < Config.Rounds; ++Round)
				{
					TSharedRef<FAddressProber> Self = AsShared();
					FTSTicker::GetCoreTicker().AddTicker(TEXT("AddressProber"), static_cast<float>(Round * Config.RoundSpacingSeconds),
						[Self](float) { Self->SendRound(); return false; });
				}
			}

		private:
			void SendRound()
			{
				TSharedRef<FAddressProber> Self = AsShared();
				// The round's send time dates its replies: one measured before a network change (the table's flush) is not pushed.
				const double SentAt = FPlatformTime::Seconds();
				Transport(Targets, Config.TimeoutSeconds,
					[Self, SentAt](const Private::FProbeReply& Reply) { Self->OnReply(Reply, SentAt); },
					[Self]() { Self->OnRoundComplete(); });
			}

			// Straight into the table: a connection starting before the round is over sees every address that has answered so far.
			void OnReply(const Private::FProbeReply& Reply, const double SentAt)
			{
				// The transport's contract; the table is thread-safe but the tallies here are not.
				check(IsInGameThread());
				ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
				if (Reply.ResolvedAddress.IsEmpty() || SocketSubsystem == nullptr)
				{
					return;
				}
				// The target as sent keeps a zone the resolved text lost; otherwise the resolved address says it all (a hostname target does not
				// parse).
				TSharedPtr<FInternetAddr> Address = Reply.Target.Contains(TEXT("%")) ? SocketSubsystem->GetAddressFromString(Reply.Target) : nullptr;
				if (!Address.IsValid() || !Address->IsValid())
				{
					Address = SocketSubsystem->GetAddressFromString(Reply.ResolvedAddress);
				}
				if (!Address.IsValid() || !Address->IsValid())
				{
					return;
				}
				const FString Key = Address->ToStringWithZone();
				Addresses.Add(Key);
				if (!Reply.RttSeconds.IsSet())
				{
					return;
				}
				const double Rtt = Reply.RttSeconds.GetValue();
				Table.PushMinRtt(*Address, Rtt, SentAt, FPlatformTime::Seconds());
				Answered.Add(Key);
				TOptional<double>& FamilyMin = FamilyOf(*Address) == EAddressFamily::IPv6 ? Outcome.MinRttIPv6Seconds : Outcome.MinRttIPv4Seconds;
				FamilyMin = FMath::Min(FamilyMin.Get(Rtt), Rtt);
			}

			void OnRoundComplete()
			{
				check(IsInGameThread());
				if (++RoundsComplete == Config.Rounds)
				{
					Outcome.NumAddresses = Addresses.Num();
					Outcome.NumAnswered = Answered.Num();
					if (OnComplete)
					{
						OnComplete(Outcome);
					}
				}
			}

			TArray<FHostPort> Targets;
			Private::FEchoTransport Transport;
			FProbeConfig Config;
			FProbeComplete OnComplete;
			FAddressRttTable& Table;
			TSet<FString> Addresses;
			TSet<FString> Answered;
			FProbeOutcome Outcome;
			int32 RoundsComplete = 0;
		};
	}

	void ProbeAddresses(TArray<FHostPort> Targets, const FProbeConfig& Config, FProbeComplete OnComplete)
	{
		using namespace Private;
		// The QoS UDP ping datagram, which the game server echoes (Net/EchoResponder.h); each target is reported as it answers.
		FEchoTransport UdpEcho = [](const TArray<FHostPort>& InTargets, const double TimeoutSeconds, FProbeReplyCallback OnReply, FProbeRoundComplete OnRoundComplete)
		{
			TArray<FIcmpTarget> IcmpTargets;
			Algo::Transform(InTargets, IcmpTargets, [](const FHostPort& Target) { return FIcmpTarget(Target.Host, Target.Port); });
			FUDPPing::UDPEchoMany(IcmpTargets, static_cast<float>(TimeoutSeconds),
				FIcmpEchoManyResultDelegate::CreateLambda([OnReply = MoveTemp(OnReply)](FIcmpEchoManyResult EchoResult)
				{
					FProbeReply Reply;
					Reply.Target = EchoResult.Target.Address;
					Reply.ResolvedAddress = EchoResult.EchoResult.ResolvedAddress;
					if (EchoResult.EchoResult.Status == EIcmpResponseStatus::Success)
					{
						Reply.RttSeconds = EchoResult.EchoResult.Time;
					}
					OnReply(Reply);
				}),
				FIcmpEchoManyCompleteDelegate::CreateLambda([OnRoundComplete = MoveTemp(OnRoundComplete)](FIcmpEchoManyCompleteResult) { OnRoundComplete(); }));
		};
		Private::ProbeAddresses(MoveTemp(Targets), MoveTemp(UdpEcho), Config, MoveTemp(OnComplete));
	}

	void ProbeAddresses(const FString& ConnectString, FProbeComplete OnComplete)
	{
		// With a scheme, FURL reads "host:port" as a host rather than as a protocol.
		const FString URLText = ConnectString.Contains(TEXT("://")) ? ConnectString : TEXT("unreal://") + ConnectString;
		TArray<FHostPort> Targets = FURL(nullptr, *URLText, TRAVEL_Absolute).GetHostEntries();
		// Fewer than two entries leave nothing to measure.
		if (Targets.Num() < 2)
		{
			return;
		}
		UE_LOGF(LogNet, Log, "AddressProbe: probing %d addresses before connecting", Targets.Num());
		ProbeAddresses(MoveTemp(Targets), FProbeConfig::FromConsoleVariables(), [OnComplete = MoveTemp(OnComplete)](const FProbeOutcome& Outcome)
		{
			auto Ms = [](const TOptional<double>& Seconds) { return Seconds.IsSet() ? FString::Printf(TEXT("%.1f ms"), Seconds.GetValue() * 1000.0) : FString(TEXT("n/a")); };
			UE_LOGF(LogNet, Log, "AddressProbe: %d address(es) probed, %d answered; lowest IPv6 %ls, IPv4 %ls",
				Outcome.NumAddresses, Outcome.NumAnswered, *Ms(Outcome.MinRttIPv6Seconds), *Ms(Outcome.MinRttIPv4Seconds));
			if (OnComplete)
			{
				OnComplete(Outcome);
			}
		});
	}

	void Private::ProbeAddresses(TArray<FHostPort> Targets, FEchoTransport Transport, const FProbeConfig& Config, FProbeComplete OnComplete, FAddressRttTable* Table)
	{
		check(IsInGameThread());
		// Probing IPv6 literals while IPv6 is off (net.DisableIPv6=1) would measure addresses the connection has no socket for.
		if (!ISocketSubsystem::IsIPv6Enabled())
		{
			Targets.RemoveAll([](const FHostPort& Target) { return Target.Host.Contains(TEXT(":")); });
		}
		// A LAN server's link-local address is one target per interface this host has a link-local address on, each sent with its zone.
		if (ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			ExpandLinkLocalScopes(*SocketSubsystem, Targets);
		}
		// Probe at most MaxHostListEntries addresses, as a race does.
		if (Targets.Num() > MaxHostListEntries)
		{
			Targets.RemoveAt(MaxHostListEntries, Targets.Num() - MaxHostListEntries);
		}

		// No rounds is the client-side off switch.
		if (Targets.IsEmpty() || !Transport || Config.Rounds <= 0)
		{
			if (OnComplete)
			{
				OnComplete(FProbeOutcome());
			}
			return;
		}
		MakeShared<FAddressProber>(MoveTemp(Targets), MoveTemp(Transport), Config, MoveTemp(OnComplete), Table ? *Table : FAddressRttTable::Get())->Start();
	}
}
