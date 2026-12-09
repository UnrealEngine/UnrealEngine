// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/LANBeacon.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Crc.h"
#include "Misc/FeedbackContext.h"
#include "UObject/CoreNet.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Online/NboSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogLanBeacon, Log, All);

namespace
{
	// Bounds on FLANSession's duplicate filters.
	constexpr double AnswerSuppressSeconds = 0.5;
	constexpr int32 MaxRecentNonces = 256;
	constexpr int32 MaxResponsesSeen = 1024;
}

FLanBeacon::FLanBeacon()
	: SockAddr(ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr())
{
}

FLanBeacon::~FLanBeacon()
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	SocketSubsystem->DestroySocket(SocketIPv4);
	SocketSubsystem->DestroySocket(SocketIPv6);
}

bool FLanBeacon::IsListenSocketValid() const
{
	return SocketIPv4 != nullptr || SocketIPv6 != nullptr;
}

namespace
{
	/** Opens a non-blocking datagram socket on the family's any address at Port; returns null when it cannot be created or bound. */
	FSocket* CreateBeaconSocket(ISocketSubsystem& SocketSubsystem, const FName Protocol, const int32 Port)
	{
		FSocket* Socket = SocketSubsystem.CreateSocket(NAME_DGram, TEXT("LAN beacon"), Protocol);
		if (Socket == nullptr)
		{
			return nullptr;
		}
		Socket->SetReuseAddr();
		Socket->SetNonBlocking();
		Socket->SetRecvErr();
		TSharedRef<FInternetAddr> BindAddr = SocketSubsystem.CreateInternetAddr(Protocol);
		BindAddr->SetAnyAddress();
		BindAddr->SetPort(Port);
		if (!Socket->Bind(*BindAddr))
		{
			UE_LOGF(LogLanBeacon, Error, "Failed to bind listen socket to addr (%ls) for LAN beacon", *BindAddr->ToString(true));
			SocketSubsystem.DestroySocket(Socket);
			return nullptr;
		}
		return Socket;
	}
}

bool FLanBeacon::Init(const int32 Port)
{
	return Init(Port, FSettings());
}

