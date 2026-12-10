// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Async/TaskGraphInterfaces.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "EngineLogs.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "IpConnection.h"
#include "IpNetDriver.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Net/AddressSelection.h"
#include "Net/NetworkMetricsDatabase.h"
#include "NetAddressResolution.h"
#include "OnlineBeaconUnitTestClient.h"
#include "OnlineBeaconUnitTestHost.h"
#include "OnlineBeaconUnitTestHostObject.h"
#include "OnlineBeaconUnitTestSocketSubsystem.h"
#include "OnlineSubsystemTypes.h"
#include "SocketTypes.h"
#include "Tests/OnlineBeaconUnitTestUtils.h"
#include "UObject/UnrealType.h"
#include <atomic>

namespace
{
	// Counts the log lines that contain Needle. The harness's expected-message filter sees Display and above only (StructuredLog.cpp
	// DispatchLogRecord); the cases count the Log-level lines they depend on with this.
	class FLogLineCounter final : public FOutputDevice
	{
	public:
		explicit FLogLineCounter(const TCHAR* InNeedle) : Needle(InNeedle) { GLog->AddOutputDevice(this); }
		virtual ~FLogLineCounter() override { GLog->RemoveOutputDevice(this); }

		// Unbuffered: the logging thread serializes each line as it arrives, so Count() includes the lines of a thread joined before it.
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
		int32 Count() const { return NumMatches.load(); }

		virtual void Serialize(const TCHAR* V, ELogVerbosity::Type, const FName&) override
		{
			if (FCString::Strstr(V, Needle) != nullptr)
			{
				++NumMatches;
			}
		}

	private:
		const TCHAR* Needle;
		std::atomic<int32> NumMatches{ 0 };
	};

