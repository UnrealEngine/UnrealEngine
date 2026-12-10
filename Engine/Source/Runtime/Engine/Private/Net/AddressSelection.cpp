// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/AddressSelection.h"
#include "Algo/Count.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"

namespace UE::Net::AddressSelection
{
	void FRaceConfig::Sanitize()
	{
		ConnectionAttemptDelaySeconds = FMath::Clamp<double>(ConnectionAttemptDelaySeconds, 0.010, 2.0); // RFC 8305 § 5.
		TableConnectionAttemptDelaySeconds = FMath::Clamp<double>(TableConnectionAttemptDelaySeconds, 0.010, 2.0);
		ConnectionAttemptDelayMultiplier = FMath::Clamp<double>(ConnectionAttemptDelayMultiplier, 1.0, 8.0);
		// A demotion needs the leading family's answer to have had time to arrive: one CAD plus a server tick after the second attempt went out.
		// The ceiling bounds how long losing sockets stay open.
		GracePeriodSeconds = FMath::Clamp<double>(GracePeriodSeconds, ConnectionAttemptDelaySeconds + 0.035, 5.0);
	}

	EMetric WinnerRttBandMetric(const double RttSeconds)
	{
		if (RttSeconds < 0.030) { return EMetric::WinnerRttBandUnder30; }
		if (RttSeconds < 0.060) { return EMetric::WinnerRttBandFrom30To60; }
		if (RttSeconds < 0.120) { return EMetric::WinnerRttBandFrom60To120; }
		return EMetric::WinnerRttBandOver120;
	}

	/** The address bytes: viewed in place, or copied into Storage for an implementation without bytes to view. */
	static TConstArrayView<uint8> RawAddressBytes(const FInternetAddr& Address, TArray<uint8>& Storage)
	{
		const TConstArrayView<uint8> Viewed = Address.ViewRawAddress();
		if (!Viewed.IsEmpty())
		{
			return Viewed;
		}
		Storage = Address.GetRawIp();
		return Storage;
	}

	EAddressFamily FamilyOf(const FInternetAddr& Address)
	{
		// An IPv4-mapped address names an IPv4 path, and the table keys it as the IPv4 address.
		TArray<uint8> Copied;
		return Address.GetProtocolType() == FNetworkProtocolTypes::IPv6 && !FInternetAddr::IsIPv4Mapped(RawAddressBytes(Address, Copied))
			? EAddressFamily::IPv6
			: EAddressFamily::IPv4;
	}

	TSharedRef<FInternetAddr> UnmapIPv4(ISocketSubsystem& SocketSubsystem, const TSharedRef<FInternetAddr>& Address)
	{
		TArray<uint8> Copied;
		const TConstArrayView<uint8> Raw = RawAddressBytes(*Address, Copied);
		if (!FInternetAddr::IsIPv4Mapped(Raw))
		{
			return Address;
		}
		TSharedRef<FInternetAddr> IPv4 = SocketSubsystem.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		IPv4->SetRawIp(TArray<uint8>(Raw.GetData() + 12, 4));
		IPv4->SetPort(Address->GetPort());
		return IPv4;
	}

	const TCHAR* LexToString(const EAddressFamily Family)
	{
		return Family == EAddressFamily::IPv6 ? TEXT("IPv6") : TEXT("IPv4");
	}

	const TCHAR* LexToString(const ERaceMode Mode)
	{
		return Mode == ERaceMode::Table ? TEXT("Table") : TEXT("Handshake");
	}