bool FLanBeacon::Init(const int32 Port, const FSettings& Settings)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	SocketSubsystem->DestroySocket(SocketIPv4);
	SocketSubsystem->DestroySocket(SocketIPv6);
	SocketIPv4 = nullptr;
	SocketIPv6 = nullptr;
	SockAddr = SocketSubsystem->CreateInternetAddr();
	SendTargets.Reset();
	Memberships.Reset();
	RejoinSeconds = Settings.RejoinSeconds;
	LastJoinTime = FPlatformTime::Seconds();
	TArray<TSharedPtr<FInternetAddr>> Adapters;
	SocketSubsystem->GetLocalAdapterAddresses(Adapters);
	// -MULTIHOME names the one interface to use: only its family gets a socket, and only it joins the group and is sent to. The socket still
	// binds the any address, as a socket bound to a unicast address receives no multicast or broadcast on Linux and BSD. An address that is not
	// an enumerated adapter (loopback, say) cannot be filtered on and leaves every interface of its family in use.
	TSharedRef<FInternetAddr> Multihome = SocketSubsystem->CreateInternetAddr();
	const bool bMultihome = SocketSubsystem->GetMultihomeAddress(Multihome);
	if (bMultihome)
	{
		// With the zone: the same link-local address on two interfaces is two adapters.
		const FString MultihomeText = Multihome->ToStringWithZone();
		TArray<TSharedPtr<FInternetAddr>> OnMultihome = Adapters.FilterByPredicate([&MultihomeText](const TSharedPtr<FInternetAddr>& Adapter) { return Adapter->ToStringWithZone() == MultihomeText; });
		if (!OnMultihome.IsEmpty())
		{
			Adapters = MoveTemp(OnMultihome);
		}
		else
		{
			UE_LOGF(LogLanBeacon, Log, "LAN beacon: multihome address %ls is not a local adapter address, discovery uses every interface", *MultihomeText);
		}
	}
	const bool bMultihomeIPv6 = bMultihome && Multihome->GetProtocolType() == FNetworkProtocolTypes::IPv6;

	SocketIPv4 = bMultihomeIPv6 ? nullptr : CreateBeaconSocket(*SocketSubsystem, FNetworkProtocolTypes::IPv4, Port);
	if (SocketIPv4 != nullptr)
	{
		// Join the group on every interface and send through each; with no interface taking the join, the socket's default.
		bool bGroupValid = false;
		TSharedRef<FInternetAddr> Group = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Group->SetIp(*Settings.MulticastGroupIPv4, bGroupValid);
		Group->SetPort(Port);
		int32 NumJoined = 0;
		if (bGroupValid)
		{
			SocketIPv4->SetMulticastLoopback(true);
			SocketIPv4->SetMulticastTtl(1);
			for (const TSharedPtr<FInternetAddr>& Adapter : Adapters)
			{
				if (Adapter->GetProtocolType() == FNetworkProtocolTypes::IPv4 && SocketIPv4->JoinMulticastGroup(*Group, *Adapter))
				{
					SendTargets.Add(FSendTarget{ Group, Adapter });
					Memberships.Add(FMembership{ SocketIPv4, Group, Adapter });
					++NumJoined;
				}
			}
			if (NumJoined == 0 && SocketIPv4->JoinMulticastGroup(*Group))
			{
				SendTargets.Add(FSendTarget{ Group, nullptr });
				Memberships.Add(FMembership{ SocketIPv4, Group, nullptr });
				++NumJoined;
			}
		}
		// Send to the limited broadcast when asked, or when no group could be joined.
		if ((Settings.bBroadcastIPv4 || NumJoined == 0) && SocketIPv4->SetBroadcast())
		{
			TSharedRef<FInternetAddr> Broadcast = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
			Broadcast->SetBroadcastAddress();
			Broadcast->SetPort(Port);
			SendTargets.Add(FSendTarget{ Broadcast, nullptr });
		}
		else if (NumJoined == 0)
		{
			SocketSubsystem->DestroySocket(SocketIPv4);
			SocketIPv4 = nullptr;
		}
	}

#if PLATFORM_HAS_BSD_IPV6_SOCKETS
	if (ISocketSubsystem::IsIPv6Enabled() && (!bMultihome || bMultihomeIPv6))
	{
		SocketIPv6 = CreateBeaconSocket(*SocketSubsystem, FNetworkProtocolTypes::IPv6, Port);
	}
	if (SocketIPv6 != nullptr)
	{
		// Name the interface by its zone, in the join and in the destination of each send: the group is link-local in scope.
		bool bGroupValid = false;
		TSharedRef<FInternetAddr> Group = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv6);
		Group->SetIp(*Settings.MulticastGroupIPv6, bGroupValid);
		Group->SetPort(Port);
		TSet<uint32> JoinedZones;
		if (bGroupValid)
		{
			SocketIPv6->SetMulticastLoopback(true);
			for (const TSharedPtr<FInternetAddr>& Adapter : Adapters)
			{
				if (Adapter->GetProtocolType() == FNetworkProtocolTypes::IPv6 && Adapter->GetScopeId() != 0 && !JoinedZones.Contains(Adapter->GetScopeId())
					&& SocketIPv6->JoinMulticastGroup(*Group, *Adapter))
				{
					Memberships.Add(FMembership{ SocketIPv6, Group, Adapter });
					TSharedRef<FInternetAddr> Destination = Group->Clone();
					Destination->SetScopeId(Adapter->GetScopeId());
					SendTargets.Add(FSendTarget{ Destination, nullptr });
					JoinedZones.Add(Adapter->GetScopeId());
				}
			}
		}
		if (JoinedZones.IsEmpty())
		{
			SocketSubsystem->DestroySocket(SocketIPv6);
			SocketIPv6 = nullptr;
		}
	}
