// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once


// Includes
#include "SocketSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Net/AddressSelection.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

class UIpConnection;
struct FURL;


// Forward declarations
class ISocketSubsystem;
class FSocket;
class FInternetAddr;
class UNetConnection;
class UIpNetDriver;

namespace UE::Net::Private
{

/** Whether new connections start with address resolution enabled. */
bool IsAddressResolutionEnabledByDefault();

class FNetConnectionAddressResolution;


/**
 * NetDriver callback creating and binding the NetDriver-specific socket
 *
 * @param BindAddr	The bind address for the socket
 * @param Error		If there was an error, specifies the error message
 */
using FCreateAndBindSocketFunc = TUniqueFunction<FUniqueSocket(TSharedRef<FInternetAddr> /*BindAddr*/, FString& /*Error*/)>;

/**
 * Flags specifying the type of call to InitBindSockets
 */
enum class EInitBindSocketsFlags : uint16
{
	Client		= 0x0001,
	Server		= 0x0002,
	FixedPort	= 0x0004	// the driver's port is fixed: a race binds no extra sockets and a family's candidates share its bind socket
};

ENUM_CLASS_FLAGS(EInitBindSocketsFlags);


#if WITH_DEV_AUTOMATION_TESTS
/** Installs the clock RaceClockNow reads, so a test's race and its fake sockets share one timeline; nullptr restores the platform clock. */
void SetRaceClock(double (*InNow)());
extern double (*GRaceClock)();
#endif

/** Returns the clock a race's timers read: the platform clock, unless a test installed its own (SetRaceClock). */
[[nodiscard]] inline double RaceClockNow()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (GRaceClock != nullptr)
	{
		return GRaceClock();
	}
#endif
	return FPlatformTime::Seconds();
}


/**
 * NetDriver level Address Resolution
 */
class FNetDriverAddressResolution
{
	friend UIpNetDriver;

private:
	/**
	 * Creates and binds sockets for each local bind address
	 *
	 * @param CreateAndBindSocketFunc	The NetDriver callback for creating the actual socket
	 * @param Flags						Flags specifying the type of initialization this is (typically Client vs Server)
	 * @param SocketSubsystem			The NetDriver socket subsystem
	 * @param Error						If there was an error, specifies the error message
	 * @return							Whether or not the call was successful
	 */
	bool InitBindSockets(FCreateAndBindSocketFunc CreateAndBindSocketFunc, EInitBindSocketsFlags Flags, ISocketSubsystem* SocketSubsystem,
							FString& Error);

	/**
	 * Resolves the connect URL into the server's addresses and starts the connection's race over them (FNetConnectionAddressResolution::StartRace):
	 * literals and host lists synchronously, hostnames through an asynchronous lookup.
	 *
	 * @param ServerConnection		The connection to the server
	 * @param SocketSubsystem		The NetDriver socket subsystem
	 * @param ActiveSocket			Read-only pointer to the active NetDriver socket - in case it is not controlled by address resolution
	 * @param ConnectURL			The URL used to connect to the server
	 * @param bInDriverReadsBindSockets	Whether a receive thread reads the driver's socket, so the race may not use the bind sockets itself
	 * @return						False if synchronous resolution failed, which closed the connection; true otherwise
	 */
	bool InitConnect(UNetConnection* ServerConnection, ISocketSubsystem* SocketSubsystem, const FSocket* ActiveSocket, const FURL& ConnectURL, bool bInDriverReadsBindSockets);


	/** Clears all references to sockets held by this resolver. */
	void ClearSockets()
	{
		BoundSockets.Reset();
	}

	/**
	 * Gets the first socket bound by address resolution.
	 *
	 * @return	The first socket bound by address resolution
	 */
	TSharedPtr<FSocket> GetFirstSocket() const
	{
		return BoundSockets.Num() > 0 ? BoundSockets[0] : TSharedPtr<FSocket>();
	}

	/**
	 * Sets the internal socket flag for whether or not timestamps from received packets should be retrieved.
	 *
	 * @param bRetrieveTimestamp	Whether or not timestamps should be retrieved with received packets
	 */
	void SetRetrieveTimestamp(bool bInRetrieveTimestamp);

	/**
	 * Gets the NetConnection specific address resolver, for a connection
	 *
	 * @param Connection			The connection whose Resolver we want access to
	 * @return						Returns a pointer to the connection's Resolver
	 */
	static FNetConnectionAddressResolution* GetConnectionResolver(UIpConnection* Connection);

private:
	/**
	 * An array sockets created for every binding address a machine has in use for performing address resolution.
	 * This array empties after connections have been spun up.
	 */
	TArray<TSharedPtr<FSocket>> BoundSockets;
	bool bRetrieveTimestamp = false;
	bool bDriverReadsBindSockets = false;
	bool bFixedPort = false;

	/** The driver callback InitBindSockets was given; a race binds its extra sockets through it. */
	FCreateAndBindSocketFunc CreateAndBindSocketFunc;
};


/** A state system of the address resolution functionality. */
enum class EAddressResolutionState : uint8
{
	None,					// Undefined
	Disabled,				// Address resolution is explicitly disabled
	Racing,					// The server's addresses have handshake attempts in flight; see FAddressRace
	Done,					// The connection has its address: the race's winner, or one chosen without a race
	Error					// The lookup or the address selection failed, or no candidate answered
};


/**
 * NetConnection level Address Resolution: the URL's addresses race their handshakes and the first to answer becomes the connection's address
 * (FAddressRace).
 *
 * NOTE: Private interface is accessible to the NetConnection, the public interface is only for the NetDriver
 */
class FNetConnectionAddressResolution
{
	friend UIpConnection;
	friend FNetDriverAddressResolution;

public:
	/**
	 * Checks to see if the owner NetConnection class can use address resolution
	 *
	 * @return if address resolution is allowed to continue processing.
	 */
	bool IsAddressResolutionEnabled() const
	{
		return ResolutionState != EAddressResolutionState::Disabled;
	}

	/**
	 * Whether or not address resolution has completed.
	 *
	 * @return		Whether or not address resolution has completed
	 */
	bool IsAddressResolutionComplete() const
	{
		return ResolutionState == EAddressResolutionState::Done;
	}

	/**
	 * Ends address selection when the connection is cleaned up. Records the outcome of a race still in flight, with its winner when one is
	 * known, and closes the candidates' sockets. Demotes the address ConnectWithoutRace chose when the connection tried to send to it,
	 * received nothing and timed out.
	 */
	void EndAddressSelection(UIpConnection* Connection);

	/** Whether the candidate addresses currently have handshake attempts in flight. */
	bool IsRacing() const
	{
		return ResolutionState == EAddressResolutionState::Racing;
	}

	/** Releases the bind sockets and the resolution socket. This can get called numerous times. */
	void CleanupResolutionSockets();

	/** Ends reads on the bind sockets, which wakes a receive thread waiting on one; nothing reads them once the race has a winner. */
	void ShutdownBindSocketReads();
	/** Releases the bind sockets once the connection has adopted the winner's socket, with a receive thread's swap already queued. */
	void OnSocketAdopted() { BindSockets.Reset(); }

private:
	/** Records that the connection timed out, for EndAddressSelection. */
	void NotifyConnectionTimeout()
	{
		bConnectionTimedOut = true;
	}

	/** Records that the connection tried to send a packet, for EndAddressSelection. */
	void NotifyPacketSent()
	{
		// LowLevelSend calls this for each packet. Test before writing, which keeps the calls after the first read-only.
		if (!bPacketSent)
		{
			bPacketSent = true;
		}
	}

	/**
	 * Initializes Address resolution for clients connecting to a server.
	 *
	 * @param SocketSubsystem	The NetConnection socket subsystem
	 * @param InSocket			When address resolution is disabled, the socket being used for connecting.
	 * @param InURL				The URL the client is connecting to
	 * @return					Whether or not address resolution kicked off successfully
	 */
	bool InitLocalConnection(ISocketSubsystem* SocketSubsystem, FSocket* InSocket, const FURL& InURL);

	/**
	 * Disables address resolution by pushing the disabled flag into the status field.
	 */
	void DisableAddressResolution()
	{
		ResolutionState = EAddressResolutionState::Disabled;
	}

	/**
	 * Starts a handshake race across the addresses, each on a socket of its own; the race sends when the handshake component builds its initial
	 * packet. HostLabel names the server in the log. Closes the connection and returns false when no address is usable.
	 */
	bool StartRace(UIpConnection* Connection, TArray<TSharedRef<FInternetAddr>> Addresses, const FString& HostLabel, const FCreateAndBindSocketFunc& CreateAndBindSocket,
		bool bRetrieveTimestamp, bool bInDriverReadsBindSockets, bool bFixedPort, double Now);

	/** The handshake component built (or rebuilt) its initial packet; while racing it is fanned out to the candidates instead of being sent. */
	void OnHandshakePacketBuilt(UIpConnection* Connection, const uint8* Data, int32 CountBits, double Now);

	/** Drops the race's candidates and hint; the bind sockets are the caller's to keep or close. */
	void ResetRace();

	/**
	 * Drives the race once per tick, from the first send to the end of the losers' grace period: sends due attempts, reads candidate sockets,
	 * takes the first answer as the winner, and records the outcome. Returns the winner's challenge datagram on the tick it won; the caller feeds it
	 * into the connection. Closes the connection once the race is lost.
	 */
	TOptional<TArray<uint8>> TickRace(UIpConnection* Connection, double Now);

