// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/PlatformMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"

#define UE_API ONLINEBASE_API

/**
 * Generates a random nonce (number used once) of the desired length
 *
 * @param Nonce the buffer that will get the randomized data
 * @param Length the number of bytes to generate random values for
 */
inline void GenerateNonce(uint8* Nonce, uint32 Length)
{
	FPlatformMisc::GetSecureRandomBytes(Nonce, Length);
}

/**
 * This value indicates which packet version the server is sending. Clients with
 * differing versions will ignore these packets. This prevents crashing when
 * changing the packet format and there are existing servers on the network
 * Current format:
 *
 *	<Ver byte><Platform byte><Game unique 4 bytes><packet type 2 bytes><nonce 8 bytes><guid 16 bytes><payload>
 */
enum class ELANBeaconVersionHistory : uint8
{
	HISTORY_INITIAL				= 11,
	HISTORY_BEACON_GUID			= 12,	// Lan response packets now contain an instance guid
	
	// -----<new versions can be added before this line>-------------------------------------------------
	HISTORY_PLUS_ONE,
	HISTORY_LATEST 							= HISTORY_PLUS_ONE - 1
};

static const uint8 LAN_BEACON_PACKET_VERSION = (uint8)ELANBeaconVersionHistory::HISTORY_LATEST;

/** The size of the header for validation */
#define LAN_BEACON_PACKET_HEADER_SIZE 32
	
// Offsets for various fields
#define LAN_BEACON_VER_OFFSET 0
#define LAN_BEACON_PLATFORM_OFFSET 1
#define LAN_BEACON_GAMEID_OFFSET 2
#define LAN_BEACON_PACKETTYPE1_OFFSET 6
#define LAN_BEACON_PACKETTYPE2_OFFSET 7
#define LAN_BEACON_NONCE_OFFSET 8
#define LAN_BEACON_GUID_OFFSET 16

// Packet types in 2 byte readable form
#define LAN_SERVER_QUERY1 (uint8)'S'
#define LAN_SERVER_QUERY2 (uint8)'Q'

#define LAN_SERVER_RESPONSE1 (uint8)'S'
#define LAN_SERVER_RESPONSE2 (uint8)'R'

class FInternetAddr;
class FNboSerializeToBuffer;

// LAN Session Delegates
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnValidQueryPacket, uint8*, int32, uint64);
typedef FOnValidQueryPacket::FDelegate FOnValidQueryPacketDelegate;

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnValidResponsePacket, uint8*, int32);
typedef FOnValidResponsePacket::FDelegate FOnValidResponsePacketDelegate;

DECLARE_MULTICAST_DELEGATE(FOnSearchingTimeout);
typedef FOnSearchingTimeout::FDelegate FOnSearchingTimeoutDelegate;

/** Enum indicating the state the LAN beacon is in */
namespace ELanBeaconState
{
	enum Type
	{
		/** The lan beacon is disabled */
		NotUsingLanBeacon,
		/** The lan beacon is responding to client requests for information */
		Hosting,
		/** The lan beacon is querying servers for information */
		Searching
	};

	/** @return the stringified version of the enum passed in */
	inline const TCHAR* ToString(ELanBeaconState::Type EnumVal)
	{
		switch (EnumVal)
		{

		case NotUsingLanBeacon:
		{
			return TEXT("NotUsingLanBeacon");
		}
		case Hosting:
		{
			return TEXT("Hosting");
		}
		case Searching:
		{
			return TEXT("Searching");
		}
		}
		return TEXT("");
	}
}

/**
 * Sends and receives LAN discovery datagrams over one socket per family, joined to a multicast group on every interface; IPv4 limited
 * broadcast is optional; memberships are re-joined on a timer (RejoinSeconds).
 */
class FLanBeacon
{
public:
	struct FSettings
	{
		/**
		 * An IPv4 group in the local scope (RFC 2365, 239.255.0.0/16) and an IPv6 group in the transient link-local scope (RFC 4291 § 2.7,
		 * ff12::/16) with a Private Use group id (RFC 10028, 0xFD000000-0xFDFFFFFF).
		 */
		FString MulticastGroupIPv4 = TEXT("239.255.16.96");
		FString MulticastGroupIPv6 = TEXT("ff12::fd7d:8327");
		/** Send to the IPv4 limited broadcast address as well. */
		bool bBroadcastIPv4 = false;
		/**
		 * Seconds between re-joins of the multicast discovery groups; a snooping switch forgets a membership after about 260 s without a report
		 * (RFC 3376 §§ 8.1-8.4). 0 disables.
		 */
		double RejoinSeconds = 60.0;
	};