#endif

	if (SocketIPv4 == nullptr && SocketIPv6 == nullptr)
	{
		UE_LOGF(LogLanBeacon, Error, "Failed to create listen socket for LAN beacon");
		return false;
	}
	return true;
}

int32 FLanBeacon::RefreshMemberships(const double Now)
{
	if (RejoinSeconds <= 0.0 || Memberships.IsEmpty() || Now < LastJoinTime + RejoinSeconds)
	{
		return INDEX_NONE;
	}
	LastJoinTime = Now;
	int32 NumRejoined = 0;
	ISocketSubsystem* const SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	for (FMembership& Membership : Memberships)
	{
		// Leave before joining, as a second join on an interface the host is already a member of sends no report.
		const bool bLeft = Membership.Interface.IsValid() ? Membership.Socket->LeaveMulticastGroup(*Membership.Group, *Membership.Interface)
			: Membership.Socket->LeaveMulticastGroup(*Membership.Group);
		const FString LeaveError = bLeft ? FString() : FString(SocketSubsystem->GetSocketError());
		const bool bJoined = Membership.Interface.IsValid() ? Membership.Socket->JoinMulticastGroup(*Membership.Group, *Membership.Interface)
			: Membership.Socket->JoinMulticastGroup(*Membership.Group);
		if (bLeft && bJoined)
		{
			++NumRejoined;
			Membership.bRejoinFailed = false;
		}
		else
		{
			// An interface that went away since Init fails both calls on every refresh until the next Init records the live ones.
			const TCHAR* const Error = bLeft ? SocketSubsystem->GetSocketError() : *LeaveError;
			const FString Where = Membership.Interface.IsValid() ? Membership.Interface->ToString(false) : FString(TEXT("the default interface"));
			UE_CLOGF(!Membership.bRejoinFailed, LogLanBeacon, Warning, "LAN beacon: re-join of %ls on %ls failed (leave %d, join %d): %ls",
				*Membership.Group->ToString(false), *Where, bLeft ? 1 : 0, bJoined ? 1 : 0, Error);
			UE_CLOGF(Membership.bRejoinFailed, LogLanBeacon, Verbose, "LAN beacon: re-join of %ls on %ls failed again (leave %d, join %d): %ls",
				*Membership.Group->ToString(false), *Where, bLeft ? 1 : 0, bJoined ? 1 : 0, Error);
			Membership.bRejoinFailed = true;
		}
	}
	UE_LOGF(LogLanBeacon, Verbose, "LAN beacon: re-joined %d of %d group memberships", NumRejoined, Memberships.Num());
	return NumRejoined;
}

int32 FLanBeacon::ReceivePacket(uint8* PacketData, int32 BufferSize)
{
	check(PacketData && BufferSize);
	// The first socket read alternates: the caller drains until nothing is returned, so a steady stream on one family must not starve the other.
	bReadIPv6First = !bReadIPv6First;
	for (FSocket* Socket : { bReadIPv6First ? SocketIPv6 : SocketIPv4, bReadIPv6First ? SocketIPv4 : SocketIPv6 })
	{
		int32 BytesRead = 0;
		while (Socket != nullptr && Socket->RecvFrom(PacketData, BufferSize, BytesRead, *SockAddr) && BytesRead > 0)
		{
			// A dual-stack IPv6 socket (net.ipv6.BindV6Only=0) receives the IPv4 multicast and broadcast datagrams too, from mapped source addresses;
			// the IPv4 socket reads those, when there is one.
			if (Socket == SocketIPv6 && SocketIPv4 != nullptr && FInternetAddr::IsIPv4Mapped(SockAddr->ViewRawAddress()))
			{
				continue;
			}
			UE_LOGF(LogLanBeacon, Verbose, "Received %d bytes from %ls", BytesRead, *SockAddr->ToString(true));
			return BytesRead;
		}
	}
	return 0;
}

bool FLanBeacon::BroadcastPacket(uint8* Packet, int32 Length)
{
	bool bAnySent = false;
	for (const FSendTarget& Target : SendTargets)
	{
		FSocket* Socket = Target.Destination->GetProtocolType() == FNetworkProtocolTypes::IPv6 ? SocketIPv6 : SocketIPv4;
		if (Socket == nullptr)
		{
			continue;
		}
		if (Target.Interface.IsValid())
		{
			Socket->SetMulticastInterface(*Target.Interface);
		}
		int32 BytesSent = 0;
		UE_LOGF(LogLanBeacon, Verbose, "Sending %d bytes to %ls", Length, *Target.Destination->ToString(true));
		bAnySent |= Socket->SendTo(Packet, Length, BytesSent, *Target.Destination) && BytesSent == Length;
	}
	return bAnySent;
}

/**
* Creates the LAN beacon for queries/advertising servers
*/
int32 FLANSession::ReadLanGameUniqueId()
{
	FString GameUniqueId;
	if (GConfig->GetString(TEXT("LANSession"), TEXT("LanGameUniqueId"), GameUniqueId, GEngineIni) && !GameUniqueId.IsEmpty())
	{
		// Decimal or 0x hex, the whole text; anything else leaves the project-name default.
		const bool bHex = GameUniqueId.StartsWith(TEXT("0x"));
		const TCHAR* Digits = *GameUniqueId + (bHex ? 2 : 0);
		TCHAR* End = nullptr;
		const int64 Parsed = FCString::Strtoi64(Digits, &End, bHex ? 16 : 10);
		if (End != nullptr && End != Digits && *End == 0 && Parsed >= static_cast<int64>(MIN_int32) && Parsed <= static_cast<int64>(MAX_uint32))
		{
			return static_cast<int32>(static_cast<uint32>(Parsed));
		}
	}
	return static_cast<int32>(FCrc::StrCrc32(FApp::GetProjectName()));
}

bool FLANSession::Host(FOnValidQueryPacketDelegate& QueryDelegate)
{
	bool bSuccess = false;
	if (LanBeacon != NULL)
	{
		StopLANSession();
	}

	LanBeaconGuid = FGuid::NewGuid();

	// Bind a socket for LAN beacon activity
	LanBeacon = new FLanBeacon();
	if (LanBeacon->Init(LanAnnouncePort, LanBeaconSettings))
	{
		OnValidQueryPacketDelegates.Add(QueryDelegate);
		// We successfully created everything so mark the socket as needing polling
		LanBeaconState = ELanBeaconState::Hosting;
		bSuccess = true;
		UE_LOGF(LogLanBeacon, Verbose, "Listening for LAN beacon requests on %d", LanAnnouncePort);
	}
	else
	{
		UE_LOGF(LogLanBeacon, Warning, "Failed to init to LAN beacon %ls", ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetSocketError());
	}
	
	return bSuccess;
}

/**
 * Creates the LAN beacon for queries/advertising servers
 *
 * @param Nonce unique identifier for this search
 * @param ResponseDelegate delegate to fire when a server response is received
 */