	/**
	 * Gets the currently resolved socket (used as the primary NetConnection socket).
	 *
	 * @return		Returns the currently resolved socket
	 */
	TSharedPtr<FSocket> GetResolutionSocket() const
	{
		return ResolutionSocket;
	}

	/**
	 * Gets the remote address of the currently resolved socket.
	 *
	 * @return		The remote address of the currently resolved socket.
	 */
	TSharedPtr<FInternetAddr> GetRemoteAddr() const
	{
		return RemoteAddr;
	}


private:
	/** An array of sockets tied to every binding address. */
	TArray<TSharedPtr<FSocket>> BindSockets;

	/** Holds a refcount to the actual socket to be used from BindSockets. */
	TSharedPtr<FSocket> ResolutionSocket;

	/** Stores the remote address from socket resolution */
	TSharedPtr<FInternetAddr> RemoteAddr;

	/**
	 *  The connection's current status of where it is in the resolution state machine.
	 *  If a platform should not use resolution, call DisableAddressResolution() in your constructor
	 */
	EAddressResolutionState ResolutionState = EAddressResolutionState::None;

	/** Whether the connection has tried to send a packet. Kept beside ResolutionState, which each send reads as well. */
	bool bPacketSent = false;

	/** Socket-level state of one race candidate. */
	struct FRaceCandidateIo
	{
		TSharedRef<FInternetAddr> Address;
		TSharedPtr<FSocket> Socket;
		TArray<uint8> LatestDatagram;
		bool bHardFailureLogged = false;
		/** Whether the race has sent the candidate a datagram. */
		bool bSent = false;
	};

	/** Returns the bind socket of Protocol's family, or null when the driver bound none. */
	TSharedPtr<FSocket> FindBindSocket(FName Protocol) const;
	/**
	 * Returns the addresses a race runs on: those of a family with a bind socket, at most net.AddressSelection.MaxAddressesPerFamily of each,
	 * link-local ones expanded to their per-interface copies, at most MaxHostListEntries in all. Converts IPv4-mapped IPv6 addresses to IPv4
	 * before it counts them.
	 */
	TArray<TSharedRef<FInternetAddr>> SelectRaceAddresses(ISocketSubsystem& SocketSubsystem, const TArray<TSharedRef<FInternetAddr>>& InAddresses) const;
	/** Connects to the address ChooseUnracedAddress picks, on the driver's bind socket of that address's family. */
	bool ConnectWithoutRace(UIpConnection* Connection, const TArray<TSharedRef<FInternetAddr>>& Addresses, const FString& HostLabel, double Now);
	void SendInitialPacketTo(int32 CandidateId);
	void ReceiveFromCandidates(double Now);
	/** Reports a socket error on a candidate to the race and logs it. Event says what failed, for the log. */
	void OnCandidateHardFailure(int32 CandidateId, const TCHAR* Event, ESocketErrors Error);
	/** Writes the race's demotions to the RTT table and the driver's counters. */
	void ApplyRaceEvents(UIpConnection* Connection, const UE::Net::AddressSelection::FRaceEvents& Events, double Now);
	static void IncrementMetric(UIpConnection* Connection, UE::Net::AddressSelection::EMetric Metric, int64 Amount = 1);
	/**
	 * Records the outcome on the connection and releases the losing sockets, deferred while the connection lives and at once when it is going away
	 * (bAbandoned); an abandoned race counts no AllFailed.
	 */
	void FinishRace(UIpConnection* Connection, bool bAbandoned);
	void RecordMetrics(UIpConnection* Connection, const UE::Net::AddressSelection::FAddressSelectionResult& Result, bool bAbandoned) const;

	TUniquePtr<UE::Net::AddressSelection::FAddressRace> Race;
	/** Indexed by FRaceCandidate::Id. */
	TArray<FRaceCandidateIo> RaceCandidates;
	/** The handshake initial packet as built; resent verbatim. */
	TArray<uint8> InitialPacketBytes;
	ISocketSubsystem* RaceSocketSubsystem = nullptr;
	/** The table's preferred family when the race started, if it applied. */
	TOptional<UE::Net::AddressSelection::EAddressFamily> FamilyHint;
	/** When the first attempt went out and when the winner answered, on the race clock; FinishRace reports the time to the winner from them. */
	TOptional<double> FirstSendAt;
	TOptional<double> WonAt;
	/** The address ConnectWithoutRace chose from several, and when, on the race clock. */
	TSharedPtr<FInternetAddr> UnracedAddress;
	double UnracedAt = 0.0;
	bool bConnectionTimedOut = false;
	/** Whether a receive thread reads the bind sockets; then the race runs on sockets of its own. */
	bool bDriverReadsBindSockets = false;
};
}
