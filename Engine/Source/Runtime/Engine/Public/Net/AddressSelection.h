// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"
#include "HostPort.h"
#include "Misc/Optional.h"
#include "Net/AddressSelectionTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FInternetAddr;
class ISocketSubsystem;

/**
 * Client-side selection among several addresses for one server, per Happy Eyeballs (RFC 8305): the race sends attempts in an order the RTT table
 * informs (BuildSendOrder): measured addresses by round-trip time, then unmeasured ones by family, and the first answer wins. FAddressRace is
 * one connection's race.
 */
namespace UE::Net::AddressSelection
{
	struct FRaceConfig
	{
		// Between attempt starts while some candidate is unknown to the table (Handshake mode): RFC 8305's 10 ms floor.
		double ConnectionAttemptDelaySeconds = 0.010;
		// Between attempt starts when the table knows every candidate, measured or demoted (Table mode); a dead lead costs this long before the
		// next attempt.
		double TableConnectionAttemptDelaySeconds = 0.250;
		// Multiplies the delay once per attempt in flight beyond the first: 1 keeps a constant stagger, 2 spaces the starts 1, 2, 4... delays apart.
		// draft-ietf-happy-happyeyeballs-v3 § 6.
		double ConnectionAttemptDelayMultiplier = 2.0;
		// How long after the win the losers may still answer; the race ends sooner once no attempt is in flight. A leading-family candidate
		// still silent at the end is sent to once more and gets a second period before its demotion.
		double GracePeriodSeconds = 0.200;
		// Whether a candidate that a hard failure dropped can return to the race. The race sends to such a candidate again at each resend by
		// the owner, and counts a challenge from it. This covers a caller that starts connecting before its server has bound the port. The
		// closed port answers with an ICMP unreachable error until the server listens. When false, the race is lost once every candidate has
		// failed.
		bool bRetryHardFailures = true;

		// Clamps the fields to their supported ranges.
		ENGINE_API void Sanitize();
	};

	struct FRaceCandidate
	{
		int32 Id = INDEX_NONE;
		EAddressFamily Family = EAddressFamily::IPv4;
		TOptional<double> TableMinRttSeconds;
		bool bDemoted = false;
	};

	[[nodiscard]] ENGINE_API const TCHAR* LexToString(EAddressFamily Family);
	[[nodiscard]] ENGINE_API const TCHAR* LexToString(ERaceMode Mode);

	/** Counters on every net driver's UNetworkMetricsDatabase, counted by client UIpNetDrivers. */
	enum class EMetric : uint8
	{
		IPv6Wins,
		IPv4Wins,
		HandshakeMode,
		TableMode,
		Demotions,
		HardFailures,
		AllFailed,
		WinnerRttBandUnder30,
		WinnerRttBandFrom30To60,
		WinnerRttBandFrom60To120,
		WinnerRttBandOver120,
		/** Races that offered both families and reached an outcome; the denominator for the Wins counters. */
		DualStackRaces,
		Count
	};

	[[nodiscard]] ENGINE_API FName GetMetricName(EMetric Metric);
	// The WinnerRttBand counter a winner's handshake RTT falls in.
	[[nodiscard]] ENGINE_API EMetric WinnerRttBandMetric(double RttSeconds);
	[[nodiscard]] ENGINE_API EAddressFamily FamilyOf(const FInternetAddr& Address);
	/** Returns the IPv4 address that an IPv4-mapped IPv6 address (::ffff:a.b.c.d) stands for, with its port, and any other address unchanged. */
	[[nodiscard]] ENGINE_API TSharedRef<FInternetAddr> UnmapIPv4(ISocketSubsystem& SocketSubsystem, const TSharedRef<FInternetAddr>& Address);

	struct FRaceEvents
	{
		// Candidates due their first send, and a silent leading-family candidate due its retry.
		TArray<int32> SendInitialPacketTo;
		// The first candidate to answer, on the tick it answered.
		TOptional<int32> Winner;
		// Leading-family candidates silent through two sends while the other family won.
		TArray<int32> Demote;
		// The losers' grace period ended: the owner records the result.
		bool bGracePeriodOver = false;
	};

	/**
	 * Orders the attempts: the measured candidates first, the lowest MinRTT leading and the families alternating after it, each family in MinRTT
	 * order, ties to IPv6; then the unmeasured, families interleaved from PreferredFamily, in the order given within a family; the demoted
	 * candidates last, interleaved the same way. RFC 8305 § 4.
	 */
	[[nodiscard]] ENGINE_API TArray<int32> BuildSendOrder(const TArray<FRaceCandidate>& Candidates, EAddressFamily PreferredFamily);

	// The most copies ExpandLinkLocalScopes makes of one address; each costs a race a socket and a send, and a prober a datagram per round.
	inline constexpr int32 MaxLinkLocalScopesPerAddress = 8;

	/**
	 * Replaces a link-local IPv6 address without a zone index with one copy per local interface that has a link-local address (LocalAddresses), the
	 * first MaxLinkLocalScopesPerAddress of them; scoped and non-link-local addresses stay as given. Makes fewer copies of each replaced
	 * address, down to one, when more would take the list past MaxHostListEntries.
	 */
	ENGINE_API void ExpandLinkLocalScopes(const TArray<TSharedPtr<FInternetAddr>>& LocalAddresses, TArray<TSharedRef<FInternetAddr>>& Addresses);
	/** The same, enumerating the local adapters itself, and only when some address needs a zone. */
	ENGINE_API void ExpandLinkLocalScopes(ISocketSubsystem& SocketSubsystem, TArray<TSharedRef<FInternetAddr>>& Addresses);
	/** The same for host entries: IPv6 literals that need a zone become copies written with theirs; every other entry stays as given. */
	ENGINE_API void ExpandLinkLocalScopes(ISocketSubsystem& SocketSubsystem, TArray<FHostPort>& Entries);
	/** An IPv6 link-local address without a zone: it names a link, not an interface to reach it through. */
	[[nodiscard]] ENGINE_API bool NeedsZone(const FInternetAddr& Address);

	/**
	 * The family to send first: with both present, the family of the lowest measured RTT among the candidates not demoted, ties to IPv6, else
	 * the hint, else IPv6.
	 */
	[[nodiscard]] ENGINE_API EAddressFamily ChoosePreferredFamily(const TArray<FRaceCandidate>& Candidates, const TOptional<EAddressFamily>& Hint);
	// Returns Table when every candidate is known to the table: measured or demoted.
	[[nodiscard]] ENGINE_API ERaceMode ChooseMode(const TArray<FRaceCandidate>& Candidates);

	class FAddressRace
	{
	public:
		ENGINE_API explicit FAddressRace(TArray<FRaceCandidate> InCandidates, EAddressFamily InPreferredFamily, const FRaceConfig& InConfig);

		// Drives the timers; call once per tick.
		[[nodiscard]] ENGINE_API FRaceEvents Tick(double Now);

		// Records a challenge from this candidate; one that answers a resend (OnResend) yields no RTT. A challenge from a candidate that a hard
		// failure dropped counts while the candidate can return to the race. The challenge proves the address reachable.
		ENGINE_API void OnAnswer(int32 CandidateId, double Now);
		// Records an ICMP unreachable error or a send failure on this candidate, and drops the candidate from the race.
		ENGINE_API void OnHardFailure(int32 CandidateId);
		// The owner is about to resend the initial packet; returns the candidates it should go to and marks them resent. Puts the dropped
		// candidates that can return to the race back in it beforehand.
		[[nodiscard]] ENGINE_API TArray<int32> OnResend();

		[[nodiscard]] TOptional<int32> GetWinner() const { return Winner; }
		/** When the first attempt went out, on the race's clock; unset before it. */
		[[nodiscard]] ENGINE_API TOptional<double> GetFirstSendTime() const;
		/** When the winner answered, on the race's clock; unset before a win. */
		[[nodiscard]] TOptional<double> GetWinTime() const
		{
			return Winner.IsSet() ? TOptional<double>(WonAt) : TOptional<double>();
		}
		[[nodiscard]] ENGINE_API bool HasAnswered(int32 CandidateId) const;
		// Whether a hard failure has dropped the candidate and the candidate has not returned to the race since.
		[[nodiscard]] ENGINE_API bool HasFailed(int32 CandidateId) const;
		// Whether a resend would put the candidate back in the race and a challenge from it would count. True for a candidate that a hard
		// failure dropped after its first send, while the race has no winner and the config retries hard failures.
		[[nodiscard]] ENGINE_API bool CanReturnToRace(int32 CandidateId) const;
		[[nodiscard]] ENGINE_API bool HasAllCandidatesFailed() const;
		// Whether every candidate has failed and none will be sent to again.
		[[nodiscard]] ENGINE_API bool IsLost() const;
		// Whether the candidate has had a hard failure during the race. Stays true after the candidate returns to the race.
		[[nodiscard]] ENGINE_API bool HadHardFailure(int32 CandidateId) const;
		[[nodiscard]] const TArray<int32>& GetSendOrder() const { return SendOrder; }
		// Quantized by the server tick and the connection's tick: a figure for the log and the metrics.
		[[nodiscard]] ENGINE_API TOptional<double> GetHandshakeRttSeconds(int32 CandidateId) const;
		[[nodiscard]] ERaceMode GetMode() const { return Mode; }

	private:
		enum class EState : uint8
		{
			Unsent,
			Sent,
			Answered,
			Failed,
		};

		struct FCandidateState
		{
			FRaceCandidate Candidate;
			EState State = EState::Unsent;
			double FirstSendTime = -1.0;
			double AnswerTime = -1.0;
			bool bResent = false;
			bool bHardFailed = false;
		};

		FCandidateState* Find(int32 CandidateId);
		const FCandidateState* Find(int32 CandidateId) const;
		bool CanReturnToRace(const FCandidateState& State) const;
		int32 NumAttemptsInFlight() const;

		TArray<FCandidateState> States;
		TArray<int32> SendOrder;
		FRaceConfig Config;
		ERaceMode Mode;
		double LastSendTime = -1.0;
		int32 NextSendIndex = 0;
		TOptional<int32> Winner;
		double WonAt = -1.0;
		// When the retry to a silent leading-family candidate went out; the second grace period runs from it.
		double RetriedAt = -1.0;
		bool bWinnerReported = false;
		bool bGraceReported = false;
	};

	struct FTableConfig
	{
		double EntryExpirySeconds = 3600.0;
		double DemotionSeconds = 300.0;
		int32 MaxEntries = 64;
	};

	/**
	 * Process-wide, usable from any thread. Keyed by IP, port excluded. Fed by the connections' own round-trip trackers, by a game's probes
	 * (ProbeAddresses) and by its QoS pings; nothing here knows where a measurement came from.
	 */
	class FAddressRttTable
	{
	public:
		[[nodiscard]] ENGINE_API static FAddressRttTable& Get();
		ENGINE_API explicit FAddressRttTable(const FTableConfig& InConfig = FTableConfig());
		ENGINE_API ~FAddressRttTable();

		/**
		 * Keeps the lowest unexpired value, and restores a demoted address. ObservedAtSeconds is when the minimum was measured: one from before the
		 * last flush (a network change) says nothing about the current network and is ignored.
		 */
		ENGINE_API void PushMinRtt(const FInternetAddr& Address, double MinRttSeconds, double ObservedAtSeconds, double Now);
		// As above, for an address written as text and a measurement taken now; text that does not parse as an address records nothing.
		ENGINE_API void PushMinRtt(const FString& AddressText, double MinRttSeconds, double Now);
		// Demotes Address for DemotionSeconds: later races send it last. SentAtSeconds dates the send that went unanswered; one from before the
		// last flush says nothing about the network since.
		ENGINE_API void Demote(const FInternetAddr& Address, double SentAtSeconds, double Now);
		// Restores Address: an answer proved it reachable, though its timing is no measurement.
		ENGINE_API void Restore(const FInternetAddr& Address);

		[[nodiscard]] ENGINE_API TOptional<double> GetMinRtt(const FInternetAddr& Address, double Now) const;
		// Whether Address is demoted now.
		[[nodiscard]] ENGINE_API bool IsDemoted(const FInternetAddr& Address, double Now) const;

		/**
		 * The family to send first to servers with unmeasured addresses: that of the lowest live measurement of a global address not demoted,
		 * ties to IPv6; unset when there is none. Loopback, private (RFC 1918, ULA), carrier-grade NAT and link-local addresses do not count: a LAN server
		 * says nothing about the Internet.
		 */
		[[nodiscard]] ENGINE_API TOptional<EAddressFamily> GetPreferredFamily(double Now) const;

		// Forgets everything; minima observed before Now are ignored from here on. Bound to FCoreDelegates::OnNetworkConnectionChanged.
		ENGINE_API void Flush(double Now);

	private:
		struct FEntry
		{
			double MinRttAt = -1.0;
			double DemotedAt = -1.0;
			double MinRttSeconds = 0.0;
			double LastTouched = -1.0;
			EAddressFamily Family = EAddressFamily::IPv4;
			// Neither loopback, private, CGNAT, ULA nor link-local.
			bool bGlobal = true;
		};

		// Callers hold Lock.
		FEntry& Touch(const FInternetAddr& Address, double Now);
		const FEntry* FindEntry(const FInternetAddr& Address, double Now) const;

		mutable FCriticalSection Lock;
		// Reads refresh LastTouched.
		mutable TMap<FString, FEntry> Entries;
		double FlushedAt = -1.0;
		FTableConfig Config;
		FDelegateHandle NetworkChangeHandle;
	};

	/**
	 * Returns the index of the address for a connection that cannot race: the measured address with the lowest round-trip time among those not
	 * demoted, else the first not demoted, else the first. Addresses holds at least one.
	 */
	[[nodiscard]] ENGINE_API int32 ChooseUnracedAddress(const TArray<TSharedRef<FInternetAddr>>& Addresses, const FAddressRttTable& Table,
		double Now);
}