bool FLANSession::Search(FNboSerializeToBuffer& Packet, FOnValidResponsePacketDelegate& ResponseDelegate, FOnSearchingTimeoutDelegate& TimeoutDelegate)
{
	bool bSuccess = true;
	if (LanBeacon != NULL)
	{
		StopLANSession();
	}
	
	LanBeaconGuid = FGuid::NewGuid();

	// Bind a socket for LAN beacon activity
	ResponsesSeen.Reset();
	LanBeacon = new FLanBeacon();
	if (LanBeacon->Init(LanAnnouncePort, LanBeaconSettings) == false)
	{
		UE_LOGF(LogLanBeacon, Warning, "Failed to create socket for lan announce port %ls", ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetSocketError());
		bSuccess = false;
	}

	// If we have a socket and a nonce, broadcast a discovery packet
	if (LanBeacon && bSuccess)
	{
		// Now kick off our broadcast which hosts will respond to
		if (LanBeacon->BroadcastPacket(Packet, Packet.GetByteCount()))
		{
			UE_LOGF(LogLanBeacon, Verbose, "Sent query packet...");
			// We need to poll for the return packets
			LanBeaconState = ELanBeaconState::Searching;
			// Set the timestamp for timing out a search
			LanQueryTimeLeft = LanQueryTimeout;

			RetryData.Reset();
			RetryData.Append(Packet.GetBuffer().GetData(), Packet.GetByteCount());

			LanQueryRetryTimeLeft = LanQueryRetryTime;

			OnValidResponsePacketDelegates.Add(ResponseDelegate);
			OnSearchTimeoutDelegates.Add(TimeoutDelegate);
		}
		else
		{
			UE_LOGF(LogLanBeacon, Warning, "Failed to send discovery broadcast %ls", ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetSocketError());
			bSuccess = false;
		}
	}

	return bSuccess;
}

/** Stops the LAN beacon from accepting broadcasts */
void FLANSession::StopLANSession()
{
	// Don't poll anymore since we are shutting it down
	LanBeaconState = ELanBeaconState::NotUsingLanBeacon;

	// Unbind the LAN beacon object
	if (LanBeacon)
	{	
		delete LanBeacon;
		LanBeacon = NULL;
	}

	// Clear delegates
	OnValidQueryPacketDelegates.Clear();
	OnValidResponsePacketDelegates.Clear();
	OnSearchTimeoutDelegates.Clear();

	RetryData.Empty();
}

void FLANSession::Tick(float DeltaTime)
{
	if (LanBeaconState == ELanBeaconState::NotUsingLanBeacon)
	{
		return;
	}

	LanBeacon->RefreshMemberships(FPlatformTime::Seconds());

	uint8 PacketData[LAN_BEACON_MAX_PACKET_SIZE];
	bool bShouldRead = true;
	// Read each pending packet and pass it out for processing
	while (bShouldRead)
	{
		int32 NumRead = LanBeacon->ReceivePacket(PacketData, LAN_BEACON_MAX_PACKET_SIZE);
		if (NumRead > 0)
		{
			// Check our mode to determine the type of allowed packets
			if (LanBeaconState == ELanBeaconState::Hosting)
			{
				uint64 ClientNonce;
				// We can only accept Server Query packets; a query arrives once per family and interface, and the beacon answers each nonce and
				// source once per half second.
				if (IsValidLanQueryPacket(PacketData, NumRead, ClientNonce) && !WasAnsweredRecently(ClientNonce, LanBeacon->GetLastSender()))
				{
					// Strip off the header
					OnValidQueryPacketDelegates.Broadcast(&PacketData[LAN_BEACON_PACKET_HEADER_SIZE], NumRead - LAN_BEACON_PACKET_HEADER_SIZE, ClientNonce);
				}
			}
			else if (LanBeaconState == ELanBeaconState::Searching)
			{
				FGuid ResponseGuid;
				// We can only accept Server Response packets; a response arrives once per family and interface, and is listed once (a host sends one
				// per session).
				if (IsValidLanResponsePacket(PacketData, NumRead, ResponseGuid))
				{
					const TPair<FGuid, uint32> ResponseKey(ResponseGuid, FCrc::MemCrc32(&PacketData[LAN_BEACON_PACKET_HEADER_SIZE], NumRead - LAN_BEACON_PACKET_HEADER_SIZE));
					if (!ResponsesSeen.Contains(ResponseKey))
					{
						// Bounded: past this many distinct responses, duplicates may be listed again.
						if (ResponsesSeen.Num() >= MaxResponsesSeen)
						{
							ResponsesSeen.Reset();
						}
						ResponsesSeen.Add(ResponseKey);
						// Strip off the header
						OnValidResponsePacketDelegates.Broadcast(&PacketData[LAN_BEACON_PACKET_HEADER_SIZE], NumRead - LAN_BEACON_PACKET_HEADER_SIZE);
					}
				}
			}
		}
		else
		{
			if (LanBeaconState == ELanBeaconState::Searching)
			{
				LanQueryRetryTimeLeft -= DeltaTime;
				
				if (LanBeacon && (LanQueryRetryTimeLeft <= 0.f) && (LanQueryTimeLeft > LanQueryRetryTime))
				{
					if (LanBeacon->BroadcastPacket(RetryData.GetData(), RetryData.Num()))
					{
						UE_LOGF(LogLanBeacon, Verbose, "Sent retry query packet...");
					}
					else
					{
						UE_LOGF(LogLanBeacon, Warning, "Failed to send retry discovery broadcast %ls", ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetSocketError());
					}

					LanQueryRetryTimeLeft = LanQueryRetryTime;
				}

				// Decrement the amount of time remaining
				LanQueryTimeLeft -= DeltaTime;
				// Check for a timeout on the search packet
				if (LanQueryTimeLeft <= 0.f)
				{
					OnSearchTimeoutDelegates.Broadcast();
				}
			}
			bShouldRead = false;
		}
	}
}

void FLANSession::CreateHostResponsePacket(FNboSerializeToBuffer& Packet, uint64 ClientNonce)
{
	// Add the supported version
	Packet << LAN_BEACON_PACKET_VERSION
		// Platform information
		<< (uint8)FPlatformProperties::IsLittleEndian()
		// Game id to prevent cross game lan packets
		<< LanGameUniqueId
		// Add the packet type
		<< LAN_SERVER_RESPONSE1 << LAN_SERVER_RESPONSE2
		// Append the client nonce as a uint64
		<< ClientNonce
		// Append the beacon guid
		<< LanBeaconGuid;
}

void FLANSession::CreateClientQueryPacket(FNboSerializeToBuffer& Packet, uint64 ClientNonce)
{
	// Build the discovery packet
	Packet << LAN_BEACON_PACKET_VERSION
		// Platform information
		<< (uint8)FPlatformProperties::IsLittleEndian()
		// Game id to prevent cross game lan packets
		<< LanGameUniqueId
		// Identify the packet type
		<< LAN_SERVER_QUERY1 << LAN_SERVER_QUERY2
		// Append the nonce as a uint64
		<< ClientNonce
		// Append the beacon guid
		<< LanBeaconGuid;
}

/**
 * Uses the cached broadcast address to send packet to a subnet
 *
 * @param Packet the packet to send
 * @param Length the size of the packet to send
 */
bool FLANSession::BroadcastPacket(uint8* Packet, int32 Length)
{
	bool bSuccess = false;
	if (LanBeacon)
	{
		bSuccess = LanBeacon->BroadcastPacket(Packet, Length);
		if (!bSuccess)
		{
			UE_LOGF(LogLanBeacon, Warning, "Failed to send broadcast packet %d", (int32)ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLastErrorCode());
		}
	}

	return bSuccess;
}

/**
 * Determines if the packet header is valid or not
 *
 * @param Packet the packet data to check
 * @param Length the size of the packet buffer
 * @param ClientNonce the client nonce contained within the packet
 *
 * @return true if the header is valid, false otherwise
 */
