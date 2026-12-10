// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Net/AddressProber.h"
#include "Net/AddressSelection.h"
#include "TestAddr.h"
#include <catch2/catch_test_macros.hpp>

using namespace UE::Net::AddressSelection;
using namespace UE::Net::AddressSelection::Private;
using UE::Net::FHostPort;

namespace
{
	// Records each round's targets and holds its callbacks until the test answers it.
	struct FFakeTransport
	{
		struct FRound
		{
			TArray<FHostPort> Targets;
			FProbeReplyCallback OnReply;
			FProbeRoundComplete OnComplete;
		};
		TArray<FRound> Rounds;

		// Rounds still scheduled on the core ticker fire into this object; a test that fails early must not leave them to fire into the next.
		~FFakeTransport()
		{
			// Drains the rounds this fake scheduled; every other delegate on the core ticker fires too.
			FTSTicker::GetCoreTicker().Tick(60.0f);
		}

		FEchoTransport Make()
		{
			return [this](const TArray<FHostPort>& Targets, double, FProbeReplyCallback OnReply, FProbeRoundComplete OnComplete)
			{
				Rounds.Add(FRound{ Targets, MoveTemp(OnReply), MoveTemp(OnComplete) });
			};
		}

		// Delivers the replies one by one, then the round's completion.
		void Answer(const int32 Round, const TArray<FProbeReply>& Replies)
		{
			for (const FProbeReply& Reply : Replies)
			{
				Rounds[Round].OnReply(Reply);
			}
			Rounds[Round].OnComplete();
		}
	};

	// Replies as a transport that knows no zones would send them: the target text and the resolved text are the same.
	FProbeReply Reply(const TCHAR* Address, const double Rtt) { return FProbeReply{ Address, Address, Rtt }; }
	FProbeReply Silence(const TCHAR* Address) { return FProbeReply{ Address, Address, {} }; }

	FProbeConfig Config()
	{
		FProbeConfig C;
		C.Rounds = 3;
		C.RoundSpacingSeconds = 0.050;
		return C;
	}

	const TArray<FHostPort> Targets = { FHostPort{ TEXT("2001:db8::1"), 7777 }, FHostPort{ TEXT("203.0.113.5"), 7777 } };
}

TEST_CASE("Net::AddressSelection::Prober::RoundsAreSpacedAndTheMinimumPerAddressIsKept", "[Net][AddressSelection]")
{
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	// Declared before the transport: its destructor fires the rounds a failing test leaves scheduled, and they write here.
	FAddressRttTable Table;
	TOptional<FProbeOutcome> Outcome;
	FFakeTransport Transport;
	ProbeAddresses(Targets, Transport.Make(), Config(), [&Outcome](const FProbeOutcome& InOutcome) { Outcome = InOutcome; }, &Table);

	// The first round is sent from the call itself, not from a tick.
	REQUIRE(Transport.Rounds.Num() == 1);
	CHECK(Transport.Rounds[0].Targets.Num() == 2);
	FTSTicker& Ticker = FTSTicker::GetCoreTicker();
	Ticker.Tick(0.0f);
	CHECK(Transport.Rounds.Num() == 1);
	Ticker.Tick(0.040f);
	// Not yet 50 ms.
	CHECK(Transport.Rounds.Num() == 1);
	Ticker.Tick(0.011f);
	CHECK(Transport.Rounds.Num() == 2);
	Ticker.Tick(0.051f);
	REQUIRE(Transport.Rounds.Num() == 3);
	// Every round goes to every address: a reply does not take its address out of the later rounds.
	CHECK(Transport.Rounds[1].Targets.Num() == 2);
	CHECK(Transport.Rounds[2].Targets.Num() == 2);

	// A reply is in the table as soon as it arrives, before its round is over.
	Transport.Rounds[0].OnReply(Reply(TEXT("2001:db8::1"), 0.040));
	const TOptional<double> FirstRtt = Table.GetMinRtt(*Addr(TEXT("2001:db8::1")), FPlatformTime::Seconds());
	REQUIRE(FirstRtt.IsSet());
	CHECK(*FirstRtt == 0.040);
	Transport.Rounds[0].OnReply(Reply(TEXT("203.0.113.5"), 0.050));
	Transport.Rounds[0].OnComplete();
	Transport.Answer(1, { Reply(TEXT("2001:db8::1"), 0.030), Reply(TEXT("203.0.113.5"), 0.060) });
	CHECK_FALSE(Outcome.IsSet());
	Transport.Answer(2, { Reply(TEXT("2001:db8::1"), 0.045), Silence(TEXT("203.0.113.5")) });

	const double Now = FPlatformTime::Seconds();
	CHECK(Table.GetMinRtt(*Addr(TEXT("2001:db8::1")), Now).GetValue() == 0.030);
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.5")), Now).GetValue() == 0.050);
	REQUIRE(Outcome.IsSet());
	CHECK(Outcome->NumAddresses == 2);
	CHECK(Outcome->NumAnswered == 2);
	CHECK(Outcome->MinRttIPv6Seconds.GetValue() == 0.030);
	CHECK(Outcome->MinRttIPv4Seconds.GetValue() == 0.050);
}