	// The clock a case's race and fake sockets read; the case advances it one world tick step per tick, so its timeline counts ticks.
	double GVirtualNowSeconds = 0.0;
	double VirtualNow() { return GVirtualNowSeconds; }
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FAddressSelectionRaceSlowFirstAddress,
	"System.Engine.Online.OnlineSubsystemUtils.AddressSelection.RaceSlowFirstAddress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
// Three ways to name the server: a host list of its two addresses, a hostname whose lookup returns both (answered on the caller's thread, or
// from a worker thread), or a literal. The other cases share the setup and vary one thing each: a hostname that resolves to one address, a
// client that binds IPv4 alone, a host list longer than the per-family cap, a table that knows the addresses or prefers a family, resolution
// off, a demoted candidate, a loser that answers in time, a lead whose first datagram is lost, a race IPv6 wins, a client whose net driver
// reads its socket on a receive thread, a
// client destroyed before the first send, mid-race or inside the grace period, a datagram from a stranger, a race no candidate answers within
// the resolution timeout, a race whose candidates are all unreachable, which stays open until that timeout, and a lone candidate that answers
// after an ICMP error dropped it.
void FAddressSelectionRaceSlowFirstAddress::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Case : { TEXT("HostList"), TEXT("Hostname"), TEXT("AsyncLookupOffThread"), TEXT("Literal"), TEXT("LoneAddress"), TEXT("IPv4OnlyClient"),
		TEXT("PerFamilyCap"), TEXT("TableMode"), TEXT("FamilyHint"), TEXT("ResolutionDisabledHostList"), TEXT("DemotedCandidateSentLast"),
		TEXT("LosingFamilyRtt"), TEXT("LostLeadDatagram"), TEXT("IPv6Wins"), TEXT("WrongSourceDatagram"), TEXT("ReceiveThread"), TEXT("ReceiveThreadLoneAddress"),
		TEXT("AbandonBeforeFirstSend"), TEXT("AbandonWithWinner"), TEXT("TeardownMidRace"), TEXT("ReceiveThreadTeardownMidRace"), TEXT("RaceTimeout"),
		TEXT("AllCandidatesUnreachable"), TEXT("AnswerAfterUnreachableLoneAddress") })
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FAddressSelectionRaceSlowFirstAddress::RunTest(const FString& Parameters)
{
	using namespace UE::Net::AddressSelection;

	const bool bLoneAddress = Parameters.EndsWith(TEXT("LoneAddress"));
	const bool bLiteral = Parameters == TEXT("Literal");
	const bool bIPv4OnlyClient = Parameters == TEXT("IPv4OnlyClient");
	const bool bSingleFamily = bLoneAddress || bLiteral || bIPv4OnlyClient;
	const bool bAsyncLookup = Parameters == TEXT("AsyncLookupOffThread");
	const bool bReceiveThread = Parameters.StartsWith(TEXT("ReceiveThread"));
	const bool bTeardownMidRace = Parameters.EndsWith(TEXT("TeardownMidRace"));
	const bool bRaceTimeout = Parameters == TEXT("RaceTimeout");
	const bool bAllCandidatesUnreachable = Parameters == TEXT("AllCandidatesUnreachable");
	const bool bAnswerAfterUnreachable = Parameters == TEXT("AnswerAfterUnreachableLoneAddress");
	const bool bNoAnswer = bTeardownMidRace || bRaceTimeout || bAllCandidatesUnreachable;
	const bool bPerFamilyCap = Parameters == TEXT("PerFamilyCap");
	const bool bTableMode = Parameters == TEXT("TableMode");
	const bool bFamilyHint = Parameters == TEXT("FamilyHint");
	const bool bResolutionDisabled = Parameters == TEXT("ResolutionDisabledHostList");
	const bool bDemotedCandidate = Parameters == TEXT("DemotedCandidateSentLast");
	const bool bLosingFamilyRtt = Parameters == TEXT("LosingFamilyRtt");
	const bool bLostLeadDatagram = Parameters == TEXT("LostLeadDatagram");
	const bool bIPv6Wins = Parameters == TEXT("IPv6Wins");
	const bool bWrongSourceDatagram = Parameters == TEXT("WrongSourceDatagram");
	// The IPv6 lead stays silent through the grace period and the race sends it the initial packet once more before demoting it.
	const bool bLeadRetried = !bSingleFamily && !bFamilyHint && !bLosingFamilyRtt && !bDemotedCandidate && !bIPv6Wins && !bLostLeadDatagram;
	const bool bAbandonBeforeFirstSend = Parameters == TEXT("AbandonBeforeFirstSend");
	const bool bAbandonWithWinner = Parameters == TEXT("AbandonWithWinner");
	// The hostname cases; the rest name the server by a literal or a host list.
	const bool bHostname = Parameters == TEXT("Hostname") || bAsyncLookup || bLoneAddress || bReceiveThread || bNoAnswer || bAbandonBeforeFirstSend;

	TSharedPtr<BeaconUnitTest::FTestPrerequisites> Prerequisites = BeaconUnitTest::FTestPrerequisites::TryCreate();
	UTEST_TRUE_EXPR(Prerequisites.IsValid());
	UWorld* const World = Prerequisites->GetWorld();
	// The client connection releases its socket through the fake subsystem when its net driver is collected: collect before the harness
	// destroys that subsystem.
	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

#if !NO_LOGGING
	// The harness silences LogNet until it is destroyed; the race logs what it did.
	LogNet.SetVerbosity(ELogVerbosity::Log);
#endif

	Prerequisites->GetConfig().NetDriver.ServerListenPort = 9999;
	const int32 ListenPort = Prerequisites->GetConfig().NetDriver.ServerListenPort;

	FOnlineBeaconUnitTestSocketSubsystem* SocketSubsystem = FOnlineBeaconUnitTestSocketSubsystem::Get();
	UTEST_NOT_NULL_EXPR(SocketSubsystem);
	SocketSubsystem->bAddressResolution = !bResolutionDisabled;
	SocketSubsystem->bSocketWait = bReceiveThread;
	SocketSubsystem->bAsyncLookupOffThread = bAsyncLookup;

	// The race's timers and the fake's delivery delays read one clock, which TickWorld below advances a tick step at a time, so the timeline
	// is a count of ticks whatever the editor spends on a frame. It starts at the platform clock, which the connection's round-trip tracker
	// still dates its minimum by (UIpConnection::PushMinRttToTable).
	GVirtualNowSeconds = FPlatformTime::Seconds();
	UE::Net::Private::SetRaceClock(&VirtualNow);
	TFunction<double()> PlatformClock = MoveTemp(SocketSubsystem->Now);
	SocketSubsystem->Now = &VirtualNow;
	const double TickStep = Prerequisites->GetConfig().WorldTickRate;
	auto TicksFor = [TickStep](const double Seconds) { return FMath::CeilToInt32(Seconds / TickStep); };
	// A leg through the fake takes its delay, then a flush and the reader's tick; a handshake is two legs, and the handshake with the beacon's
	// control messages after it open the connection within OpenLegs.
	const double LegOverheadSeconds = 3 * TickStep;
	constexpr int32 OpenLegs = 10;
	// Tick bounds allow this much past the timeline they wait on.
	constexpr int32 MarginTicks = 12;
	constexpr double GraceSeconds = 0.200;

	// Both addresses reach the one host socket (fake addresses route by port). The IPv6 path is the slow one unless the case says otherwise:
	// a 0.5 s leg puts its answer well past the grace period, while an IPv4 leg is under a tick. A race that is to get no answer waits
	// on both families.
	double IPv6DelaySeconds = 0.5;
	double IPv4DelaySeconds = 0.005;
	if (bNoAnswer)
	{
		IPv6DelaySeconds = IPv4DelaySeconds = 60.0;
	}
	else if (bDemotedCandidate)
	{
		// Equal delays: the stagger alone decides the winner.
		IPv6DelaySeconds = IPv4DelaySeconds;
	}
	else if (bLosingFamilyRtt || bLostLeadDatagram)
	{
		// The IPv6 answer arrives within the grace period; with the first IPv6 datagram lost, the answer to the retry does.
		IPv6DelaySeconds = 0.05;
	}
	else if (bIPv6Wins)
	{
		// The mirror of the default: the IPv4 leg is the slow one.
		Swap(IPv6DelaySeconds, IPv4DelaySeconds);
	}
	else if (bWrongSourceDatagram)
	{
		// Room for a stranger's datagram to reach the IPv4 candidate's socket ahead of the server's answer.
		IPv4DelaySeconds = 0.1;
	}
	else if (bAnswerAfterUnreachable)
	{
		// Put several ticks between the ICMP error, which the candidate's next read reports, and the server's answer.
		IPv4DelaySeconds = 0.05;
	}
	SocketSubsystem->DeliveryDelaySecondsByProtocol.Add(FNetworkProtocolTypes::IPv6, IPv6DelaySeconds);
	SocketSubsystem->DeliveryDelaySecondsByProtocol.Add(FNetworkProtocolTypes::IPv4, IPv4DelaySeconds);
	if (bLostLeadDatagram)
	{
		// The first IPv6 datagram is the lead's initial packet.
		SocketSubsystem->DropPacketsByProtocol.Add(FNetworkProtocolTypes::IPv6, 1);
	}
	// The expectations below are in terms of the family that wins: IPv4, unless the case says otherwise.
	const EAddressFamily WinnerFamily = bIPv6Wins ? EAddressFamily::IPv6 : EAddressFamily::IPv4;
	const FName WinnerProtocol = bIPv6Wins ? FNetworkProtocolTypes::IPv6 : FNetworkProtocolTypes::IPv4;
	const FName LoserProtocol = bIPv6Wins ? FNetworkProtocolTypes::IPv4 : FNetworkProtocolTypes::IPv6;
	const double WinnerDelaySeconds = bIPv6Wins ? IPv6DelaySeconds : IPv4DelaySeconds;
	const double LoserDelaySeconds = bIPv6Wins ? IPv4DelaySeconds : IPv6DelaySeconds;
	if (bLoneAddress)
	{
		SocketSubsystem->HostnameFamily = FNetworkProtocolTypes::IPv4;
	}
	if (bAllCandidatesUnreachable)
	{
		// Every candidate's read reports the ICMP error a closed port sends back.
		SocketSubsystem->ClientRecvErrorByProtocol.Add(FNetworkProtocolTypes::IPv6, SE_UDP_ERR_PORT_UNREACH);
		SocketSubsystem->ClientRecvErrorByProtocol.Add(FNetworkProtocolTypes::IPv4, SE_UDP_ERR_PORT_UNREACH);
	}
	if (bAnswerAfterUnreachable)
	{
		// Report an ICMP error for the candidate's first send only. The server answers that send.
		SocketSubsystem->ClientRecvErrorByProtocol.Add(FNetworkProtocolTypes::IPv4, SE_UDP_ERR_PORT_UNREACH);
		SocketSubsystem->ClientRecvErrorLimitByProtocol.Add(FNetworkProtocolTypes::IPv4, 1);
	}
	SocketSubsystem->ClientSendsByProtocol.Reset();
	// The table is process-wide: start from nothing so this race is in handshake mode whatever ran before, unless the case seeds it.
	FAddressRttTable& Table = FAddressRttTable::Get();
	Table.Flush(VirtualNow());
	// Declared before the beacons' scope exits so it runs after they are destroyed; later tests expect the plain harness on the platform clock.
	ON_SCOPE_EXIT
	{
		SocketSubsystem->bAddressResolution = false;
		SocketSubsystem->bSocketWait = false;
		SocketSubsystem->bAsyncLookupOffThread = false;
		SocketSubsystem->DeliveryDelaySecondsByProtocol.Reset();
		SocketSubsystem->HostnameFamily.Reset();
		SocketSubsystem->BindFamily.Reset();
		SocketSubsystem->ClientRecvErrorByProtocol.Reset();
		SocketSubsystem->ClientRecvErrorLimitByProtocol.Reset();
		SocketSubsystem->ClientSendsByProtocol.Reset();
		SocketSubsystem->Now = MoveTemp(PlatformClock);
		UE::Net::Private::SetRaceClock(nullptr);
		FAddressRttTable::Get().Flush(FPlatformTime::Seconds());
	};

	// The server's two addresses as the race sees them, and as the table keys them.
	auto FakeAddress = [SocketSubsystem](const FName Protocol, const int32 Port)
	{
		TSharedRef<FInternetAddr> Address = SocketSubsystem->CreateInternetAddr(Protocol);
		Address->SetPort(Port);
		return Address;
	};
	const TSharedRef<FInternetAddr> HostIPv6 = FakeAddress(FNetworkProtocolTypes::IPv6, ListenPort);
	const TSharedRef<FInternetAddr> HostIPv4 = FakeAddress(FNetworkProtocolTypes::IPv4, ListenPort);
	{
		const double Now = VirtualNow();
		if (bTableMode)
		{
			// Both addresses measured: the race runs in table mode, IPv6 leading on the lower measurement (NetAddressResolution.cpp StartRace).
			Table.PushMinRtt(*HostIPv6, 0.030, Now, Now);
			Table.PushMinRtt(*HostIPv4, 0.040, Now, Now);
		}
		if (bFamilyHint)
		{
			// Another server measured over IPv4: the table prefers that family for unmeasured addresses (FAddressRttTable::GetPreferredFamily).
			Table.PushMinRtt(*FakeAddress(FNetworkProtocolTypes::IPv4, 1234), 0.040, Now, Now);
		}
		if (bDemotedCandidate)
		{
			// Demotes the IPv6 candidate, which otherwise leads a race of unmeasured addresses.
			Table.Demote(*HostIPv6, Now, Now);
		}
	}

	// A net driver reads the cvar when it is created: the host's driver gets no receive thread whatever the editor's setting; the client's
	// below gets one only in the ReceiveThread cases.
	TGuardConsoleVariable<int32> NoReceiveThreadGuard(TEXT("net.IpNetDriverUseReceiveThread"), 0);
	// The connection reads it in its constructor; every case here races.
	TGuardConsoleVariable<int32> ResolutionEnabledGuard(TEXT("net.IpConnectionDisableResolution"), 0);
	// The expectations below assume the default stagger, grace period and per-family cap.
	TGuardConsoleVariable<float> ConnectionAttemptDelayGuard(TEXT("net.AddressSelection.ConnectionAttemptDelay"), 0.010f);
	// The Table-mode cases time their legs on the same stagger; the race unit test covers the table delay itself.
	TGuardConsoleVariable<float> TableConnectionAttemptDelayGuard(TEXT("net.AddressSelection.TableConnectionAttemptDelay"), 0.010f);
	TGuardConsoleVariable<float> GracePeriodGuard(TEXT("net.AddressSelection.GracePeriod"), static_cast<float>(GraceSeconds));
	TGuardConsoleVariable<int32> MaxAddressesPerFamilyGuard(TEXT("net.AddressSelection.MaxAddressesPerFamily"), 4);

	// Shorten the handshake resend interval in the unreachable case. The case waits for a resend to each candidate.
	TUniquePtr<TGuardConsoleVariable<float>> HandshakeResendIntervalGuard;
	if (bAllCandidatesUnreachable)
	{
		HandshakeResendIntervalGuard = MakeUnique<TGuardConsoleVariable<float>>(TEXT("net.HandshakeResendInterval"), 0.1f);
	}

	// Advances the clock a tick step, then ticks the world. A receive thread's wait, a pool thread's lookup and the connection's receive timeout
	// (UNetConnection::Tick, on LastReceiveRealtime) run in real time, so those cases sleep the step as well. A ticked world does not drain the
	// game thread's task queue, which an off-thread lookup answers through.
	const bool bRealTimeInvolved = bReceiveThread || bAsyncLookup || bRaceTimeout || bAllCandidatesUnreachable;
	auto TickWorld = [&Prerequisites, bAsyncLookup, bRealTimeInvolved, TickStep]()
	{
		GVirtualNowSeconds += TickStep;
		const bool bTicked = BeaconUnitTest::TickOnce(*Prerequisites, bRealTimeInvolved ? BeaconUnitTest::ETickFlags::SleepTickTime : BeaconUnitTest::ETickFlags::None);
		if (bAsyncLookup)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
		return bTicked;
	};
	// Ticks until Predicate holds, at most MaxTicks; returns the ticks it took, or INDEX_NONE when the bound ran out.
	auto TickUntil = [&TickWorld](const int32 MaxTicks, const TFunctionRef<bool()> Predicate)
	{
		for (int32 Tick = 0; Tick < MaxTicks; ++Tick)
		{
			if (Predicate())
			{
				return Tick;
			}
			if (!TickWorld())
			{
				return static_cast<int32>(INDEX_NONE);
			}
		}
		return Predicate() ? MaxTicks : static_cast<int32>(INDEX_NONE);
	};

	FUniqueNetIdRef UserId = FUniqueNetIdString::Create(TEXT("User"), TEXT("UnitTest"));

	// Host setup.
	TObjectPtr<AOnlineBeaconUnitTestHostObject> BeaconHostObject = World->SpawnActor<AOnlineBeaconUnitTestHostObject>(AOnlineBeaconUnitTestHostObject::StaticClass());
	TObjectPtr<AOnlineBeaconUnitTestHost> BeaconHost = World->SpawnActor<AOnlineBeaconUnitTestHost>(AOnlineBeaconUnitTestHost::StaticClass());
	ON_SCOPE_EXIT{ if (BeaconHostObject) { BeaconHostObject->Destroy(); } };
	ON_SCOPE_EXIT{ if (BeaconHost) { BeaconHost->DestroyBeacon(); } };
	UTEST_TRUE_EXPR(BeaconUnitTest::ConfigureBeacon(*Prerequisites, BeaconHost));
	BeaconHost->ListenPort = ListenPort;
	BeaconHost->RegisterHost(BeaconHostObject);
	UTEST_TRUE_EXPR(BeaconHost->InitHost());
	BeaconHost->PauseBeaconRequests(false);
	UTEST_TRUE_EXPR(BeaconUnitTest::ConfigureBeaconNetDriver(*Prerequisites, BeaconHost, nullptr));

	// Client setup: connect to a host list, to a literal, or to a hostname, which the fake resolves through the async lookup to one address per
	// family, or to HostnameFamily alone.
	TObjectPtr<AOnlineBeaconUnitTestClient> BeaconClient = World->SpawnActor<AOnlineBeaconUnitTestClient>(AOnlineBeaconUnitTestClient::StaticClass());
	ON_SCOPE_EXIT{ if (BeaconClient) { BeaconClient->DestroyBeacon(); } };
	UTEST_TRUE_EXPR(BeaconUnitTest::ConfigureBeacon(*Prerequisites, BeaconClient));
	if (bIPv4OnlyClient)
	{
		// A client with net.DisableIPv6=1 binds IPv4 alone: the list's IPv6 entry has no socket to race from, so the race skips it
		// (NetAddressResolution.cpp SelectRaceAddresses).
		SocketSubsystem->BindFamily = FNetworkProtocolTypes::IPv4;
	}

	FURL URL;
	URL.Host = bLiteral ? FString(TEXT("10.0.0.2")) : bHostname ? FString(TEXT("dualstackhost"))
		: bPerFamilyCap ? FString::Printf(TEXT("[fd00::2]:%d,10.0.0.2:%d,10.0.0.2:%d,10.0.0.2:%d,10.0.0.2:%d,10.0.0.2:%d"), ListenPort, ListenPort, ListenPort - 1, ListenPort - 2, ListenPort - 3, ListenPort - 4)
		: FString::Printf(TEXT("[fd00::2]:%d,10.0.0.2:%d"), ListenPort, ListenPort);
	URL.Port = ListenPort;
	// The client's driver reads the bind socket on its thread while the race runs on sockets of its own, then the winner's. The thread logs
	// when it starts and when it returns; the cases count both lines once DestroyBeacon has returned.
	TUniquePtr<FLogLineCounter> ThreadStartCounter;
	TUniquePtr<FLogLineCounter> ThreadReturnCounter;
	// The thread reads its poll time on its first line, after InitClient has returned (FRunnableThread::Create waits for Init alone), so the guard
	// lasts the case.
	TUniquePtr<TGuardConsoleVariable<int32>> PollTimeGuard;
	{
		TUniquePtr<TGuardConsoleVariable<int32>> ReceiveThreadGuard;
		if (bReceiveThread)
		{
			ReceiveThreadGuard = MakeUnique<TGuardConsoleVariable<int32>>(TEXT("net.IpNetDriverUseReceiveThread"), 1);
			ThreadStartCounter = MakeUnique<FLogLineCounter>(TEXT("FReceiveThreadRunnable::Run starting up"));
			ThreadReturnCounter = MakeUnique<FLogLineCounter>(TEXT("FReceiveThreadRunnable::Run returning"));
		}
		if (bReceiveThread && bLoneAddress)
		{
			// A lone candidate ends its race on the tick it answers, before the driver adopts its socket; only a read shutdown ends the thread's
			// wait on the bind socket then (NetAddressResolution.cpp FinishRace).
			PollTimeGuard = MakeUnique<TGuardConsoleVariable<int32>>(TEXT("net.IpNetDriverReceiveThreadPollTimeMS"), -1);
		}
		UTEST_TRUE_EXPR(BeaconClient->InitClient(URL));
	}
	UTEST_TRUE_EXPR(BeaconClient->GetConnectionState() == EBeaconConnectionState::Pending);

	const FName ClientNetDriverName = BeaconClient->GetNetDriverName();
	UIpNetDriver* ClientDriver = Cast<UIpNetDriver>(GEngine->FindNamedNetDriver(World, ClientNetDriverName));
	UTEST_NOT_NULL_EXPR(ClientDriver);
	UIpConnection* ClientConnection = Cast<UIpConnection>(BeaconClient->GetNetConnection());
	UTEST_NOT_NULL_EXPR(ClientConnection);
	ClientConnection->PlayerId = UserId;
	UTEST_TRUE_EXPR(BeaconUnitTest::ConfigureBeaconNetDriver(*Prerequisites, BeaconClient, nullptr));

	if (bPerFamilyCap)
	{
		// Five IPv4 entries at distinct ports: the race keeps the first net.AddressSelection.MaxAddressesPerFamily of them (SelectRaceAddresses).
		// It binds a socket of its own for each candidate of a family past the first, so with the IPv4 bind socket there is one per candidate.
		UTEST_EQUAL_EXPR(SocketSubsystem->GetEphemeralPorts(FNetworkProtocolTypes::IPv4).Num(), 4);
	}

	if (bAbandonBeforeFirstSend)
	{
		// A hostname's lookup answers on a later tick, and the race starts with the handshake's first send after that. A client destroyed before
		// either records no race, the lookup's answer finds its connection gone (NetAddressResolution.cpp InitConnect) and the driver's bind sockets
		// go with the driver.
		BeaconClient->DestroyBeacon();
		BeaconClient = nullptr;
		UTEST_TRUE_EXPR(GEngine->FindNamedNetDriver(World, ClientNetDriverName) == nullptr);
		UTEST_TRUE_EXPR(TickWorld());
		UTEST_TRUE_EXPR(TickWorld());
		UTEST_FALSE_EXPR(ClientConnection->GetAddressSelectionResult().bRaced);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		UTEST_EQUAL_EXPR(SocketSubsystem->NumEphemeralPortSockets(), 0);
		return true;
	}

	if (bReceiveThread && !bTeardownMidRace)
	{
		// A stray datagram at the bind socket, as port reuse on a reconnect or a fixed client port lets in: the thread reads it and the driver, with
		// no server address to match it against until the race has a winner, drops it. The case sends it before the first tick, in the family the
		// fake delivers at once, to the port the driver reports; the expected message is the one for a connection with no address yet.
		const FString NetworkNumber = ClientDriver->LowLevelGetNetworkNumber();
		int32 PortSeparator = INDEX_NONE;
		UTEST_TRUE_EXPR(NetworkNumber.FindLastChar(TEXT(':'), PortSeparator));
		FUnitTestNetworkPacket Stray;
		Stray.FromAddr.SetPort(4242);
		Stray.FromAddr.SetProtocolType(FNetworkProtocolTypes::IPv4);
		Stray.ToAddr.SetPort(FCString::Atoi(*NetworkNumber.Mid(PortSeparator + 1)));
		Stray.ToAddr.SetProtocolType(FNetworkProtocolTypes::IPv4);
		Stray.Data = { 1, 2, 3, 4 };
		AddExpectedMessage(TEXT("Incoming ip address doesn't match expected server address: Actual: OnlineBeaconUnitTestINetAddr4:4242 Expected: Invalid"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		SocketSubsystem->DispatchTestPacket(MoveTemp(Stray));
	}

	if (bWrongSourceDatagram)
	{
		// Once both requests sit in the fake's delayed queue the race has sent to the IPv4 candidate. A datagram from a port that is not the server's
		// then reaches that candidate's socket ahead of the server's answer: the race drops it (NetAddressResolution.cpp ReceiveFromCandidates) and
		// the handshake time it measures is the server's, two delays long. The IPv4 candidate goes out a stagger after the IPv6 one.
		const int32 StaggerTicks = TickUntil(TicksFor(0.010) + MarginTicks, [SocketSubsystem]() { return SocketSubsystem->NumDelayedPackets() >= 2; });
		AddInfo(FString::Printf(TEXT("Both requests queued after %d ticks"), StaggerTicks));
		UTEST_NOT_EQUAL_EXPR(StaggerTicks, static_cast<int32>(INDEX_NONE));
		const TArray<int32> IPv4Ports = SocketSubsystem->GetEphemeralPorts(FNetworkProtocolTypes::IPv4);
		UTEST_EQUAL_EXPR(IPv4Ports.Num(), 1);
		FUnitTestNetworkPacket Stranger;
		Stranger.FromAddr.SetPort(4242);
		Stranger.FromAddr.SetProtocolType(FNetworkProtocolTypes::IPv4);
		Stranger.ToAddr.SetPort(IPv4Ports[0]);
		Stranger.ToAddr.SetProtocolType(FNetworkProtocolTypes::IPv4);
		Stranger.Data = { 1, 2, 3, 4 };
		SocketSubsystem->DispatchTestPacket(MoveTemp(Stranger));
	}

	if (bTeardownMidRace)
	{
		// The race starts on the handshake's first send, a tick or two in; a few more ticks resend into the delay. Destroying the client then
		// ends the race with no candidate answered, which it records like any other finish, and closes the race's sockets at once; a receive
		// thread, still reading the bind socket, returns before the driver is collected.
		for (int32 Tick = 0; Tick < 10; ++Tick)
		{
			UTEST_TRUE_EXPR(TickWorld());
		}
		UTEST_TRUE_EXPR(BeaconClient->GetConnectionState() == EBeaconConnectionState::Pending);
		// The connection has no final address yet, so there is no socket to recreate.
		UTEST_TRUE_EXPR(ClientDriver->RecreateSocket() == UE::Net::ERecreateSocketResult::NotReady);
		// Outside a tick, DestroyBeacon destroys the driver at once.
		BeaconClient->DestroyBeacon();
		BeaconClient = nullptr;
		UTEST_TRUE_EXPR(GEngine->FindNamedNetDriver(World, ClientNetDriverName) == nullptr);
		if (bReceiveThread)
		{
			UTEST_EQUAL_EXPR(ThreadStartCounter->Count(), 1);
			UTEST_EQUAL_EXPR(ThreadReturnCounter->Count(), 1);
		}
		// The candidates' sockets closed with the race; the driver's own bind socket goes when garbage collection takes the driver.
		UTEST_TRUE_EXPR(SocketSubsystem->NumEphemeralPortSockets() <= 1);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		UTEST_EQUAL_EXPR(SocketSubsystem->NumEphemeralPortSockets(), 0);
		UTEST_TRUE_EXPR(Prerequisites->GetStats().Client.OnConnected.InvokeCount == 0);
		UTEST_TRUE_EXPR(Prerequisites->GetStats().HostObject.OnClientConnected.InvokeCount == 0);
		return true;
	}

	if (bRaceTimeout || bAllCandidatesUnreachable)
	{
		// The race's own timeout applies while no candidate has answered; the harness's driver has timeouts off by default. They go on once the
		// race has sent, a few ticks in: a race that times out before its first send records nothing.
		for (int32 Tick = 0; Tick < 10; ++Tick)
		{
			UTEST_TRUE_EXPR(TickWorld());
		}
		UTEST_TRUE_EXPR(BeaconClient->GetConnectionState() == EBeaconConnectionState::Pending);

		if (bAllCandidatesUnreachable)
		{
			// Tick until each candidate has had its first send and a resend. A resend returns the dropped candidates to the race.
			const int32 ResendTicks = TickUntil(4 * TicksFor(0.1), [SocketSubsystem]()
			{
				return SocketSubsystem->ClientSendsByProtocol.FindRef(FNetworkProtocolTypes::IPv6) >= 2
					&& SocketSubsystem->ClientSendsByProtocol.FindRef(FNetworkProtocolTypes::IPv4) >= 2;
			});
			AddInfo(FString::Printf(TEXT("Resent to both candidates after %d ticks"), ResendTicks));
			UTEST_NOT_EQUAL_EXPR(ResendTicks, static_cast<int32>(INDEX_NONE));
			UTEST_TRUE_EXPR(BeaconClient->GetConnectionState() == EBeaconConnectionState::Pending);
		}

		// The timeout is a config property without a setter.
		const FFloatProperty* const TimeoutProperty = CastField<FFloatProperty>(UIpNetDriver::StaticClass()->FindPropertyByName(TEXT("ResolutionConnectionTimeout")));
		UTEST_NOT_NULL_EXPR(TimeoutProperty);
		*TimeoutProperty->ContainerPtrToValuePtr<float>(ClientDriver) = 0.5f;
		UTEST_TRUE_EXPR(BeaconUnitTest::SetTimeoutsEnabled(BeaconClient, true));
		AddExpectedMessage(TEXT("UEngine::BroadcastNetworkFailure: FailureType = ConnectionTimeout"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

		// Tick until the beacon's driver is destroyed. The failure comes from a tick after the timeout, and the driver's destruction from a
		// later tick.
		const int32 FailureTicks = TickUntil(TicksFor(0.5) + 2 * MarginTicks, [&]()
		{
			return Prerequisites->GetStats().Client.OnFailure.InvokeCount != 0 && GEngine->FindNamedNetDriver(World, ClientNetDriverName) == nullptr;
		});
		AddInfo(FString::Printf(TEXT("Failed and torn down after %d ticks"), FailureTicks));
		UTEST_NOT_EQUAL_EXPR(FailureTicks, static_cast<int32>(INDEX_NONE));
		UTEST_TRUE_EXPR(Prerequisites->GetStats().Client.OnFailure.InvokeCount == 1);
		UTEST_TRUE_EXPR(Prerequisites->GetStats().Client.OnConnected.InvokeCount == 0);
		UTEST_TRUE_EXPR(GEngine->FindNamedNetDriver(World, ClientNetDriverName) == nullptr);
		// The connection outlives its driver until the collection at scope exit; the race recorded its end on it.
		const FAddressSelectionResult& Result = ClientConnection->GetAddressSelectionResult();
		UTEST_TRUE_EXPR(Result.bRaced);
		UTEST_TRUE_EXPR(Result.Mode == ERaceMode::Handshake);
		UTEST_FALSE_EXPR(Result.WinnerFamily.IsSet());
		UTEST_EQUAL_EXPR(Result.HardFailures, bAllCandidatesUnreachable ? 2 : 0);
		return true;
	}

	if (bResolutionDisabled)
	{
		// Without resolution there is no race: the connection takes the list's first IPv4 entry as its address (NetAddressResolution.cpp
		// InitLocalConnection).
		const int32 OpenTicks = TickUntil(TicksFor(OpenLegs * (IPv4DelaySeconds + LegOverheadSeconds)) + MarginTicks,
			[&BeaconClient]() { return BeaconClient->GetConnectionState() == EBeaconConnectionState::Open; });
		AddInfo(FString::Printf(TEXT("Open after %d ticks"), OpenTicks));
		UTEST_NOT_EQUAL_EXPR(OpenTicks, static_cast<int32>(INDEX_NONE));
		UTEST_TRUE_EXPR(Prerequisites->GetStats().Client.OnConnected.InvokeCount == 1);
		const TSharedPtr<const FInternetAddr> RemoteAddr = ClientConnection->GetRemoteAddr();
		UTEST_TRUE_EXPR(RemoteAddr.IsValid() && RemoteAddr->GetProtocolType() == FNetworkProtocolTypes::IPv4 && RemoteAddr->GetPort() == ListenPort);
		UTEST_FALSE_EXPR(ClientConnection->GetAddressSelectionResult().bRaced);
		return true;
	}

	if (bAbandonWithWinner)
	{
		// The connection has its address once the race has a winner, while the IPv6 candidate stays in flight for the grace period. Destroying the
		// client then records the winner, with no grace period for the loser to miss. The IPv4 candidate goes out a stagger in and answers two
		// legs later.
		const int32 WinTicks = TickUntil(TicksFor(0.010 + 2.0 * (IPv4DelaySeconds + LegOverheadSeconds)) + MarginTicks,
			[ClientConnection]() { return ClientConnection->GetRemoteAddr().IsValid(); });
		AddInfo(FString::Printf(TEXT("Winner after %d ticks"), WinTicks));
		UTEST_NOT_EQUAL_EXPR(WinTicks, static_cast<int32>(INDEX_NONE));
		UTEST_FALSE_EXPR(ClientConnection->GetAddressSelectionResult().bRaced);
		BeaconClient->DestroyBeacon();
		BeaconClient = nullptr;
		UTEST_TRUE_EXPR(GEngine->FindNamedNetDriver(World, ClientNetDriverName) == nullptr);
		const FAddressSelectionResult& Result = ClientConnection->GetAddressSelectionResult();
		UTEST_TRUE_EXPR(Result.bRaced);
		UTEST_TRUE_EXPR(Result.WinnerFamily.IsSet() && Result.WinnerFamily.GetValue() == EAddressFamily::IPv4);
		UTEST_TRUE_EXPR(Result.IPv6Address.IsValid() && !Table.IsDemoted(*Result.IPv6Address, VirtualNow()));
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		UTEST_EQUAL_EXPR(SocketSubsystem->NumEphemeralPortSockets(), 0);
		return true;
	}

	// The race records its result once the grace period for losing candidates has ended, a second one when a silent lead was retried; the
	// handshake and the beacon's control messages open the connection meanwhile, over the winner's legs.
	const int32 OpenTicks = TickUntil(TicksFor(0.010 + 2.0 * GraceSeconds + OpenLegs * (WinnerDelaySeconds + LegOverheadSeconds)) + MarginTicks,
		[&BeaconClient, ClientConnection]()
	{
		return BeaconClient->GetConnectionState() == EBeaconConnectionState::Open && ClientConnection->GetAddressSelectionResult().bRaced;
	});

	{
		const FAddressSelectionResult& Progress = ClientConnection->GetAddressSelectionResult();
		AddInfo(FString::Printf(TEXT("After %d ticks: beacon state %d, connection state %d, bRaced %d, winner %d, winner RTT %.1f ms, loser RTT %.1f ms, hard failures %d, host OnClientConnected %u, client OnConnected %u, client OnFailure %u"),
			OpenTicks, static_cast<int32>(BeaconClient->GetConnectionState()), static_cast<int32>(ClientConnection->GetConnectionState()), Progress.bRaced ? 1 : 0,
			Progress.WinnerFamily.IsSet() ? static_cast<int32>(Progress.WinnerFamily.GetValue()) : -1,
			Progress.WinnerHandshakeRttSeconds.Get(-0.001) * 1000.0, Progress.LosingFamilyHandshakeRttSeconds.Get(-0.001) * 1000.0, Progress.HardFailures,
			Prerequisites->GetStats().HostObject.OnClientConnected.InvokeCount, Prerequisites->GetStats().Client.OnConnected.InvokeCount, Prerequisites->GetStats().Client.OnFailure.InvokeCount));
	}
	UTEST_TRUE_EXPR(BeaconClient->GetConnectionState() == EBeaconConnectionState::Open);
	UTEST_TRUE_EXPR(Prerequisites->GetStats().Client.OnConnected.InvokeCount == 1);
	UTEST_TRUE_EXPR(Prerequisites->GetStats().Client.OnFailure.InvokeCount == 0);
	UTEST_TRUE_EXPR(Prerequisites->GetStats().Host.OnFailure.InvokeCount == 0);
	UTEST_TRUE_EXPR(Prerequisites->GetStats().HostObject.OnClientConnected.InvokeCount == 1);

	const double Now = VirtualNow();
	const FAddressSelectionResult& Result = ClientConnection->GetAddressSelectionResult();
	UTEST_TRUE_EXPR(Result.bRaced);
	UTEST_TRUE_EXPR(Result.Mode == (bTableMode ? ERaceMode::Table : ERaceMode::Handshake));
	UTEST_TRUE_EXPR(Result.WinnerFamily.IsSet() && Result.WinnerFamily.GetValue() == WinnerFamily);
	// The winner's handshake time is two of its legs through the fake.
	UTEST_TRUE_EXPR(Result.WinnerHandshakeRttSeconds.IsSet());
	UTEST_TRUE_EXPR(Result.WinnerHandshakeRttSeconds.GetValue() >= 2.0 * WinnerDelaySeconds);
	UTEST_TRUE_EXPR(Result.WinnerHandshakeRttSeconds.GetValue() <= 2.0 * (WinnerDelaySeconds + LegOverheadSeconds));
	// The table's preference applies only to a race of both families with nothing measured.
	UTEST_EQUAL_EXPR(Result.FamilyHint.IsSet(), bFamilyHint);
	// An ICMP error dropped the lone candidate, which then answered its first send before a resend.
	UTEST_EQUAL_EXPR(Result.HardFailures, bAnswerAfterUnreachable ? 1 : 0);
	if (bSingleFamily)
	{
		// A race of one candidate: no other family took part, so none lost.
		UTEST_FALSE_EXPR(Result.IPv6Address.IsValid());
		UTEST_FALSE_EXPR(Result.LosingFamilyHandshakeRttSeconds.IsSet());
		UTEST_FALSE_EXPR(Table.IsDemoted(*HostIPv6, Now));
	}
	else if (bFamilyHint)
	{
		// IPv4 led on the hint and won: the IPv6 candidate was not the lead family's, so its silence demotes nothing (FAddressRace::Tick).
		UTEST_TRUE_EXPR(Result.FamilyHint.GetValue() == EAddressFamily::IPv4);
		UTEST_TRUE_EXPR(Result.IPv6Address.IsValid() && !Table.IsDemoted(*Result.IPv6Address, Now));
	}
	else if (bLosingFamilyRtt)
	{
		// The IPv6 answer arrived within the grace period: timed at its two legs, and not demoted (NetAddressResolution.cpp FinishRace).
		UTEST_TRUE_EXPR(Result.LosingFamilyHandshakeRttSeconds.IsSet());
		UTEST_TRUE_EXPR(Result.LosingFamilyHandshakeRttSeconds.GetValue() >= 2.0 * IPv6DelaySeconds);
		UTEST_TRUE_EXPR(Result.LosingFamilyHandshakeRttSeconds.GetValue() <= 2.0 * (IPv6DelaySeconds + LegOverheadSeconds));
		UTEST_TRUE_EXPR(Result.IPv6Address.IsValid() && !Table.IsDemoted(*Result.IPv6Address, Now));
	}
	else if (bLostLeadDatagram)
	{
		// The lead's first datagram was lost and the race sent it another at the end of the grace period; the answer to that arrived within the
		// second one, so the lead is not demoted, and an answer to a resend yields no RTT (FAddressRace::Tick).
		UTEST_FALSE_EXPR(Result.LosingFamilyHandshakeRttSeconds.IsSet());
		UTEST_TRUE_EXPR(Result.IPv6Address.IsValid() && !Table.IsDemoted(*Result.IPv6Address, Now));
	}
	else if (bDemotedCandidate)
	{
		// The demoted IPv6 candidate went last and lost on attempt order; the race times its answer within the grace period, which restores it
		// (NetAddressResolution.cpp FinishRace).
		UTEST_TRUE_EXPR(Result.LosingFamilyHandshakeRttSeconds.IsSet());
		UTEST_TRUE_EXPR(Result.IPv6Address.IsValid() && !Table.IsDemoted(*Result.IPv6Address, Now));
		UTEST_FALSE_EXPR(Table.IsDemoted(*HostIPv4, Now));
	}
	else if (bIPv6Wins)
	{
		// IPv6 led and won: the IPv4 candidate was not the lead family's, so its silence demotes nothing (FAddressRace::Tick).
		UTEST_FALSE_EXPR(Result.LosingFamilyHandshakeRttSeconds.IsSet());
		UTEST_TRUE_EXPR(Result.IPv4Address.IsValid() && !Table.IsDemoted(*Result.IPv4Address, Now));
	}
	else
	{
		// The IPv6 candidate was still unanswered when the second grace period ended: the table demotes it and the next race to this server sends
		// it last.
		UTEST_TRUE_EXPR(bLeadRetried);
		UTEST_TRUE_EXPR(Result.IPv6Address.IsValid() && Table.IsDemoted(*Result.IPv6Address, Now));
	}
	if (bWrongSourceDatagram)
	{
		// The stranger's datagram arrived first and the handshake time asserted above is the server's. The connection's traffic from here on need
		// not be slow.
		SocketSubsystem->DeliveryDelaySecondsByProtocol.Add(FNetworkProtocolTypes::IPv4, 0.005);
	}

	if (Parameters == TEXT("HostList") || bIPv6Wins)
	{
		// The driver's counters record the same outcome (NetAddressResolution.cpp RecordMetrics, ApplyRaceEvents).
		UNetworkMetricsDatabase* const Metrics = ClientDriver->GetMetrics();
		UTEST_NOT_NULL_EXPR(Metrics);
		auto Count = [Metrics](const EMetric Metric) { return static_cast<int32>(Metrics->GetInt(GetMetricName(Metric))); };
		UTEST_EQUAL_EXPR(Count(EMetric::IPv4Wins), bIPv6Wins ? 0 : 1);
		UTEST_EQUAL_EXPR(Count(EMetric::IPv6Wins), bIPv6Wins ? 1 : 0);
		UTEST_EQUAL_EXPR(Count(EMetric::HandshakeMode), 1);
		UTEST_EQUAL_EXPR(Count(EMetric::TableMode), 0);
		UTEST_EQUAL_EXPR(Count(EMetric::Demotions), bIPv6Wins ? 0 : 1);
		UTEST_EQUAL_EXPR(Count(EMetric::HardFailures), 0);
		UTEST_EQUAL_EXPR(Count(EMetric::AllFailed), 0);
	}

	// The winner's socket became the driver's: the driver reports the socket's address, of the winning family, as its own.
	{
		FSocket* const WinnerSocket = ClientConnection->GetSocket();
		UTEST_NOT_NULL_EXPR(WinnerSocket);
		TSharedRef<FInternetAddr> WinnerSocketAddress = SocketSubsystem->CreateInternetAddr();
		WinnerSocket->GetAddress(*WinnerSocketAddress);
		UTEST_TRUE_EXPR(WinnerSocketAddress->IsValid());
		UTEST_TRUE_EXPR(WinnerSocketAddress->GetProtocolType() == WinnerProtocol);
		UTEST_EQUAL_EXPR(ClientDriver->LowLevelGetNetworkNumber(), WinnerSocketAddress->ToString(true));
	}

	// The host creates a connection per answered challenge, so a second one would mean the loser's challenge was answered too. The loser's
	// request is still in the fake's delayed queue, and the host's challenge back follows it there; a lead retried at the end of the grace period
	// adds a second request and challenge. Each pass waits for the queue to drain and gives its reader a tick; the passes outnumber the legs.
	const int32 LoserLegs = bLeadRetried ? 4 : 2;
	for (int32 Leg = 0; Leg < LoserLegs; ++Leg)
	{
		const int32 LegTicks = TickUntil(TicksFor(LoserLegs * LoserDelaySeconds) + MarginTicks,
			[SocketSubsystem, LoserProtocol]() { return SocketSubsystem->NumDelayedPackets(LoserProtocol) == 0; });
		AddInfo(FString::Printf(TEXT("%s leg %d delivered after %d ticks"), *LoserProtocol.ToString(), Leg, LegTicks));
		UTEST_NOT_EQUAL_EXPR(LegTicks, static_cast<int32>(INDEX_NONE));
		UTEST_TRUE_EXPR(TickWorld());
		UTEST_TRUE_EXPR(TickWorld());
	}
	UNetDriver* HostNetDriver = GEngine->FindNamedNetDriver(World, BeaconHost->GetNetDriverName());
	UTEST_NOT_NULL_EXPR(HostNetDriver);
	UTEST_EQUAL_EXPR(HostNetDriver->ClientConnections.Num(), 1);

	if (Parameters == TEXT("HostList"))
	{
		// Once a StatPeriod of driver time has passed, the connection pushes its round-trip minimum for the winner, dated by the platform clock
		// its tracker runs on (UIpConnection::PushMinRttToTable).
		UTEST_TRUE_EXPR(Result.IPv4Address.IsValid());
		const int32 PushTicks = TickUntil(TicksFor(ClientConnection->StatPeriod) + MarginTicks,
			[&Table, &Result]() { return Table.GetMinRtt(*Result.IPv4Address, FPlatformTime::Seconds()).IsSet(); });
		AddInfo(FString::Printf(TEXT("Minimum pushed after %d ticks"), PushTicks));
		UTEST_NOT_EQUAL_EXPR(PushTicks, static_cast<int32>(INDEX_NONE));
	}

	if (bLiteral)
	{
		// The address is final, so the driver can recreate its socket.
		UTEST_TRUE_EXPR(ClientDriver->RecreateSocket() == UE::Net::ERecreateSocketResult::BeganRecreate);
	}

	if (bReceiveThread)
	{
		// Outside a tick, DestroyBeacon destroys the driver at once, waiting for its receive thread to return.
		BeaconClient->DestroyBeacon();
		BeaconClient = nullptr;
		UTEST_TRUE_EXPR(GEngine->FindNamedNetDriver(World, ClientNetDriverName) == nullptr);
		UTEST_EQUAL_EXPR(ThreadStartCounter->Count(), 1);
		UTEST_EQUAL_EXPR(ThreadReturnCounter->Count(), 1);
	}

	return true;
}

#endif /* WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR */
