// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Includes
#include "NetAddressResolution.h"
#include "IpConnection.h"
#include "IpNetDriver.h"
#include "Net/NetworkMetricsDatabase.h"
#include "Sockets.h"
#include "Async/Async.h"
#include "Misc/StringBuilder.h"
#include "String/Numeric.h"
#include "Trace/Trace.inl"

// Stats
DECLARE_CYCLE_STAT(TEXT("IpConnection Address Synthesis"), STAT_IpConnection_AddressSynthesis, STATGROUP_Net);


// CVars
static bool GNumericIPSyncResolve = true;

static FAutoConsoleVariableRef CVarNetNumericIPSyncResolve(
	TEXT("net.NumericIPSyncResolve"),
	GNumericIPSyncResolve,
	TEXT("When true (default), InitConnect resolves address literals synchronously, ")
	TEXT("avoiding the 1-frame async delay that can compound with frame hitches. ")
	TEXT("When false, lone literals resolve through GetAddressInfoAsync; host lists always resolve synchronously."));

static float GAddressSelectionCADSeconds = 0.010f;
static FAutoConsoleVariableRef CVarAddressSelectionCAD(
	TEXT("net.AddressSelection.ConnectionAttemptDelay"),
	GAddressSelectionCADSeconds,
	TEXT("At least this long between starting handshake attempts to successive server addresses, in seconds; attempts start one per ")
	TEXT("connection tick, so a longer frame sets the stagger. Clamped to [0.01, 2]; 10 ms is RFC 8305's floor, safe for a few small handshake ")
	TEXT("datagrams."));

static float GAddressSelectionTableCADSeconds = 0.250f;
static FAutoConsoleVariableRef CVarAddressSelectionTableCAD(
	TEXT("net.AddressSelection.TableConnectionAttemptDelay"),
	GAddressSelectionTableCADSeconds,
	TEXT("ConnectionAttemptDelay for a race whose candidates the RTT table all knows, measured or demoted (Table mode), in seconds; RFC 8305's ")
	TEXT("recommended 250 ms. A lead whose round-trip time is under this answers before the second attempt is due, so the server sees one ")
	TEXT("handshake per connect and the connection loses no time; a dead lead costs this long. Clamped to [0.01, 2]."));

static float GAddressSelectionCADMultiplier = 2.0f;
static FAutoConsoleVariableRef CVarAddressSelectionCADMultiplier(
	TEXT("net.AddressSelection.ConnectionAttemptDelayMultiplier"),
	GAddressSelectionCADMultiplier,
	TEXT("Multiplies ConnectionAttemptDelay for each attempt in flight beyond the first, so later addresses wait longer while earlier ones are unanswered; 1 keeps a constant stagger. Clamped to [1, 8]."));

static float GAddressSelectionGraceSeconds = 0.200f;
static FAutoConsoleVariableRef CVarAddressSelectionGrace(
	TEXT("net.AddressSelection.GracePeriod"),
	GAddressSelectionGraceSeconds,
	TEXT("Seconds the losing candidates stay open after the win so late answers can be timed; a silent leading-family candidate is sent to once more and gets a second period. Clamped to [ConnectionAttemptDelay + 0.035, 5]."));

static int32 GAddressSelectionMaxAddressesPerFamily = 4;
static FAutoConsoleVariableRef CVarAddressSelectionMaxAddressesPerFamily(
	TEXT("net.AddressSelection.MaxAddressesPerFamily"),
	GAddressSelectionMaxAddressesPerFamily,
	TEXT("How many of a server's advertised addresses of each family join the race, in advertised order."));

namespace UE::Net::Private
{

static bool IsNumericIPv4Address(const FString& Host);

#if WITH_DEV_AUTOMATION_TESTS
double (*GRaceClock)() = nullptr;

void SetRaceClock(double (*InNow)())
{
	GRaceClock = InNow;
}
#endif

/**
 * Adds Address unless the list has its endpoint already: the native form of an IPv4 address replaces its mapped form; of the two loopbacks, or the
 * two any-addresses, the first added stays.
 */
static void AddUniqueEndpoint(TArray<TSharedRef<FInternetAddr>>& Addresses, const TSharedRef<FInternetAddr>& Address)
{
	// The same link-local address on two interfaces is two endpoints.
	TSharedRef<FInternetAddr>* Known = Addresses.FindByPredicate([&Address](const TSharedRef<FInternetAddr>& K)
	{
		return K->CompareEndpoints(*Address) && K->GetScopeId() == Address->GetScopeId();
	});
	if (Known == nullptr)
	{
		Addresses.Add(Address);
	}
	else if (Address->GetProtocolType() == FNetworkProtocolTypes::IPv4 && FInternetAddr::IsIPv4Mapped((*Known)->ViewRawAddress()))
	{
		*Known = Address;
	}
}

/** Resolves the URL's host entries, in order, keeping each entry's port. */
static TArray<TSharedRef<FInternetAddr>> ResolveHostEntries(ISocketSubsystem& SocketSubsystem, const FURL& ConnectURL)
{
	TArray<TSharedRef<FInternetAddr>> Addresses;
	const TArray<UE::Net::FHostPort> Entries = ConnectURL.GetHostEntries();
	for (const UE::Net::FHostPort& Entry : Entries)
	{
		// GetAddressFromString parses IPv6 literals, zones kept: the lookup below (getaddrinfo with AI_ADDRCONFIG) drops a link-local literal on a
		// host with no other IPv6 address. IPv4 literals go through the lookup: on an IPv6-only network with NAT64, the resolver synthesizes the IPv6
		// addresses that reach them (NAT64 address synthesis, RFC 8305 § 7.1). Hostnames cost a blocking lookup.
		TArray<TSharedRef<FInternetAddr>> Resolved;
		const TSharedPtr<FInternetAddr> Literal = Entry.Host.Contains(TEXT(":")) ? SocketSubsystem.GetAddressFromString(Entry.Host) : nullptr;
		if (Literal.IsValid())
		{
			Resolved.Add(Literal.ToSharedRef());
		}
		else
		{
			UE_CLOGF(Entries.Num() > 1 && !IsNumericIPv4Address(Entry.Host), LogNet, Warning, "AddressResolution: host list entry '%ls' is not an address literal; resolving it synchronously on the game thread", *Entry.Host);
			const FAddressInfoResult Result = SocketSubsystem.GetAddressInfo(*Entry.Host, *WriteToString<8>(Entry.Port),
				EAddressInfoFlags::AllResultsWithMapping | EAddressInfoFlags::OnlyUsableAddresses, NAME_None, ESocketType::SOCKTYPE_Datagram);
			if (Result.ReturnCode != SE_NO_ERROR)
			{
				UE_LOGF(LogNet, Verbose, "AddressResolution: could not resolve '%ls': %ls", *Entry.Host, SocketSubsystem.GetSocketError(Result.ReturnCode));
				continue;
			}
			for (const FAddressInfoResultData& Data : Result.Results)
			{
				Resolved.Add(Data.Address->Clone());
			}
		}
		for (const TSharedRef<FInternetAddr>& Address : Resolved)
		{
			Address->SetPort(Entry.Port);
			// A hostname entry can resolve to an address another entry already named.
			AddUniqueEndpoint(Addresses, Address);
		}
	}
	return Addresses;
}

/** Lightweight check for standard dotted-decimal IPv4 addresses (e.g., "10.0.0.1").
 *  Only matches the canonical 4-octet form. Shorthand forms like "127.1" are
 *  intentionally not matched and fall through to the async resolution path. */
static bool IsNumericIPv4Address(const FString& Host)
{
	TArray<FString> Tokens;

	if (Host.ParseIntoArray(Tokens, TEXT("."), false) == 4)
	{
		for (const FString& Token : Tokens)
		{
			if (!UE::String::IsNumericOnlyDigits(Token))
			{
				return false;
			}

			const int32 Octet = FCString::Atoi(*Token);
			if (Octet < 0 || Octet > MAX_uint8)
			{
				return false;
			}
		}

		return true;
	}

	return false;
}

/**
 * FNetDriverAddressResolution
 */

bool FNetDriverAddressResolution::InitBindSockets(FCreateAndBindSocketFunc InCreateAndBindSocketFunc, EInitBindSocketsFlags Flags,
													ISocketSubsystem* SocketSubsystem, FString& Error)
{
	CreateAndBindSocketFunc = MoveTemp(InCreateAndBindSocketFunc);
	bFixedPort = EnumHasAnyFlags(Flags, EInitBindSocketsFlags::FixedPort);
	TArray<TSharedRef<FInternetAddr>> BindAddresses = SocketSubsystem->GetLocalBindAddresses();

	// Handle potentially empty arrays
	if (BindAddresses.Num() == 0)
	{
		Error = TEXT("No binding addresses could be found or grabbed for this platform! Sockets could not be created!");
		return false;
	}

	// Create sockets for every bind address
	for (TSharedRef<FInternetAddr>& BindAddr : BindAddresses)
	{
		FUniqueSocket NewSocket = CreateAndBindSocketFunc(BindAddr, Error);

		if (NewSocket.IsValid())
		{
			UE_LOGF(LogNet, Log, "Created socket for bind address: %ls", ToCStr(BindAddr->ToString(true)));

			BoundSockets.Emplace(NewSocket.Release(), FSocketDeleter(NewSocket.GetDeleter()));
		}
		else
		{
			UE_LOGF(LogNet, Warning, "Could not create socket for bind address %ls, got error %ls", ToCStr(BindAddr->ToString(false)),
					ToCStr(Error));

			Error = TEXT("");

			continue;
		}

		// Servers should only have one socket that they bind on in our code.
		if (EnumHasAnyFlags(Flags, EInitBindSocketsFlags::Server))
		{
			break;
		}
	}

	if (!Error.IsEmpty() || BoundSockets.Num() == 0)
	{
		UE_LOGF(LogNet, Warning, "Encountered an error while creating sockets for the bind addresses. %ls", *Error);
		
		// Make sure to destroy all sockets that we don't end up using.
		BoundSockets.Reset();

		return false;
	}

	return true;
}

bool FNetDriverAddressResolution::InitConnect(UNetConnection* ServerConnection, ISocketSubsystem* SocketSubsystem, const FSocket* ActiveSocket,
												const FURL& ConnectURL, const bool bInDriverReadsBindSockets)
{
	UIpConnection* IPConnection = CastChecked<UIpConnection>(ServerConnection);
	bDriverReadsBindSockets = bInDriverReadsBindSockets;

	if (!IPConnection->Resolver->IsAddressResolutionEnabled())
	{
		// Clean up any potential multiple sockets we have created when resolution was disabled.
		// InitBase could have created multiple sockets and if so, we'll want to clean them up.
		for (int32 SockIdx=BoundSockets.Num()-1; SockIdx >= 0; SockIdx--)
		{
			if (BoundSockets[SockIdx].Get() != ActiveSocket)
			{
				BoundSockets.RemoveAt(SockIdx);
			}
		}
		return true;
	}

	IPConnection->Resolver->BindSockets = MoveTemp(BoundSockets);

	const bool bLiteral = IsNumericIPv4Address(ConnectURL.Host) || ConnectURL.Host.Contains(TEXT(":"));
	const TCHAR* AddressType = ConnectURL.HasHostList() ? TEXT("HostList") : bLiteral ? TEXT("Literal") : TEXT("Hostname");
	UE_LOGF(LogNet, Log, "AddressResolution: Begin [Host=%ls] [Port=%d] [Type=%ls]", *ConnectURL.Host, ConnectURL.Port, AddressType);

	// Literals and host lists resolve synchronously (ResolveHostEntries): a frame's delay here compounds with frame hitches (GC, asset loading) on
	// the DeferredRetry frame.
	if (ConnectURL.HasHostList() || (bLiteral && GNumericIPSyncResolve))
	{
		return IPConnection->Resolver->StartRace(IPConnection, ResolveHostEntries(*SocketSubsystem, ConnectURL), ConnectURL.Host, CreateAndBindSocketFunc,
			bRetrieveTimestamp, bDriverReadsBindSockets, bFixedPort, RaceClockNow());
	}

	// Hostname lookups run on a worker thread. The race starts on the game thread on a later tick, where the connection is not mid-tick; a connection
	// closed meanwhile races nothing. The driver owns this resolver, so the driver check covers the capture of this.
	auto OnResolved = [this, SafeConnectionPtr = TWeakObjectPtr<UIpConnection>(IPConnection), SafeDriverPtr = TWeakObjectPtr<UNetDriver>(IPConnection->Driver),
		Host = ConnectURL.Host](const FAddressInfoResult& Results)
	{
		UIpConnection* Connection = SafeConnectionPtr.Get();
		if (Connection == nullptr || !SafeDriverPtr.IsValid() || Connection->Driver == nullptr || Connection->GetConnectionState() == USOCK_Closed)
		{
			UE_LOGF(LogNet, Log, "AddressResolution: the connection to %ls is gone, dropping the lookup results", *Host);
			return;
		}
		// Some platforms return SE_NO_ERROR with zero results.
		if (Results.ReturnCode != SE_NO_ERROR || Results.Results.IsEmpty())
		{
			UE_LOGF(LogNet, Warning, "AddressResolution: Result [Host=%ls] [FAILED] [Error=%d]", *Results.QueryHostName, static_cast<int32>(Results.ReturnCode));
			Connection->Resolver->ResolutionState = EAddressResolutionState::Error;
			Connection->Close(ENetCloseResult::AddressResolutionFailed);
			return;
		}
		TArray<TSharedRef<FInternetAddr>> Addresses;
		for (const FAddressInfoResultData& Result : Results.Results)
		{
			AddUniqueEndpoint(Addresses, Result.Address);
		}
		Connection->Resolver->StartRace(Connection, MoveTemp(Addresses), Host, CreateAndBindSocketFunc, bRetrieveTimestamp, bDriverReadsBindSockets, bFixedPort,
			RaceClockNow());
	};
	SocketSubsystem->GetAddressInfoAsync([OnResolved = MoveTemp(OnResolved)](FAddressInfoResult Results)
	{
		AsyncTask(ENamedThreads::GameThread, [OnResolved, Results = MoveTemp(Results)]() { OnResolved(Results); });
	}, *ConnectURL.Host, *WriteToString<8>(ConnectURL.Port), EAddressInfoFlags::AllResultsWithMapping | EAddressInfoFlags::OnlyUsableAddresses, NAME_None,
		ESocketType::SOCKTYPE_Datagram);

	return true;
}

void FNetDriverAddressResolution::SetRetrieveTimestamp(bool bInRetrieveTimestamp)
{
	bRetrieveTimestamp = bInRetrieveTimestamp;
	for (TSharedPtr<FSocket>& CurSocket : BoundSockets)
	{
		CurSocket->SetRetrieveTimestamp(bInRetrieveTimestamp);
	}
}

FNetConnectionAddressResolution* FNetDriverAddressResolution::GetConnectionResolver(UIpConnection* Connection)
{
	return Connection != nullptr ? Connection->Resolver.Get() : nullptr;
}


/**
 * FNetConnectionAddressResolution
 */

bool FNetConnectionAddressResolution::InitLocalConnection(ISocketSubsystem* SocketSubsystem, FSocket* InSocket, const FURL& InURL)
{
	bool bValidInit = true;

	// If resolution is disabled, fall back to address synthesis
	if (!IsAddressResolutionEnabled())
	{
		// Figure out IP address from the host URL
		bValidInit = false;

		// Without resolution there is no race: the first entry without a colon (an IPv4 literal or a hostname) stands for the URL's entries,
		// else the first entry.
		const TArray<UE::Net::FHostPort> Entries = InURL.GetHostEntries();
		const UE::Net::FHostPort* Entry = Entries.FindByPredicate([](const UE::Net::FHostPort& Candidate) { return !Candidate.Host.Contains(TEXT(":")); });
		if (Entry == nullptr && !Entries.IsEmpty())
		{
			Entry = &Entries[0];
		}
		const FString Host = Entry ? Entry->Host : InURL.Host;
		const int32 Port = Entry ? Entry->Port : InURL.Port;

		// Get numerical address directly.
		RemoteAddr = SocketSubsystem->CreateInternetAddr();
		RemoteAddr->SetIp(*Host, bValidInit);

		// If the protocols do not match, attempt to synthesize the address so they do.
		FName SocketProtocol = InSocket->GetProtocol();

		if ((bValidInit && SocketProtocol != RemoteAddr->GetProtocolType()) || !bValidInit)
		{
			SCOPE_CYCLE_COUNTER(STAT_IpConnection_AddressSynthesis);

			// We want to use GAI to create the address with the correct protocol.
			const FAddressInfoResult MapRequest = SocketSubsystem->GetAddressInfo(*Host, nullptr,
				EAddressInfoFlags::AllResultsWithMapping | EAddressInfoFlags::OnlyUsableAddresses, SocketProtocol);

			// Set the remote addr provided we have information.
			if (MapRequest.ReturnCode == SE_NO_ERROR && MapRequest.Results.Num() > 0)
			{
				RemoteAddr = MapRequest.Results[0].Address->Clone();
				bValidInit = true;
			}
			else
			{
				UE_LOGF(LogNet, Warning, "IpConnection::InitConnection: Address protocols do not match and cannot be synthesized to a "
					"similar address, this will likely lead to issues!");
			}
		}
		if (RemoteAddr->IsPortValid(Port))
		{
			RemoteAddr->SetPort(Port);
		}

		if (!bValidInit)
		{
			UE_LOGF(LogNet, Verbose, "IpConnection::InitConnection: Unable to resolve %ls", ToCStr(Host));
		}
	}

	return bValidInit;
}

void FNetConnectionAddressResolution::CleanupResolutionSockets()
{
	if (IsAddressResolutionEnabled())
	{
		ResolutionSocket.Reset();
		BindSockets.Reset();
	}
}

void FNetConnectionAddressResolution::ShutdownBindSocketReads()
{
	for (const TSharedPtr<FSocket>& Socket : BindSockets)
	{
		if (Socket.IsValid() && Socket != ResolutionSocket)
		{
			Socket->Shutdown(ESocketShutdownMode::Read);
		}
	}
}

TSharedPtr<FSocket> FNetConnectionAddressResolution::FindBindSocket(const FName Protocol) const
{
	const TSharedPtr<FSocket>* Found = BindSockets.FindByPredicate([Protocol](const TSharedPtr<FSocket>& S) { return S->GetProtocol() == Protocol; });
	return Found != nullptr ? *Found : nullptr;
}

TArray<TSharedRef<FInternetAddr>> FNetConnectionAddressResolution::SelectRaceAddresses(ISocketSubsystem& SocketSubsystem,
	const TArray<TSharedRef<FInternetAddr>>& InAddresses) const
{
	// Skip addresses of a family without a local socket (net.DisableIPv6=1) and cap each family. A link-local address is expanded to its
	// per-interface copies after the cap: they are one server, not several.
	TArray<TSharedRef<FInternetAddr>> Addresses;
	int32 NumPerFamily[2] = { 0, 0 };
	for (const TSharedRef<FInternetAddr>& InAddress : InAddresses)
	{
		// Convert IPv4-mapped IPv6 addresses to IPv4. The client's IPv6 socket can be restricted to IPv6, and such a socket cannot send to an
		// IPv4-mapped address.
		const TSharedRef<FInternetAddr> Address = UE::Net::AddressSelection::UnmapIPv4(SocketSubsystem, InAddress);
		int32& Count = NumPerFamily[Address->GetProtocolType() == FNetworkProtocolTypes::IPv6 ? 1 : 0];
		if (!FindBindSocket(Address->GetProtocolType()).IsValid())
		{
			continue;
		}
		if (Count >= FMath::Max(1, GAddressSelectionMaxAddressesPerFamily))
		{
			UE_LOGF(LogNet, Verbose, "AddressSelection: %ls is beyond net.AddressSelection.MaxAddressesPerFamily, not raced",
				*Address->ToString(true));
			continue;
		}
		++Count;
		Addresses.Add(Address);
	}
	UE::Net::AddressSelection::ExpandLinkLocalScopes(SocketSubsystem, Addresses);
	// Bounds the sockets a race opens, whatever the list and the expansion produced.
	if (Addresses.Num() > UE::Net::MaxHostListEntries)
	{
		Addresses.RemoveAt(UE::Net::MaxHostListEntries, Addresses.Num() - UE::Net::MaxHostListEntries);
	}
	return Addresses;
}

bool FNetConnectionAddressResolution::StartRace(UIpConnection* Connection, TArray<TSharedRef<FInternetAddr>> InAddresses, const FString& HostLabel,
	const FCreateAndBindSocketFunc& CreateAndBindSocket, const bool bRetrieveTimestamp, const bool bInDriverReadsBindSockets, const bool bFixedPort,
	const double Now)
{
	using namespace UE::Net::AddressSelection;

	RaceSocketSubsystem = Connection->Driver->GetSocketSubsystem();
	bDriverReadsBindSockets = bInDriverReadsBindSockets;
	TArray<FRaceCandidate> Candidates;
	RaceCandidates.Reset();

	TArray<TSharedRef<FInternetAddr>> Addresses = SelectRaceAddresses(*RaceSocketSubsystem, InAddresses);
	if (Addresses.IsEmpty())
	{
		UE_LOGF(LogNet, Warning, "AddressSelection: no usable address for %ls", *HostLabel);
		ResolutionState = EAddressResolutionState::Error;
		Connection->Close(ENetCloseResult::AddressResolutionFailed);
		return false;
	}
	if (!Connection->StatelessConnectComponent.IsValid())
	{
		// Without a handshake (-NoPacketHandler, non-shipping builds) a race has no packet to send to each address.
		UE_LOGF(LogNet, Log, "AddressSelection: no stateless handshake, not racing %ls", *HostLabel);
		return ConnectWithoutRace(Connection, Addresses, HostLabel, Now);
	}
	if (bFixedPort && bDriverReadsBindSockets)
	{
		// A receive thread reads the driver's sockets, so a race needs sockets of its own, which a fixed port does not offer.
		UE_LOGF(LogNet, Log, "AddressSelection: fixed client port with a receive thread, not racing %ls", *HostLabel);
		return ConnectWithoutRace(Connection, Addresses, HostLabel, Now);
	}

	for (const TSharedRef<FInternetAddr>& Address : Addresses)
	{
		const FName Protocol = Address->GetProtocolType();

		// A family's first candidate uses the driver's bind socket, so a lone candidate keeps the port the driver bound. When a receive thread reads
		// that socket, and for later candidates of the family, the race binds its own socket at the bind socket's address in the client port range,
		// so only the race reads the answers. At a fixed port the family's candidates share its bind socket; ReceiveFromCandidates tells their
		// answers apart by source.
		TSharedPtr<FSocket> Socket = FindBindSocket(Protocol);
		const bool bFirstOfFamily = !RaceCandidates.ContainsByPredicate([Protocol](const FRaceCandidateIo& Io) { return Io.Address->GetProtocolType() == Protocol; });
		if (!bFixedPort && (bDriverReadsBindSockets || !bFirstOfFamily))
		{
			TSharedRef<FInternetAddr> BindAddr = RaceSocketSubsystem->CreateInternetAddr(Protocol);
			Socket->GetAddress(*BindAddr);
			FString Error;
			FUniqueSocket NewSocket = CreateAndBindSocket(BindAddr, Error);
			if (!NewSocket.IsValid())
			{
				UE_LOGF(LogNet, Warning, "AddressSelection: no socket for %ls (%ls), candidate skipped", *Address->ToString(true), *Error);
				continue;
			}
			NewSocket->SetRetrieveTimestamp(bRetrieveTimestamp);
			Socket = TSharedPtr<FSocket>(NewSocket.Release(), FSocketDeleter(NewSocket.GetDeleter()));
		}

		FRaceCandidate& Candidate = Candidates.AddDefaulted_GetRef();
		Candidate.Id = RaceCandidates.Num();
		Candidate.Family = FamilyOf(*Address);
		RaceCandidates.Add(FRaceCandidateIo{ Address, Socket });
	}

	if (Candidates.IsEmpty())
	{
		UE_LOGF(LogNet, Warning, "AddressSelection: no socket for any address of %ls", *HostLabel);
		ResolutionState = EAddressResolutionState::Error;
		Connection->Close(ENetCloseResult::AddressResolutionFailed);
		return false;
	}

	FRaceConfig Config;
	Config.ConnectionAttemptDelaySeconds = GAddressSelectionCADSeconds;
	Config.TableConnectionAttemptDelaySeconds = GAddressSelectionTableCADSeconds;
	Config.ConnectionAttemptDelayMultiplier = GAddressSelectionCADMultiplier;
	Config.GracePeriodSeconds = GAddressSelectionGraceSeconds;

	// Measured addresses (by probes or earlier connections) go first, the lowest leading and the families alternating; the unmeasured follow,
	// led by the family of the lowest measurement so far, else the table's preferred family, else IPv6.
	const FAddressRttTable& Table = FAddressRttTable::Get();
	bool bAnyMeasured = false;
	bool bFamilyPresent[2] = { false, false };
	for (int32 Id = 0; Id < RaceCandidates.Num(); ++Id)
	{
		const FInternetAddr& Address = *RaceCandidates[Id].Address;
		Candidates[Id].TableMinRttSeconds = Table.GetMinRtt(Address, Now);
		Candidates[Id].bDemoted = Table.IsDemoted(Address, Now);
		bAnyMeasured |= Candidates[Id].TableMinRttSeconds.IsSet() && !Candidates[Id].bDemoted;
		bFamilyPresent[Candidates[Id].Family == EAddressFamily::IPv6] = true;
	}
	// The race consults the table's preferred family, and credits it with the outcome, only when there is a family to choose and no
	// measurement to choose by.
	FamilyHint = !bAnyMeasured && bFamilyPresent[0] && bFamilyPresent[1] ? Table.GetPreferredFamily(Now) : TOptional<EAddressFamily>();
	const EAddressFamily Preferred = ChoosePreferredFamily(Candidates, FamilyHint);

	Race = MakeUnique<FAddressRace>(MoveTemp(Candidates), Preferred, Config);
	ResolutionState = EAddressResolutionState::Racing;
	// Log the first send's family, which can differ from the preferred family: a demoted candidate of the lead family goes last.
	UE_LOGF(LogNet, Log, "AddressSelection: racing %d candidate(s) for %ls, %ls mode%ls, %ls first", RaceCandidates.Num(), *HostLabel,
		LexToString(Race->GetMode()), FamilyHint.IsSet() ? TEXT(" (hinted)") : TEXT(""),
		LexToString(FamilyOf(*RaceCandidates[Race->GetSendOrder()[0]].Address)));
	return true;
}

bool FNetConnectionAddressResolution::ConnectWithoutRace(UIpConnection* Connection, const TArray<TSharedRef<FInternetAddr>>& Addresses,
	const FString& HostLabel, const double Now)
{
	using namespace UE::Net::AddressSelection;

	const int32 ChosenId = ChooseUnracedAddress(Addresses, FAddressRttTable::Get(), Now);
	// Remember the address for demotion only when there was a choice. Demoting a lone address gives the next connection no other address to
	// start with.
	if (Addresses.Num() > 1)
	{
		UnracedAddress = Addresses[ChosenId];
		UnracedAt = Now;
	}
	RemoteAddr = Addresses[ChosenId];
	ResolutionSocket = FindBindSocket(RemoteAddr->GetProtocolType());
	ResolutionState = EAddressResolutionState::Done;
	UE_LOGF(LogNet, Log, "AddressSelection: connecting to %ls for %ls, one of %d address(es)", *RemoteAddr->ToString(true), *HostLabel,
		Addresses.Num());
	// AdoptResolutionSocket ends reads on the bind sockets left over, which a receive thread may still wait on, and releases them.
	Connection->AdoptResolutionSocket();
	return true;
}

void FNetConnectionAddressResolution::ApplyRaceEvents(UIpConnection* Connection, const UE::Net::AddressSelection::FRaceEvents& Events, const double Now)
{
	using namespace UE::Net::AddressSelection;
	FAddressRttTable& Table = FAddressRttTable::Get();
	for (const int32 Id : Events.Demote)
	{
		Table.Demote(*RaceCandidates[Id].Address, FirstSendAt.Get(Now), Now);
		IncrementMetric(Connection, EMetric::Demotions);
	}
}

void FNetConnectionAddressResolution::OnHandshakePacketBuilt(UIpConnection* Connection, const uint8* Data, const int32 CountBits, const double Now)
{
	const int32 CountBytes = FMath::DivideAndRoundUp(CountBits, 8);
	const bool bIsResend = !InitialPacketBytes.IsEmpty();
	InitialPacketBytes.SetNumUninitialized(CountBytes);
	FMemory::Memcpy(InitialPacketBytes.GetData(), Data, CountBytes);

	if (bIsResend)
	{
		for (const int32 Id : Race->OnResend())
		{
			SendInitialPacketTo(Id);
		}
		return;
	}

	// The first build starts the race.
	const UE::Net::AddressSelection::FRaceEvents Events = Race->Tick(Now);
	ApplyRaceEvents(Connection, Events, Now);
	FirstSendAt = Race->GetFirstSendTime();
	for (const int32 Id : Events.SendInitialPacketTo)
	{
		SendInitialPacketTo(Id);
	}
}

void FNetConnectionAddressResolution::OnCandidateHardFailure(const int32 CandidateId, const TCHAR* Event, const ESocketErrors Error)
{
	Race->OnHardFailure(CandidateId);

	// Log a candidate's first failure at Log verbosity and its later ones at Verbose. A retried candidate can fail at every resend until the
	// connection times out.
	FRaceCandidateIo& Io = RaceCandidates[CandidateId];
	const TCHAR* Outcome = TEXT("candidate dropped");
	if (!Race->HasFailed(CandidateId))
	{
		Outcome = TEXT("ignored, the candidate has answered");
	}
	else if (Race->CanReturnToRace(CandidateId))
	{
		Outcome = TEXT("candidate dropped until it answers or the next resend");
	}

	if (!Io.bHardFailureLogged)
	{
		Io.bHardFailureLogged = true;
		UE_LOGF(LogNet, Log, "AddressSelection: %ls %ls (%ls), %ls", *Io.Address->ToString(true), Event, RaceSocketSubsystem->GetSocketError(Error),
			Outcome);
	}
	else
	{
		UE_LOGF(LogNet, Verbose, "AddressSelection: %ls %ls (%ls), %ls", *Io.Address->ToString(true), Event,
			RaceSocketSubsystem->GetSocketError(Error), Outcome);
	}
}

void FNetConnectionAddressResolution::SendInitialPacketTo(const int32 CandidateId)
{
	FRaceCandidateIo& Io = RaceCandidates[CandidateId];
	if (Race->HasFailed(CandidateId) || !Io.Socket.IsValid())
	{
		return;
	}
	int32 BytesSent = 0;
	if (Io.Socket->SendTo(InitialPacketBytes.GetData(), InitialPacketBytes.Num(), BytesSent, *Io.Address))
	{
		Io.bSent = true;
	}
	else
	{
		const ESocketErrors Error = RaceSocketSubsystem->GetLastErrorCode();
		if (Error != SE_EWOULDBLOCK)
		{
			OnCandidateHardFailure(CandidateId, TEXT("send failed"), Error);
		}
	}
}

void FNetConnectionAddressResolution::ReceiveFromCandidates(const double Now)
{
	uint8 Buffer[MAX_PACKET_SIZE];
	TArray<int32, TInlineAllocator<4>> Answered;
	TSharedRef<FInternetAddr> From = RaceSocketSubsystem->CreateInternetAddr();

	// Read a dropped candidate's socket and count its challenge while the candidate can return to the race. A challenge can arrive after the
	// ICMP error that dropped the candidate.
	const auto IsOutOfRace = [this](const int32 Id) { return Race->HasFailed(Id) && !Race->CanReturnToRace(Id); };

	const TSharedPtr<FSocket> WinnerSocket = Race->GetWinner().IsSet() ? RaceCandidates[Race->GetWinner().GetValue()].Socket : nullptr;
	TArray<const FSocket*, TInlineAllocator<4>> ReadSockets;
	for (int32 Id = 0; Id < RaceCandidates.Num(); ++Id)
	{
		FRaceCandidateIo& Io = RaceCandidates[Id];
		// The winner's socket is the connection's now and the driver reads it; a socket candidates share is read once.
		if (IsOutOfRace(Id) || !Io.Socket.IsValid() || Io.Socket == WinnerSocket || ReadSockets.Contains(Io.Socket.Get()))
		{
			continue;
		}
		ReadSockets.Add(Io.Socket.Get());
		const bool bSharedSocket = RaceCandidates.ContainsByPredicate([&Io](const FRaceCandidateIo& Other) { return &Other != &Io && Other.Socket == Io.Socket; });

		// RecvFrom rather than HasPendingData: a pending ICMP error reports no readable bytes, and only the read surfaces it. The sockets are
		// non-blocking.
		// Bounded per tick so a flood at a candidate's port cannot hold the game thread.
		constexpr int32 MaxReadsPerTick = 32;
		ESocketErrors Unreachable = SE_NO_ERROR;
		for (int32 Reads = 0; Reads < MaxReadsPerTick; ++Reads)
		{
			int32 BytesRead = 0;
			if (!Io.Socket->RecvFrom(Buffer, sizeof(Buffer), BytesRead, *From))
			{
				const ESocketErrors Error = RaceSocketSubsystem->GetLastErrorCode();
				if (Error == SE_ECONNRESET || Error == SE_ECONNREFUSED || Error == SE_UDP_ERR_PORT_UNREACH || Error == SE_EHOSTUNREACH || Error == SE_ENETUNREACH)
				{
					// Read on: an answer queued with the error (a send reached the port before the server bound it, the resend after) proves the
					// address reachable.
					Unreachable = Error;
					continue;
				}
				// Nothing more to read, or an error the race's timers will absorb.
				break;
			}
			// The datagram belongs to whichever candidate of this socket it came from.
			// The same link-local address on two interfaces is two candidates.
			const int32 AnsweredId = RaceCandidates.IndexOfByPredicate([&Io, &From](const FRaceCandidateIo& Other)
			{
				const uint32 ScopeId = Other.Address->GetScopeId();
				return Other.Socket == Io.Socket && From->CompareEndpoints(*Other.Address) && (ScopeId == 0 || ScopeId == From->GetScopeId());
			});
			if (BytesRead > 0 && AnsweredId != INDEX_NONE && !IsOutOfRace(AnsweredId))
			{
				Answered.AddUnique(AnsweredId);
				RaceCandidates[AnsweredId].LatestDatagram.SetNumUninitialized(BytesRead);
				FMemory::Memcpy(RaceCandidates[AnsweredId].LatestDatagram.GetData(), Buffer, BytesRead);
			}
		}
		// Report the error for a candidate that has its own socket, that the race has sent to, and that is still in the race. An ICMP error on
		// a shared socket names no candidate, and an ICMP error answers a datagram that the socket sent.
		if (Unreachable != SE_NO_ERROR && !bSharedSocket && !Answered.Contains(Id) && !Race->HasFailed(Id) && Io.bSent)
		{
			// Drop the candidate without demoting it. An ICMP error is a datagram anyone who knows the ports can send, and a demotion sends the
			// candidate's family last for DemotionSeconds. Connections to a server with a dead address of one family therefore race in Handshake
			// mode each time, at the cost of that candidate's send.
			OnCandidateHardFailure(Id, TEXT("unreachable"), Unreachable);
		}
	}

	// Report answers read in the same tick in attempt order: they are indistinguishable in time, and attempt order takes the tie.
	for (const int32 Id : Race->GetSendOrder())
	{
		if (Answered.Contains(Id))
		{
			Race->OnAnswer(Id, Now);
		}
	}
}

void FNetConnectionAddressResolution::EndAddressSelection(UIpConnection* Connection)
{
	using namespace UE::Net::AddressSelection;

	if (UnracedAddress.IsValid())
	{
		// Demote the address so that the next connection to this server starts with another. Only a timeout demotes: a socket error can come
		// from an ICMP error, which is a datagram anyone who knows the ports can send.
		if (bConnectionTimedOut && bPacketSent && Connection->GetInTotalHandlerPackets() == 0)
		{
			FAddressRttTable::Get().Demote(*UnracedAddress, UnracedAt, RaceClockNow());
			IncrementMetric(Connection, EMetric::Demotions);
		}
		UnracedAddress.Reset();
	}
	if (!Race.IsValid())
	{
		return;
	}
	if (Race->GetWinner().IsSet())
	{
		// The winner is known: record it, even though the grace period was cut short.
		FinishRace(Connection, /*bAbandoned*/ true);
	}
	else if (!InitialPacketBytes.IsEmpty())
	{
		// The connection closed, by its timeout or by the game, while candidates were unanswered: record a race without a winner.
		ResolutionState = EAddressResolutionState::Error;
		FinishRace(Connection, /*bAbandoned*/ true);
	}
	else
	{
		// The connection closed before the race sent anything: nothing to record.
		ResetRace();
		ResolutionState = EAddressResolutionState::Error;
	}
}

TOptional<TArray<uint8>> FNetConnectionAddressResolution::TickRace(UIpConnection* Connection, const double Now)
{
	using namespace UE::Net::AddressSelection;
	TOptional<TArray<uint8>> WinnerChallenge;
	if (!Race.IsValid() || InitialPacketBytes.IsEmpty())
	{
		// The race starts when the handshake component builds its packet, which the game may defer.
		return WinnerChallenge;
	}

	ReceiveFromCandidates(Now);
	const FRaceEvents Events = Race->Tick(Now);
	ApplyRaceEvents(Connection, Events, Now);
	for (const int32 Id : Events.SendInitialPacketTo)
	{
		SendInitialPacketTo(Id);
	}

	if (Events.Winner.IsSet())
	{
		WonAt = Race->GetWinTime();
		FRaceCandidateIo& WinnerIo = RaceCandidates[Events.Winner.GetValue()];
		RemoteAddr = WinnerIo.Address;
		ResolutionSocket = WinnerIo.Socket;
		ResolutionState = EAddressResolutionState::Done;
		WinnerChallenge = MoveTemp(WinnerIo.LatestDatagram);
	}
	else if (Race->IsLost())
	{
		ResolutionState = EAddressResolutionState::Error;
		FinishRace(Connection, /*bAbandoned*/ false);
		Connection->Close(ENetCloseResult::AddressResolutionFailed);
		return WinnerChallenge;
	}
	// The grace period ends on the winning tick when no other attempt is in flight.
	if (Events.bGracePeriodOver)
	{
		FinishRace(Connection, /*bAbandoned*/ false);
	}

	return WinnerChallenge;
}

void FNetConnectionAddressResolution::FinishRace(UIpConnection* Connection, const bool bAbandoned)
{
	using namespace UE::Net::AddressSelection;

	FAddressSelectionResult& Result = Connection->AddressSelectionResult;
	Result = FAddressSelectionResult();
	Result.bRaced = true;
	Result.Mode = Race->GetMode();
	Result.FamilyHint = FamilyHint;
	for (const int32 Id : Race->GetSendOrder())
	{
		TSharedPtr<FInternetAddr>& Slot = (FamilyOf(*RaceCandidates[Id].Address) == EAddressFamily::IPv6) ? Result.IPv6Address : Result.IPv4Address;
		if (!Slot.IsValid())
		{
			Slot = RaceCandidates[Id].Address;
		}
	}
	const double Now = RaceClockNow();
	const int32 WinnerId = Race->GetWinner().Get(INDEX_NONE);
	if (WinnerId != INDEX_NONE)
	{
		Result.WinnerFamily = FamilyOf(*RaceCandidates[WinnerId].Address);
		Result.WinnerHandshakeRttSeconds = Race->GetHandshakeRttSeconds(WinnerId);

		// Demote the copies of the winner's address on other interfaces that did not answer. A link-local address has one candidate per
		// interface, and demotion lets the next race to this server start without waiting on them. Leave a copy that had a hard failure.
		// The race stops reading a failed candidate once it has a winner, and a reply that reaches that copy afterwards goes unseen.
		const FInternetAddr& Winner = *RaceCandidates[WinnerId].Address;
		for (int32 Id = 0; Id < RaceCandidates.Num(); ++Id)
		{
			if (Id != WinnerId && !Race->HasAnswered(Id) && !Race->HadHardFailure(Id) && RaceCandidates[Id].Address->CompareEndpoints(Winner))
			{
				FAddressRttTable::Get().Demote(*RaceCandidates[Id].Address, FirstSendAt.Get(Now), Now);
				IncrementMetric(Connection, EMetric::Demotions);
			}
		}
	}
	for (int32 Id = 0; Id < RaceCandidates.Num(); ++Id)
	{
		// An answer proves the address reachable and restores it; its timing, quantized by the server's tick, stays out of the table.
		if (Race->HasAnswered(Id))
		{
			FAddressRttTable::Get().Restore(*RaceCandidates[Id].Address);
		}
		const TOptional<double> Rtt = Race->GetHandshakeRttSeconds(Id);
		if (Race->HadHardFailure(Id))
		{
			++Result.HardFailures;
		}
		if (Id == WinnerId)
		{
			continue;
		}
		if (Rtt.IsSet() && Result.WinnerFamily.IsSet() && FamilyOf(*RaceCandidates[Id].Address) != Result.WinnerFamily.GetValue()
			&& (!Result.LosingFamilyHandshakeRttSeconds.IsSet() || Rtt.GetValue() < Result.LosingFamilyHandshakeRttSeconds.GetValue()))
		{
			Result.LosingFamilyHandshakeRttSeconds = Rtt;
		}
	}

	auto Ms = [](const TOptional<double>& Seconds) { return Seconds.IsSet() ? FString::Printf(TEXT("%.1f ms"), Seconds.GetValue() * 1000.0) : FString(TEXT("n/a")); };
	if (Result.WinnerFamily.IsSet())
	{
		TOptional<double> ToWinnerSeconds;
		if (FirstSendAt.IsSet() && WonAt.IsSet())
		{
			ToWinnerSeconds = WonAt.GetValue() - FirstSendAt.GetValue();
		}
		UE_LOGF(LogNet, Log, "AddressSelection: %ls over %ls, %ls mode%ls, winner handshake RTT %ls, best other-family answer %ls, hard failures %d, "
			"winner %ls after the first send",
			*RemoteAddr->ToString(true), LexToString(Result.WinnerFamily.GetValue()), LexToString(Result.Mode),
			Result.FamilyHint.IsSet() ? TEXT(" (hinted)") : TEXT(""), *Ms(Result.WinnerHandshakeRttSeconds),
			*Ms(Result.LosingFamilyHandshakeRttSeconds), Result.HardFailures, *Ms(ToWinnerSeconds));
	}
	else if (bAbandoned)
	{
		UE_LOGF(LogNet, Log, "AddressSelection: no candidate answered before the connection closed (%d hard failures of %d), %ls mode",
			Result.HardFailures, RaceCandidates.Num(), LexToString(Result.Mode));
	}
	else
	{
		UE_LOGF(LogNet, Warning, "AddressSelection: every candidate failed (%d hard failures of %d), %ls mode", Result.HardFailures, RaceCandidates.Num(), LexToString(Result.Mode));
	}
	RecordMetrics(Connection, Result, bAbandoned);

	// The losers' sockets stay open a while so the server's late answers to them do not come back as ICMP errors; a connection going away gets no
	// later tick to close them on, so they close with the race's state.
	if (!bAbandoned)
	{
		for (int32 Id = 0; Id < RaceCandidates.Num(); ++Id)
		{
			if (Id != WinnerId && RaceCandidates[Id].Socket.IsValid())
			{
				Connection->SafeDeferredSocketCleanup(RaceCandidates[Id].Socket);
			}
		}
	}
	ResetRace();
	// With a winner, the connection releases the bind sockets when it adopts the winner's socket (OnSocketAdopted), after the driver has queued
	// the swap for a receive thread that still waits on one of them; the adoption follows this tick's win when the grace period ended on
	// the same tick. Without a winner nothing adopts, so they go here.
	if (WinnerId == INDEX_NONE)
	{
		BindSockets.Reset();
	}
}

void FNetConnectionAddressResolution::ResetRace()
{
	RaceCandidates.Reset();
	Race.Reset();
	InitialPacketBytes.Reset();
	FamilyHint.Reset();
	FirstSendAt.Reset();
	WonAt.Reset();
}

void FNetConnectionAddressResolution::IncrementMetric(UIpConnection* Connection, const UE::Net::AddressSelection::EMetric Metric, const int64 Amount)
{
	UNetworkMetricsDatabase* Metrics = Connection->Driver ? Connection->Driver->GetMetrics().Get() : nullptr;
	// A driver that has shut down has emptied its database; a race ended at its teardown records nothing.
	if (Metrics != nullptr && Metrics->Contains(UE::Net::AddressSelection::GetMetricName(Metric)))
	{
		Metrics->IncrementInt(UE::Net::AddressSelection::GetMetricName(Metric), Amount);
	}
}

void FNetConnectionAddressResolution::RecordMetrics(UIpConnection* Connection, const UE::Net::AddressSelection::FAddressSelectionResult& Result, const bool bAbandoned) const
{
	using namespace UE::Net::AddressSelection;

	auto Count = [Connection](const EMetric Metric, const int64 Amount = 1) { IncrementMetric(Connection, Metric, Amount); };

	if (Result.WinnerFamily.IsSet())
	{
		Count(Result.WinnerFamily.GetValue() == EAddressFamily::IPv6 ? EMetric::IPv6Wins : EMetric::IPv4Wins);
	}
	else if (!bAbandoned)
	{
		// A connection closed by the game or its timeout says nothing about the candidates.
		Count(EMetric::AllFailed);
	}
	Count(Result.Mode == ERaceMode::Handshake ? EMetric::HandshakeMode : EMetric::TableMode);
	// A race the game cut short says nothing about either family.
	if (Result.IPv6Address.IsValid() && Result.IPv4Address.IsValid() && (Result.WinnerFamily.IsSet() || !bAbandoned))
	{
		Count(EMetric::DualStackRaces);
	}
	if (Result.HardFailures > 0)
	{
		Count(EMetric::HardFailures, Result.HardFailures);
	}
	if (Result.WinnerHandshakeRttSeconds.IsSet())
	{
		Count(WinnerRttBandMetric(Result.WinnerHandshakeRttSeconds.GetValue()));
	}
}

}