TEST_CASE("Net::AddressSelection::Prober::LinkLocalTargetIsProbedOncePerInterfaceAndKeyedByZone", "[Net][AddressSelection]")
{
	// Needs a local link-local interface to expand onto; the adapter enumeration reports IPv6 only while net.DisableIPv6 is off.
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TArray<uint32> Scopes;
	TArray<TSharedPtr<FInternetAddr>> Adapters;
	SocketSubsystem->GetLocalAdapterAddresses(Adapters);
	for (const TSharedPtr<FInternetAddr>& Address : Adapters)
	{
		if (Address->GetProtocolType() == FNetworkProtocolTypes::IPv6 && Address->IsLinkLocal() && Address->GetScopeId() != 0)
		{
			Scopes.AddUnique(Address->GetScopeId());
		}
	}
	if (Scopes.IsEmpty())
	{
		WARN("no local link-local IPv6 interface; nothing to expand onto");
		return;
	}

	FAddressRttTable Table;
	FFakeTransport Transport;
	FProbeConfig OneRound = Config();
	OneRound.Rounds = 1;
	ProbeAddresses({ FHostPort{ TEXT("fe80::1"), 7777 }, FHostPort{ TEXT("203.0.113.5"), 7777 } }, Transport.Make(), OneRound, nullptr, &Table);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	REQUIRE(Transport.Rounds.Num() == 1);
	const TArray<FHostPort>& Sent = Transport.Rounds[0].Targets;
	// One copy per interface, each named with its zone, and the IPv4 target untouched.
	REQUIRE(Sent.Num() == Scopes.Num() + 1);
	for (int32 Index = 0; Index < Scopes.Num(); ++Index)
	{
		CHECK(Sent[Index].Host == FString::Printf(TEXT("fe80::1%%%u"), Scopes[Index]));
	}
	CHECK(Sent.Last().Host == TEXT("203.0.113.5"));

	// A reply names the target it was sent to; the table keeps it under that interface and no other.
	Transport.Rounds[0].OnReply(FProbeReply{ Sent[0].Host, TEXT("fe80::1"), 0.002 });
	TSharedRef<FInternetAddr> Probed = Addr(TEXT("fe80::1"));
	Probed->SetScopeId(Scopes[0]);
	CHECK(Table.GetMinRtt(*Probed, FPlatformTime::Seconds()).GetValue() == 0.002);
	Probed->SetScopeId(Scopes.Num() > 1 ? Scopes[1] : Scopes[0] + 1000);
	CHECK_FALSE(Table.GetMinRtt(*Probed, FPlatformTime::Seconds()).IsSet());
	Transport.Rounds[0].OnComplete();
}

TEST_CASE("Net::AddressSelection::Prober::ProberSkipsIPv6TargetsWhileIPv6IsOff", "[Net][AddressSelection]")
{
	TGuardConsoleVariable<int32> DisableIPv6(TEXT("net.DisableIPv6"), 1);
	FFakeTransport Transport;
	ProbeAddresses(Targets, Transport.Make(), Config(), nullptr);
	REQUIRE(Transport.Rounds.Num() == 1);
	REQUIRE(Transport.Rounds[0].Targets.Num() == 1);
	CHECK(Transport.Rounds[0].Targets[0].Host == TEXT("203.0.113.5"));
}