	UE_API FLanBeacon();
	UE_API ~FLanBeacon();

	/** Whether a socket is open. */
	UE_API bool IsListenSocketValid() const;

	/** Opens the sockets on Port and joins the groups; false when no socket could be opened. */
	UE_API bool Init(int32 Port, const FSettings& Settings);
	UE_API bool Init(int32 Port);

	/** Reads one pending datagram from either socket; the number of bytes read, or 0. */
	UE_API int32 ReceivePacket(uint8* PacketData, int32 BufferSize);

	/**
	 * Leaves and re-joins every group once RejoinSeconds have passed since the last join. Returns the number of memberships re-joined, or
	 * INDEX_NONE when the interval has not passed, the re-join is off or there is no membership.
	 */
	UE_API int32 RefreshMemberships(double Now);

	/** The number of group memberships Init made. */
	int32 NumMemberships() const
	{
		return Memberships.Num();
	}

	/** The source of the datagram ReceivePacket last returned. */
	const FInternetAddr& GetLastSender() const
	{
		return *SockAddr;
	}

	/** Sends to the group on every interface, and to the broadcast address when that is on; true when any send went out. */
	UE_API bool BroadcastPacket(uint8* Packet, int32 Length);

private:
	struct FSendTarget
	{
		TSharedRef<class FInternetAddr> Destination;
		/** The interface an IPv4 group send leaves by; an IPv6 send carries its interface in the destination's zone. */
		TSharedPtr<class FInternetAddr> Interface;
	};

	struct FMembership
	{
		class FSocket* Socket;
		TSharedRef<class FInternetAddr> Group;
		/** The interface joined on; none for the socket's default interface. */
		TSharedPtr<class FInternetAddr> Interface;
		/** Whether the last re-join failed; the beacon warns on the first failure and logs the ones after it at Verbose. */
		bool bRejoinFailed = false;
	};

	class FSocket* SocketIPv4 = nullptr;
	class FSocket* SocketIPv6 = nullptr;
	bool bReadIPv6First = false;
	TArray<FSendTarget> SendTargets;
	TArray<FMembership> Memberships;
	double RejoinSeconds = 0.0;
	double LastJoinTime = 0.0;
	/** Temporary address when receiving packets */
	TSharedRef<class FInternetAddr> SockAddr;
};

#define LAN_ANNOUNCE_PORT 14001
// The default id before [LANSession] LanGameUniqueId; kept for code that names it.
#define LAN_UNIQUE_ID 9999
#define LAN_QUERY_TIMEOUT 5
#define LAN_QUERY_RETRY_TIME 1
#define LAN_PLATFORMMASK 0xffffffff

/**
 *	Encapsulate functionality related to LAN broadcast data
 */
class FLANSession
{
protected:
	/**
	 * Determines if the packet header is valid or not
	 *
	 * @param Packet the packet data to check
	 * @param Length the size of the packet buffer
	 *
	 * @return true if the header is valid, false otherwise
	 */
	UE_API bool IsValidLanQueryPacket(const uint8* Packet, uint32 Length, uint64& ClientNonce);

	/**
	 * Determines if the packet header is valid or not
	 *
	 * @param Packet the packet data to check
	 * @param Length the size of the packet buffer
	 * @param ResponseGuid the beacon guid from the response packet
	 *
	 * @return true if the header is valid, false otherwise
	 */
	UE_API bool IsValidLanResponsePacket(const uint8* Packet, uint32 Length, FGuid& ResponseGuid);
	/** Whether the beacon answered this query, by nonce and source address, within the last half second; records it otherwise. */
	UE_API bool WasAnsweredRecently(uint64 ClientNonce, const FInternetAddr& Source);

public:

	/** Port to listen on for LAN queries/responses */
	int32 LanAnnouncePort;

	/**
	 * Unique id to keep UE games from seeing each others' LAN packets: [LANSession] LanGameUniqueId, decimal or 0x hex, else a CRC of the
	 * project name.
	 */
	int32 LanGameUniqueId;

	/** [LANSession] LanMulticastGroupIPv4, LanMulticastGroupIPv6, bLanBroadcastIPv4, LanRejoinSeconds */
	FLanBeacon::FSettings LanBeaconSettings;

	/** Mask containing which platforms can cross communicate */
	int32 LanPacketPlatformMask;

	/** The amount of time to wait before timing out a LAN query request */
	float LanQueryTimeout;

	/** The amount of time to wait before resending a LAN query request */
	float LanQueryRetryTime;

	/** LAN beacon for packet broadcast */
	class FLanBeacon* LanBeacon;

	/** State of the LAN beacon */
	ELanBeaconState::Type LanBeaconState;

	/** Used by a client to uniquely identify itself during LAN match discovery */
	uint64 LanNonce;

	/** The amount of time before the LAN query is considered done */
	float LanQueryTimeLeft;

	/** The amount of time before the LAN query retry */
	float LanQueryRetryTimeLeft;

	/** Cached search packet data for retries */
	TArray<uint8> RetryData;

	/** Unique identifier for this hosting/searching LAN session */
	FGuid LanBeaconGuid;

	/**
	 * Responses this search has listed, by beacon guid and payload; a response arrives once per family and interface, and a host sends one
	 * per session.
	 */
	TSet<TPair<FGuid, uint32>> ResponsesSeen;
	/** When each client nonce was last answered; a query arrives once per family and interface. */
	TMap<uint64, double> RecentQueryNonces;

	FLANSession() :
		LanAnnouncePort(LAN_ANNOUNCE_PORT),
		LanGameUniqueId(ReadLanGameUniqueId()),
		LanPacketPlatformMask(LAN_PLATFORMMASK),
		LanQueryTimeout(LAN_QUERY_TIMEOUT),
		LanQueryRetryTime(LAN_QUERY_RETRY_TIME),
		LanBeacon(nullptr),
		LanBeaconState(ELanBeaconState::NotUsingLanBeacon),
		LanNonce(0),
		LanQueryTimeLeft(0.0f),
		LanQueryRetryTimeLeft(0.0f)
	{
		if (!GConfig->GetInt(TEXT("LANSession"), TEXT("LanAnnouncePort"), LanAnnouncePort, GEngineIni))
		{
			LanAnnouncePort = LAN_ANNOUNCE_PORT;
		}
		GConfig->GetString(TEXT("LANSession"), TEXT("LanMulticastGroupIPv4"), LanBeaconSettings.MulticastGroupIPv4, GEngineIni);
		GConfig->GetString(TEXT("LANSession"), TEXT("LanMulticastGroupIPv6"), LanBeaconSettings.MulticastGroupIPv6, GEngineIni);
		GConfig->GetBool(TEXT("LANSession"), TEXT("bLanBroadcastIPv4"), LanBeaconSettings.bBroadcastIPv4, GEngineIni);
		GConfig->GetDouble(TEXT("LANSession"), TEXT("LanRejoinSeconds"), LanBeaconSettings.RejoinSeconds, GEngineIni);
	}

	virtual ~FLANSession()
	{
		StopLANSession();
	}

	/**
	 * Creates the LAN beacon for queries/advertising servers
	 *
	 * @param QueryDelegate delegate to fire when a client query is received
	 */
	UE_API bool Host(FOnValidQueryPacketDelegate& QueryDelegate);

	/** Reads [LANSession] LanGameUniqueId, decimal or 0x hex; returns a CRC of the project name when it is unset or unparsable. */
	static UE_API int32 ReadLanGameUniqueId();

	/**
	 * Creates the LAN beacon for queries/advertising servers
	 *
	 * @param Packet packet to be search when broadcasting the search
	 * @param ResponseDelegate delegate to fire when a server response is received
	 * @param TimeoutDelegate delegate to fire if we exceed maximum search time
	 *
	 * @return true if search was started successfully, false otherwise
	 */
	UE_API bool Search(class FNboSerializeToBuffer& Packet, FOnValidResponsePacketDelegate& ResponseDelegate, FOnSearchingTimeoutDelegate& TimeoutDelegate);

	/**
	 * Stops the LAN beacon from accepting broadcasts
	 */
	UE_API void StopLANSession();

	UE_API void Tick(float DeltaTime);

	/** create packet of MAX size */
	UE_API void CreateHostResponsePacket(FNboSerializeToBuffer& Packet, uint64 ClientNonce);
	UE_API void CreateClientQueryPacket(FNboSerializeToBuffer& Packet, uint64 ClientNonce);

	/**
	 * Uses the cached broadcast address to send packet to a subnet
	 *
	 * @param Packet the packet to send
	 * @param Length the size of the packet to send
	 */
	UE_API bool BroadcastPacket(uint8* Packet, int32 Length);

	ELanBeaconState::Type GetBeaconState() const
	{
		return LanBeaconState;
	}

	FOnValidQueryPacket OnValidQueryPacketDelegates;
	FOnValidResponsePacket OnValidResponsePacketDelegates;
	FOnSearchingTimeout OnSearchTimeoutDelegates;
};

#undef UE_API