	FName GetMetricName(const EMetric Metric)
	{
		static const FName Names[] = {
			FName("AddressSelection.IPv6Wins"),
			FName("AddressSelection.IPv4Wins"),
			FName("AddressSelection.HandshakeMode"),
			FName("AddressSelection.TableMode"),
			FName("AddressSelection.Demotions"),
			FName("AddressSelection.HardFailures"),
			FName("AddressSelection.AllFailed"),
			FName("AddressSelection.WinnerRttBand.Under30"),
			FName("AddressSelection.WinnerRttBand.From30To60"),
			FName("AddressSelection.WinnerRttBand.From60To120"),
			FName("AddressSelection.WinnerRttBand.Over120"),
			FName("AddressSelection.DualStackRaces"),
		};
		static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(EMetric::Count), "one name per metric, in enum order");
		const int32 Index = static_cast<int32>(Metric);
		return Index >= 0 && Index < UE_ARRAY_COUNT(Names) ? Names[Index] : NAME_None;
	}

	TArray<int32> BuildSendOrder(const TArray<FRaceCandidate>& Candidates, const EAddressFamily PreferredFamily)
	{
		// Rank in three groups in turn: measured, unmeasured, demoted. The measured sort on MinRTT, then alternate families after the first;
		// the others sort on an interleaving rank, the preferred family's n-th before the other family's n-th. Ties go to IPv6, then to the lower Id.
		struct FRank { int32 Id; int32 Group; double Key; EAddressFamily Family; };
		TArray<FRank> Ranks;
		Ranks.Reserve(Candidates.Num());
		int32 NumPerFamily[2][2] = {};
		for (const FRaceCandidate& Candidate : Candidates)
		{
			FRank& Rank = Ranks.AddDefaulted_GetRef();
			Rank.Id = Candidate.Id;
			Rank.Family = Candidate.Family;
			Rank.Group = Candidate.bDemoted ? 2 : Candidate.TableMinRttSeconds.IsSet() ? 0 : 1;
			if (Rank.Group == 0)
			{
				Rank.Key = Candidate.TableMinRttSeconds.GetValue();
			}
			else
			{
				int32& Num = NumPerFamily[Rank.Group - 1][Candidate.Family == EAddressFamily::IPv6];
				Rank.Key = Num * 2 + (Candidate.Family == PreferredFamily ? 0 : 1);
				++Num;
			}
		}
		Ranks.Sort([](const FRank& A, const FRank& B)
		{
			if (A.Group != B.Group) { return A.Group < B.Group; }
			if (A.Key != B.Key) { return A.Key < B.Key; }
			if (A.Family != B.Family) { return A.Family == EAddressFamily::IPv6; }
			return A.Id < B.Id;
		});

		TArray<int32> Order;
		Order.Reserve(Ranks.Num());
		// The lowest measurement leads; each later measured start takes the other family's next, so one family's outage costs one attempt. A family
		// that runs out leaves the rest of the other in its order. RFC 8305 § 4.
		int32 NumMeasured = 0;
		while (NumMeasured < Ranks.Num() && Ranks[NumMeasured].Group == 0)
		{
			++NumMeasured;
		}
		TArray<bool, TInlineAllocator<8>> Taken;
		Taken.AddZeroed(NumMeasured);
		EAddressFamily LastFamily = EAddressFamily::IPv4;
		for (int32 Pick = 0; Pick < NumMeasured; ++Pick)
		{
			int32 Chosen = INDEX_NONE;
			int32 FirstFree = INDEX_NONE;
			for (int32 Index = 0; Index < NumMeasured && Chosen == INDEX_NONE; ++Index)
			{
				if (Taken[Index])
				{
					continue;
				}
				if (FirstFree == INDEX_NONE)
				{
					FirstFree = Index;
				}
				if (Pick == 0 || Ranks[Index].Family != LastFamily)
				{
					Chosen = Index;
				}
			}
			if (Chosen == INDEX_NONE)
			{
				Chosen = FirstFree;
			}
			Taken[Chosen] = true;
			LastFamily = Ranks[Chosen].Family;
			Order.Add(Ranks[Chosen].Id);
		}
		for (int32 Index = NumMeasured; Index < Ranks.Num(); ++Index)
		{
			Order.Add(Ranks[Index].Id);
		}
		return Order;
	}

	bool NeedsZone(const FInternetAddr& Address)
	{
		return Address.GetProtocolType() == FNetworkProtocolTypes::IPv6 && Address.IsLinkLocal() && Address.GetScopeId() == 0;
	}

	/**
	 * Returns the zone indices of the local link-local IPv6 addresses, at most MaxLinkLocalScopesPerAddress. Returns fewer, down to one, to
	 * keep the expanded list within MaxHostListEntries. The list holds one copy per returned index of each of NumNeedingZone addresses, plus
	 * NumOthers entries.
	 */
	static TArray<uint32> ChooseLinkLocalScopes(const TArray<TSharedPtr<FInternetAddr>>& LocalAddresses, const int32 NumNeedingZone,
		const int32 NumOthers)
	{
		TArray<uint32> Scopes;
		for (const TSharedPtr<FInternetAddr>& Local : LocalAddresses)
		{
			if (Scopes.Num() < MaxLinkLocalScopesPerAddress && Local->GetProtocolType() == FNetworkProtocolTypes::IPv6 && Local->IsLinkLocal() && Local->GetScopeId() != 0)
			{
				Scopes.AddUnique(Local->GetScopeId());
			}
		}
		// Every address gets the same number of copies. The slots a remainder leaves stay unused.
		const int32 MaxCopies = FMath::Max((MaxHostListEntries - NumOthers) / FMath::Max(NumNeedingZone, 1), 1);
		Scopes.SetNum(FMath::Min(Scopes.Num(), MaxCopies));
		return Scopes;
	}

	void ExpandLinkLocalScopes(const TArray<TSharedPtr<FInternetAddr>>& LocalAddresses, TArray<TSharedRef<FInternetAddr>>& Addresses)
	{
		const int32 NumNeedingZone = static_cast<int32>(
			Algo::CountIf(Addresses, [](const TSharedRef<FInternetAddr>& Address) { return NeedsZone(*Address); }));
		if (NumNeedingZone == 0)
		{
			return;
		}
		const TArray<uint32> Scopes = ChooseLinkLocalScopes(LocalAddresses, NumNeedingZone, Addresses.Num() - NumNeedingZone);
		if (Scopes.IsEmpty())
		{
			// Nothing to choose between; the address is tried as given and fails like any unreachable one.
			return;
		}

		TArray<TSharedRef<FInternetAddr>> Expanded;
		Expanded.Reserve(Addresses.Num() + NumNeedingZone * (Scopes.Num() - 1));
		for (const TSharedRef<FInternetAddr>& Address : Addresses)
		{
			if (!NeedsZone(*Address))
			{
				Expanded.Add(Address);
				continue;
			}
			for (const uint32 Scope : Scopes)
			{
				TSharedRef<FInternetAddr> Scoped = Address->Clone();
				Scoped->SetScopeId(Scope);
				Expanded.Add(Scoped);
			}
		}
		Addresses = MoveTemp(Expanded);
	}

	void ExpandLinkLocalScopes(ISocketSubsystem& SocketSubsystem, TArray<TSharedRef<FInternetAddr>>& Addresses)
	{
		if (Addresses.ContainsByPredicate([](const TSharedRef<FInternetAddr>& Address) { return NeedsZone(*Address); }))
		{
			TArray<TSharedPtr<FInternetAddr>> LocalAddresses;
			SocketSubsystem.GetLocalAdapterAddresses(LocalAddresses);
			ExpandLinkLocalScopes(LocalAddresses, Addresses);
		}
	}

	/** Returns the parsed address of each entry that is a link-local IPv6 literal without a zone index, and null for every other entry. */
	static TArray<TSharedPtr<FInternetAddr>> ParseEntriesNeedingZone(ISocketSubsystem& SocketSubsystem, const TArray<FHostPort>& Entries)
	{
		TArray<TSharedPtr<FInternetAddr>> NeedingZone;
		NeedingZone.Reserve(Entries.Num());
		for (const FHostPort& Entry : Entries)
		{
			// Parse only entries with a colon: a hostname would cost a failed parse and a warning.
			TSharedPtr<FInternetAddr> Address = Entry.Host.Contains(TEXT(":")) ? SocketSubsystem.GetAddressFromString(Entry.Host) : nullptr;
			NeedingZone.Add(Address.IsValid() && NeedsZone(*Address) ? MoveTemp(Address) : nullptr);
		}
		return NeedingZone;
	}

	void ExpandLinkLocalScopes(ISocketSubsystem& SocketSubsystem, TArray<FHostPort>& Entries)
	{
		// The loop below sets each zone index in turn on a parsed address and writes the address out as text.
		TArray<TSharedPtr<FInternetAddr>> NeedingZone = ParseEntriesNeedingZone(SocketSubsystem, Entries);
		const int32 NumNeedingZone = static_cast<int32>(
			Algo::CountIf(NeedingZone, [](const TSharedPtr<FInternetAddr>& Address) { return Address.IsValid(); }));
		if (NumNeedingZone == 0)
		{
			return;
		}
		TArray<TSharedPtr<FInternetAddr>> LocalAddresses;
		SocketSubsystem.GetLocalAdapterAddresses(LocalAddresses);
		const TArray<uint32> Scopes = ChooseLinkLocalScopes(LocalAddresses, NumNeedingZone, Entries.Num() - NumNeedingZone);
		if (Scopes.IsEmpty())
		{
			return;
		}

		TArray<FHostPort> Expanded;
		Expanded.Reserve(Entries.Num() + NumNeedingZone * (Scopes.Num() - 1));
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			if (!NeedingZone[Index].IsValid())
			{
				Expanded.Add(MoveTemp(Entries[Index]));
				continue;
			}
			for (const uint32 Scope : Scopes)
			{
				NeedingZone[Index]->SetScopeId(Scope);
				Expanded.Add(FHostPort{ NeedingZone[Index]->ToStringWithZone(), Entries[Index].Port });
			}
		}
		Entries = MoveTemp(Expanded);
	}

	EAddressFamily ChoosePreferredFamily(const TArray<FRaceCandidate>& Candidates, const TOptional<EAddressFamily>& Hint)
	{
		bool bIPv6Present = false;
		bool bIPv4Present = false;
		const FRaceCandidate* Fastest = nullptr;
		for (const FRaceCandidate& Candidate : Candidates)
		{
			bIPv6Present |= Candidate.Family == EAddressFamily::IPv6;
			bIPv4Present |= Candidate.Family == EAddressFamily::IPv4;
			if (Candidate.bDemoted || !Candidate.TableMinRttSeconds.IsSet())
			{
				continue;
			}
			const double Rtt = Candidate.TableMinRttSeconds.GetValue();
			if (Fastest == nullptr || Rtt < Fastest->TableMinRttSeconds.GetValue()
				|| (Rtt == Fastest->TableMinRttSeconds.GetValue() && Candidate.Family == EAddressFamily::IPv6))
			{
				Fastest = &Candidate;
			}
		}
		if (!bIPv6Present)
		{
			return EAddressFamily::IPv4;
		}
		if (!bIPv4Present)
		{
			return EAddressFamily::IPv6;
		}
		if (Fastest != nullptr)
		{
			return Fastest->Family;
		}
		return Hint.Get(EAddressFamily::IPv6);
	}

	ERaceMode ChooseMode(const TArray<FRaceCandidate>& Candidates)
	{
		// A demotion is knowledge too: the address did not answer lately, so it goes last and need not hold the race in handshake mode.
		const bool bEveryCandidateKnown = !Candidates.IsEmpty() && !Candidates.ContainsByPredicate(
			[](const FRaceCandidate& Candidate) { return !Candidate.TableMinRttSeconds.IsSet() && !Candidate.bDemoted; });
		return bEveryCandidateKnown ? ERaceMode::Table : ERaceMode::Handshake;
	}

	bool FAddressRace::HasAnswered(const int32 CandidateId) const
	{
		const FCandidateState* State = Find(CandidateId);
		return State != nullptr && State->State == EState::Answered;
	}

	bool FAddressRace::HasFailed(const int32 CandidateId) const
	{
		const FCandidateState* State = Find(CandidateId);
		return State != nullptr && State->State == EState::Failed;
	}

	bool FAddressRace::CanReturnToRace(const int32 CandidateId) const
	{
		const FCandidateState* State = Find(CandidateId);
		return State != nullptr && CanReturnToRace(*State);
	}

	bool FAddressRace::CanReturnToRace(const FCandidateState& State) const
	{
		// A candidate that failed before its first send stays dropped.
		return State.State == EState::Failed && State.FirstSendTime >= 0.0 && Config.bRetryHardFailures && !Winner.IsSet();
	}

	TOptional<double> FAddressRace::GetFirstSendTime() const
	{
		TOptional<double> Earliest;
		for (const FCandidateState& State : States)
		{
			if (State.FirstSendTime >= 0.0 && (!Earliest.IsSet() || State.FirstSendTime < Earliest.GetValue()))
			{
				Earliest = State.FirstSendTime;
			}
		}
		return Earliest;
	}

	FAddressRace::FAddressRace(TArray<FRaceCandidate> InCandidates, const EAddressFamily InPreferredFamily, const FRaceConfig& InConfig)
		: SendOrder(BuildSendOrder(InCandidates, InPreferredFamily))
		, Config(InConfig)
		, Mode(ChooseMode(InCandidates))
	{
		Config.Sanitize();
		States.Reserve(InCandidates.Num());
		for (FRaceCandidate& Candidate : InCandidates)
		{
			States.AddDefaulted_GetRef().Candidate = MoveTemp(Candidate);
		}
	}

	FAddressRace::FCandidateState* FAddressRace::Find(const int32 CandidateId)
	{
		return const_cast<FCandidateState*>(static_cast<const FAddressRace*>(this)->Find(CandidateId));
	}

	const FAddressRace::FCandidateState* FAddressRace::Find(const int32 CandidateId) const
	{
		return States.FindByPredicate([CandidateId](const FCandidateState& S) { return S.Candidate.Id == CandidateId; });
	}

	int32 FAddressRace::NumAttemptsInFlight() const
	{
		return static_cast<int32>(Algo::CountIf(States, [](const FCandidateState& State) { return State.State == EState::Sent; }));
	}

	FRaceEvents FAddressRace::Tick(const double Now)
	{
		FRaceEvents Events;

		if (!Winner.IsSet() && !HasAllCandidatesFailed())
		{
			// Staggered starts; with nothing in flight the next one goes out now.
			while (NextSendIndex < SendOrder.Num())
			{
				FCandidateState* State = Find(SendOrder[NextSendIndex]);
				if (State->State == EState::Failed)
				{
					++NextSendIndex;
					continue;
				}
				// Each attempt in flight beyond the first multiplies the delay before the next start; a step never exceeds the 2 s maximum.
				// RFC 8305 § 5.
				const int32 NumInFlight = NumAttemptsInFlight();
				const double BaseDelay = Mode == ERaceMode::Table ? Config.TableConnectionAttemptDelaySeconds : Config.ConnectionAttemptDelaySeconds;
				const double Delay = FMath::Min(BaseDelay * FMath::Pow(Config.ConnectionAttemptDelayMultiplier, static_cast<double>(NumInFlight - 1)), 2.0);
				const double DueTime = NumInFlight > 0 ? (LastSendTime + Delay) : Now;
				if (Now + UE_DOUBLE_SMALL_NUMBER < DueTime)
				{
					break;
				}
				State->State = EState::Sent;
				State->FirstSendTime = Now;
				LastSendTime = Now;
				Events.SendInitialPacketTo.Add(State->Candidate.Id);
				++NextSendIndex;
				// One start per tick keeps the stagger after a long frame.
				break;
			}
		}

		if (Winner.IsSet() && !bWinnerReported)
		{
			Events.Winner = Winner;
			bWinnerReported = true;
		}

		// The grace period waits for the losers' answers; with no attempt in flight there is nothing left to wait for.
		const double GraceFrom = RetriedAt >= 0.0 ? RetriedAt : WonAt;
		if (Winner.IsSet() && !bGraceReported && (NumAttemptsInFlight() == 0 || Now >= GraceFrom + Config.GracePeriodSeconds))
		{
			// The race demotes a leading-family candidate still unanswered when the other family has won, after one more send to it and a second
			// grace period: one lost datagram is not a dead path. A candidate sent last because it is demoted loses by construction and is not
			// demoted again.
			const EAddressFamily LeadFamily = Find(SendOrder[0])->Candidate.Family;
			bool bRetried = false;
			if (Find(Winner.GetValue())->Candidate.Family != LeadFamily)
			{
				for (FCandidateState& State : States)
				{
					// Skip a candidate that has had a hard failure. An ICMP error is a datagram anyone who knows the ports can send, and a
					// demotion on its account would let that sender steer the choice of family.
					if (State.Candidate.Family == LeadFamily && State.State == EState::Sent && !State.Candidate.bDemoted && !State.bHardFailed)
					{
						if (State.bResent)
						{
							Events.Demote.Add(State.Candidate.Id);
						}
						else
						{
							State.bResent = true;
							Events.SendInitialPacketTo.Add(State.Candidate.Id);
							bRetried = true;
						}
					}
				}
			}
			if (bRetried)
			{
				RetriedAt = Now;
			}
			else
			{
				bGraceReported = true;
				Events.bGracePeriodOver = true;
			}
		}

		return Events;
	}

	void FAddressRace::OnAnswer(const int32 CandidateId, const double Now)
	{
		FCandidateState* State = Find(CandidateId);
		if (State == nullptr || (State->State != EState::Sent && !CanReturnToRace(*State)))
		{
			return;
		}
		State->State = EState::Answered;
		State->AnswerTime = Now;
		if (!Winner.IsSet())
		{
			Winner = CandidateId;
			WonAt = Now;
		}
	}

	void FAddressRace::OnHardFailure(const int32 CandidateId)
	{
		// An answer already proved the address reachable; an error after it is stale.
		FCandidateState* State = Find(CandidateId);
		if (State != nullptr && State->State != EState::Answered)
		{
			State->State = EState::Failed;
			State->bHardFailed = true;
		}
	}

	TArray<int32> FAddressRace::OnResend()
	{
		TArray<int32> Targets;
		for (FCandidateState& State : States)
		{
			if (CanReturnToRace(State))
			{
				State.State = EState::Sent;
			}

			if (State.State == EState::Sent)
			{
				State.bResent = true;
				Targets.Add(State.Candidate.Id);
			}
		}
		return Targets;
	}

	bool FAddressRace::HasAllCandidatesFailed() const
	{
		return !States.ContainsByPredicate([](const FCandidateState& S) { return S.State != EState::Failed; });
	}

	bool FAddressRace::IsLost() const
	{
		return !Config.bRetryHardFailures && HasAllCandidatesFailed();
	}

	bool FAddressRace::HadHardFailure(const int32 CandidateId) const
	{
		const FCandidateState* State = Find(CandidateId);
		return State != nullptr && State->bHardFailed;
	}

	TOptional<double> FAddressRace::GetHandshakeRttSeconds(const int32 CandidateId) const
	{
		const FCandidateState* State = Find(CandidateId);
		if (State == nullptr || State->State != EState::Answered || State->bResent)
		{
			return {};
		}
		return State->AnswerTime - State->FirstSendTime;
	}

	static FString KeyOf(const FInternetAddr& Address)
	{
		// A link-local address is a different endpoint on each interface. Leave the port out. Servers on one host share one network path.
		return Address.ToStringWithZone();
	}

	static bool IsLive(const double At, const double Now, const double Expiry)
	{
		return At >= 0.0 && (Now - At) < Expiry;
	}

	static bool IsGlobalIPv4(const uint8 A, const uint8 B)
	{
		return
			// Loopback
			A != 127
			// Private (RFC 1918)
			&& A != 10
			&& !(A == 172 && (B & 0xf0) == 16)
			&& !(A == 192 && B == 168)
			// Carrier-grade NAT (RFC 6598)
			&& !(A == 100 && (B & 0xc0) == 64)
			// Link-local
			&& !(A == 169 && B == 254);
	}

	/** Whether the address is of an IP family; a platform relay's address reports its own protocol name. */
	static bool IsIPAddress(const FInternetAddr& Address)
	{
		const FName Protocol = Address.GetProtocolType();
		return Protocol == FNetworkProtocolTypes::IPv4 || Protocol == FNetworkProtocolTypes::IPv6;
	}

	static bool IsIPv6Loopback(const TConstArrayView<uint8> Raw)
	{
		static constexpr uint8 Loopback[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
		return Raw.Num() == 16 && FMemory::Memcmp(Raw.GetData(), Loopback, 16) == 0;
	}

	static bool IsGlobalUnicast(const FInternetAddr& Address)
	{
		TArray<uint8> Copied;
		const TConstArrayView<uint8> Raw = RawAddressBytes(Address, Copied);
		if (Raw.Num() == 4)
		{
			return IsGlobalIPv4(Raw[0], Raw[1]);
		}
		if (Raw.Num() == 16)
		{
			if (FInternetAddr::IsIPv4Mapped(Raw))
			{
				return IsGlobalIPv4(Raw[12], Raw[13]);
			}
			return
				!IsIPv6Loopback(Raw)
				// Unique local (ULA; fc00::/7)
				&& (Raw[0] & 0xfe) != 0xfc
				// Link-local (fe80::/10)
				&& !(Raw[0] == 0xfe && (Raw[1] & 0xc0) == 0x80);
		}
		// No address bytes to rule out.
		return true;
	}

	FAddressRttTable& FAddressRttTable::Get()
	{
		static FAddressRttTable Instance;
		return Instance;
	}

	FAddressRttTable::FAddressRttTable(const FTableConfig& InConfig)
		: Config(InConfig)
	{
		Config.MaxEntries = FMath::Max(Config.MaxEntries, 1);
		NetworkChangeHandle = FCoreDelegates::OnNetworkConnectionChanged.AddLambda([this](ENetworkConnectionType) { Flush(FPlatformTime::Seconds()); });
	}

	FAddressRttTable::~FAddressRttTable()
	{
		if (NetworkChangeHandle.IsValid())
		{
			FCoreDelegates::OnNetworkConnectionChanged.Remove(NetworkChangeHandle);
		}
	}

	FAddressRttTable::FEntry& FAddressRttTable::Touch(const FInternetAddr& Address, const double Now)
	{
		const FString Key = KeyOf(Address);
		FEntry* Entry = Entries.Find(Key);
		if (Entry == nullptr)
		{
			if (Entries.Num() >= Config.MaxEntries)
			{
				const FString* OldestKey = nullptr;
				double Oldest = TNumericLimits<double>::Max();
				for (const TPair<FString, FEntry>& Pair : Entries)
				{
					if (Pair.Value.LastTouched < Oldest)
					{
						Oldest = Pair.Value.LastTouched;
						OldestKey = &Pair.Key;
					}
				}
				if (LIKELY(OldestKey != nullptr))
				{
					// A copy: the key is removed with its entry.
					Entries.Remove(FString(*OldestKey));
				}
			}
			Entry = &Entries.Add(Key);
			Entry->Family = FamilyOf(Address);
			Entry->bGlobal = IsGlobalUnicast(Address);
		}
		Entry->LastTouched = Now;
		return *Entry;
	}

	const FAddressRttTable::FEntry* FAddressRttTable::FindEntry(const FInternetAddr& Address, const double Now) const
	{
		FEntry* Entry = Entries.Find(KeyOf(Address));
		if (Entry != nullptr)
		{
			// Reads count as use for the LRU.
			Entry->LastTouched = Now;
		}
		return Entry;
	}

	void FAddressRttTable::PushMinRtt(const FString& AddressText, const double MinRttSeconds, const double Now)
	{
		ISocketSubsystem* const SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		const TSharedPtr<FInternetAddr> Address = SocketSubsystem != nullptr ? SocketSubsystem->GetAddressFromString(AddressText) : nullptr;
		if (Address.IsValid() && Address->IsValid())
		{
			PushMinRtt(*Address, MinRttSeconds, Now, Now);
		}
	}

	void FAddressRttTable::PushMinRtt(const FInternetAddr& Address, const double MinRttSeconds, const double ObservedAtSeconds, const double Now)
	{
		// A relay's round-trip time says nothing about either IP family.
		if (!IsIPAddress(Address))
		{
			return;
		}
		FScopeLock ScopeLock(&Lock);
		// Nothing from before the last flush, and nothing already older than an entry may be: it could replace a live minimum with an expired one.
		if (ObservedAtSeconds < FlushedAt || !IsLive(ObservedAtSeconds, Now, Config.EntryExpirySeconds))
		{
			return;
		}
		FEntry& Entry = Touch(Address, Now);
		// Dated by when the minimum was observed, not by the last push, so a family that keeps winning is still re-measured when its entry expires.
		if (!IsLive(Entry.MinRttAt, Now, Config.EntryExpirySeconds) || MinRttSeconds < Entry.MinRttSeconds)
		{
			Entry.MinRttSeconds = MinRttSeconds;
			Entry.MinRttAt = ObservedAtSeconds;
		}
		// A round trip is proof of life; a demoted address that answered would otherwise go last for the rest of its demotion. An observation
		// from before the demotion proves nothing about it.
		if (ObservedAtSeconds >= Entry.DemotedAt)
		{
			Entry.DemotedAt = -1.0;
		}
	}

	void FAddressRttTable::Demote(const FInternetAddr& Address, const double SentAtSeconds, const double Now)
	{
		// A relay's demotion says nothing about either IP family.
		if (!IsIPAddress(Address))
		{
			return;
		}
		FScopeLock ScopeLock(&Lock);
		if (SentAtSeconds < FlushedAt)
		{
			return;
		}
		Touch(Address, Now).DemotedAt = Now;
	}

	void FAddressRttTable::Restore(const FInternetAddr& Address)
	{
		// A relay's answer says nothing about either IP family.
		if (!IsIPAddress(Address))
		{
			return;
		}
		FScopeLock ScopeLock(&Lock);
		if (FEntry* Entry = Entries.Find(KeyOf(Address)))
		{
			Entry->DemotedAt = -1.0;
		}
	}

	TOptional<double> FAddressRttTable::GetMinRtt(const FInternetAddr& Address, const double Now) const
	{
		FScopeLock ScopeLock(&Lock);
		const FEntry* Entry = FindEntry(Address, Now);
		if (Entry != nullptr && IsLive(Entry->MinRttAt, Now, Config.EntryExpirySeconds))
		{
			return Entry->MinRttSeconds;
		}
		return {};
	}

	bool FAddressRttTable::IsDemoted(const FInternetAddr& Address, const double Now) const
	{
		FScopeLock ScopeLock(&Lock);
		const FEntry* Entry = FindEntry(Address, Now);
		return Entry != nullptr && IsLive(Entry->DemotedAt, Now, Config.DemotionSeconds);
	}

	TOptional<EAddressFamily> FAddressRttTable::GetPreferredFamily(const double Now) const
	{
		FScopeLock ScopeLock(&Lock);
		const FEntry* Lowest = nullptr;
		for (const TPair<FString, FEntry>& Pair : Entries)
		{
			const FEntry& Entry = Pair.Value;
			if (!Entry.bGlobal || !IsLive(Entry.MinRttAt, Now, Config.EntryExpirySeconds) || IsLive(Entry.DemotedAt, Now, Config.DemotionSeconds))
			{
				continue;
			}
			if (Lowest == nullptr || Entry.MinRttSeconds < Lowest->MinRttSeconds
				|| (Entry.MinRttSeconds == Lowest->MinRttSeconds && Entry.Family == EAddressFamily::IPv6))
			{
				Lowest = &Entry;
			}
		}
		return Lowest != nullptr ? Lowest->Family : TOptional<EAddressFamily>();
	}

	void FAddressRttTable::Flush(const double Now)
	{
		FScopeLock ScopeLock(&Lock);
		Entries.Reset();
		FlushedAt = Now;
	}

	int32 ChooseUnracedAddress(const TArray<TSharedRef<FInternetAddr>>& Addresses, const FAddressRttTable& Table, const double Now)
	{
		// Take unmeasured addresses in the caller's order. The table's preferred family is a guess, and this connection has no second attempt
		// to correct it.
		int32 ChosenId = INDEX_NONE;
		TOptional<double> ChosenRtt;
		for (int32 Id = 0; Id < Addresses.Num(); ++Id)
		{
			if (Table.IsDemoted(*Addresses[Id], Now))
			{
				continue;
			}
			const TOptional<double> Rtt = Table.GetMinRtt(*Addresses[Id], Now);
			if (ChosenId == INDEX_NONE || (Rtt.IsSet() && (!ChosenRtt.IsSet() || Rtt.GetValue() < ChosenRtt.GetValue())))
			{
				ChosenId = Id;
				ChosenRtt = Rtt;
			}
		}
		// Return the first address when every address is demoted.
		return ChosenId != INDEX_NONE ? ChosenId : 0;
	}
}