TEST_CASE("Net::AddressSelection::Prober::SilenceRecordsNothing", "[Net][AddressSelection]")
{
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	FAddressRttTable Table;
	TOptional<FProbeOutcome> Outcome;
	FFakeTransport Transport;
	FProbeConfig OneRound = Config();
	OneRound.Rounds = 1;
	ProbeAddresses(Targets, Transport.Make(), OneRound, [&Outcome](const FProbeOutcome& InOutcome) { Outcome = InOutcome; }, &Table);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	REQUIRE(Transport.Rounds.Num() == 1);
	Transport.Answer(0, { Silence(TEXT("2001:db8::1")), Silence(TEXT("203.0.113.5")) });

	const double Now = FPlatformTime::Seconds();
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("2001:db8::1")), Now).IsSet());
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("203.0.113.5")), Now).IsSet());
	REQUIRE(Outcome.IsSet());
	CHECK(Outcome->NumAddresses == 2);
	CHECK(Outcome->NumAnswered == 0);
	CHECK_FALSE(Outcome->MinRttIPv6Seconds.IsSet());
	CHECK_FALSE(Outcome->MinRttIPv4Seconds.IsSet());
}

TEST_CASE("Net::AddressSelection::Prober::FlushDropsRepliesToProbesSentBeforeIt", "[Net][AddressSelection]")
{
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	FAddressRttTable Table;
	FFakeTransport Transport;
	FProbeConfig OneRound = Config();
	OneRound.Rounds = 1;
	ProbeAddresses(Targets, Transport.Make(), OneRound, nullptr, &Table);
	REQUIRE(Transport.Rounds.Num() == 1);
	// A network change flushes the table after the round went out; the replies carry the send time and measure the old network.
	FPlatformProcess::SleepNoStats(0.002f);
	Table.Flush(FPlatformTime::Seconds());
	Transport.Answer(0, { Reply(TEXT("2001:db8::1"), 0.040), Reply(TEXT("203.0.113.5"), 0.050) });
	const double Now = FPlatformTime::Seconds();
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("2001:db8::1")), Now).IsSet());
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("203.0.113.5")), Now).IsSet());
}

TEST_CASE("Net::AddressSelection::Prober::AReplyWithoutAResolvedAddressIsNotAnAddress", "[Net][AddressSelection]")
{
	// What a transport reports for a target it could not resolve.
	FAddressRttTable Table;
	TOptional<FProbeOutcome> Outcome;
	FFakeTransport Transport;
	FProbeConfig OneRound = Config();
	OneRound.Rounds = 1;
	ProbeAddresses({ FHostPort{ TEXT("game.example.net"), 7777 } }, Transport.Make(), OneRound, [&Outcome](const FProbeOutcome& InOutcome) { Outcome = InOutcome; }, &Table);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	REQUIRE(Transport.Rounds.Num() == 1);
	Transport.Answer(0, { Silence(TEXT("")) });
	REQUIRE(Outcome.IsSet());
	CHECK(Outcome->NumAddresses == 0);
}

TEST_CASE("Net::AddressSelection::Prober::ZeroRoundsProbesNothing", "[Net][AddressSelection]")
{
	TOptional<FProbeOutcome> Outcome;
	FFakeTransport Transport;
	FProbeConfig Off = Config();
	Off.Rounds = 0;
	ProbeAddresses(Targets, Transport.Make(), Off, [&Outcome](const FProbeOutcome& InOutcome) { Outcome = InOutcome; });
	REQUIRE(Outcome.IsSet());
	FTSTicker::GetCoreTicker().Tick(1.0f);
	CHECK(Transport.Rounds.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Prober::NoTargetsCompletesAtOnce", "[Net][AddressSelection]")
{
	TOptional<FProbeOutcome> Outcome;
	FFakeTransport Transport;
	ProbeAddresses({}, Transport.Make(), Config(), [&Outcome](const FProbeOutcome& InOutcome) { Outcome = InOutcome; });
	REQUIRE(Outcome.IsSet());
	CHECK(Outcome->NumAddresses == 0);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	CHECK(Transport.Rounds.IsEmpty());
}