bool FLANSession::IsValidLanQueryPacket(const uint8* Packet, uint32 Length, uint64& ClientNonce)
{
	ClientNonce = 0;
	bool bIsValid = false;
	// Serialize out the data if the packet is the right size
	if (Length == LAN_BEACON_PACKET_HEADER_SIZE)
	{
		FNboSerializeFromBuffer PacketReader(Packet,Length);
		uint8 Version = 0;
		PacketReader >> Version;
		// Do the versions match?
		if (Version == LAN_BEACON_PACKET_VERSION)
		{
			uint8 Platform = 255;
			PacketReader >> Platform;
			// Can we communicate with this platform?
			if (Platform & LanPacketPlatformMask)
			{
				int32 GameId = -1;
				PacketReader >> GameId;
				// Is this our game?
				if (GameId == LanGameUniqueId)
				{
					uint8 SQ1 = 0;
					PacketReader >> SQ1;
					uint8 SQ2 = 0;
					PacketReader >> SQ2;
					// Is this a server query?
					bIsValid = (SQ1 == LAN_SERVER_QUERY1 && SQ2 == LAN_SERVER_QUERY2);
					// Read the client nonce as the outvalue
					PacketReader >> ClientNonce;

					// Read the client's beacon guid 
					FGuid BeaconGuid;
					PacketReader >> BeaconGuid;
				}
			}
		}
	}
	return bIsValid;
}

/**
 * Determines if the packet header is valid or not
 *
 * @param Packet the packet data to check
 * @param Length the size of the packet buffer
 * @param ResponseGuid the lan beacon guid in the response packet
 *
 * @return true if the header is valid, false otherwise
 */
bool FLANSession::IsValidLanResponsePacket(const uint8* Packet, uint32 Length, FGuid& ResponseGuid)
{
	bool bIsValid = false;
	// Serialize out the data if the packet is the right size
	if (Length > LAN_BEACON_PACKET_HEADER_SIZE)
	{
		FNboSerializeFromBuffer PacketReader(Packet,Length);
		uint8 Version = 0;
		PacketReader >> Version;
		// Do the versions match?
		if (Version == LAN_BEACON_PACKET_VERSION)
		{
			uint8 Platform = 255;
			PacketReader >> Platform;
			// Can we communicate with this platform?
			if (Platform & LanPacketPlatformMask)
			{
				int32 GameId = -1;
				PacketReader >> GameId;
				// Is this our game?
				if (GameId == LanGameUniqueId)
				{
					uint8 SQ1 = 0;
					PacketReader >> SQ1;
					uint8 SQ2 = 0;
					PacketReader >> SQ2;
					// Is this a server response?
					if (SQ1 == LAN_SERVER_RESPONSE1 && SQ2 == LAN_SERVER_RESPONSE2)
					{
						uint64 Nonce = 0;
						PacketReader >> Nonce;
						
						if (Nonce == LanNonce)
						{
							FGuid BeaconGuid;
							PacketReader >> BeaconGuid;

							bIsValid = !PacketReader.HasOverflow();

							if (bIsValid)
							{
								ResponseGuid = BeaconGuid;
							}
						}
					}
				}
			}
		}
	}
	return bIsValid;
}

bool FLANSession::WasAnsweredRecently(const uint64 ClientNonce, const FInternetAddr& Source)
{
	// The key includes the source, so answering a query replayed from another host does not suppress the answer to the client's own retry.
	const uint64 Key = ClientNonce ^ (static_cast<uint64>(Source.GetTypeHash()) << 32);
	const double Now = FPlatformTime::Seconds();
	if (const double* LastAnswered = RecentQueryNonces.Find(Key); LastAnswered != nullptr && Now - *LastAnswered < AnswerSuppressSeconds)
	{
		return true;
	}
	if (RecentQueryNonces.Num() >= MaxRecentNonces)
	{
		for (TMap<uint64, double>::TIterator It(RecentQueryNonces); It; ++It)
		{
			if (Now - It.Value() >= 1.0)
			{
				It.RemoveCurrent();
			}
		}
		// Bounded: a flood of distinct nonces within the second only costs it duplicate answers.
		if (RecentQueryNonces.Num() >= MaxRecentNonces)
		{
			RecentQueryNonces.Reset();
		}
	}
	RecentQueryNonces.Add(Key, Now);
	return false;
}
