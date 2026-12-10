// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/AddressSelection.h"
#include "Misc/CoreDelegates.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "TestAddr.h"
#include <catch2/catch_test_macros.hpp>

using namespace UE::Net::AddressSelection;

TEST_CASE("Net::AddressSelection::Table::KeyIgnoresPort", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 15000), 0.040, 10.0, 10.0);
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 11.0).GetValue() == 0.040);
}

TEST_CASE("Net::AddressSelection::Table::AnIPv4MappedAddressIsOfTheIPv4Family", "[Net][AddressSelection]")
{
	// The table keys a mapped address as the IPv4 address it carries; its family vote has to agree.
	CHECK(FamilyOf(*Addr(TEXT("::ffff:203.0.113.5"), 7777)) == EAddressFamily::IPv4);
	CHECK(FamilyOf(*Addr(TEXT("2001:db8::5"), 7777)) == EAddressFamily::IPv6);
}

TEST_CASE("Net::AddressSelection::Table::LinkLocalEntriesAreKeyedByZone", "[Net][AddressSelection]")
{
	// The same link-local address on two interfaces is two endpoints: a measurement or demotion on one says nothing about the other.
	FAddressRttTable Table;
	const TSharedRef<FInternetAddr> OnInterface3 = Addr(TEXT("fe80::1"), 7777);
	const TSharedRef<FInternetAddr> OnInterface4 = Addr(TEXT("fe80::1"), 7777);
	OnInterface3->SetScopeId(3);
	OnInterface4->SetScopeId(4);
	Table.PushMinRtt(*OnInterface3, 0.002, 10.0, 10.0);
	Table.Demote(*OnInterface4, 10.0, 10.0);
	CHECK(Table.GetMinRtt(*OnInterface3, 11.0).GetValue() == 0.002);
	CHECK_FALSE(Table.GetMinRtt(*OnInterface4, 11.0).IsSet());
	CHECK(Table.IsDemoted(*OnInterface4, 11.0));
	CHECK_FALSE(Table.IsDemoted(*OnInterface3, 11.0));
}

TEST_CASE("Net::AddressSelection::Table::AMeasurementRestoresADemotedAddress", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TSharedRef<FInternetAddr> A = Addr(TEXT("203.0.113.5"), 7777);
	Table.Demote(*A, 10.0, 10.0);
	REQUIRE(Table.IsDemoted(*A, 11.0));
	Table.PushMinRtt(*A, 0.040, 12.0, 12.0);
	CHECK_FALSE(Table.IsDemoted(*A, 13.0));
	CHECK(Table.GetMinRtt(*A, 13.0).GetValue() == 0.040);
}

TEST_CASE("Net::AddressSelection::Table::ADemotionForASendFromBeforeAFlushIsDropped", "[Net][AddressSelection]")
{
	// The network changed while the race ran: a candidate that went silent on the old network says nothing about the new one.
	FAddressRttTable Table;
	const TSharedRef<FInternetAddr> A = Addr(TEXT("2001:db8::1"), 7777);
	Table.Flush(10.0);
	Table.Demote(*A, 9.0, 10.5);
	CHECK_FALSE(Table.IsDemoted(*A, 11.0));
	Table.Demote(*A, 10.0, 10.5);
	CHECK(Table.IsDemoted(*A, 11.0));
}

TEST_CASE("Net::AddressSelection::Table::AMeasurementFromBeforeADemotionLeavesIt", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TSharedRef<FInternetAddr> A = Addr(TEXT("203.0.113.5"), 7777);
	Table.Demote(*A, 10.0, 10.0);
	// A connection pushes its minimum dated by when it was observed: one from before the demotion changes nothing, one after it restores the address.
	Table.PushMinRtt(*A, 0.030, 9.0, 11.0);
	CHECK(Table.IsDemoted(*A, 11.0));
	Table.PushMinRtt(*A, 0.030, 12.0, 12.0);
	CHECK_FALSE(Table.IsDemoted(*A, 12.0));
}

TEST_CASE("Net::AddressSelection::Table::AnAnswerRestoresWithoutAMeasurement", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TSharedRef<FInternetAddr> A = Addr(TEXT("203.0.113.5"), 7777);
	const TSharedRef<FInternetAddr> Unknown = Addr(TEXT("203.0.113.6"), 7777);
	Table.Demote(*A, 10.0, 10.0);
	Table.Restore(*A);
	Table.Restore(*Unknown);
	CHECK_FALSE(Table.IsDemoted(*A, 11.0));
	CHECK_FALSE(Table.GetMinRtt(*A, 11.0).IsSet());
	CHECK_FALSE(Table.IsDemoted(*Unknown, 11.0));
}

TEST_CASE("Net::AddressSelection::Table::MinRttKeepsTheLowestPush", "[Net][AddressSelection]")
{
	FAddressRttTable Table;
	const TSharedRef<FInternetAddr> A = Addr(TEXT("203.0.113.5"), 7777);
	Table.PushMinRtt(*A, 0.050, 10.0, 10.0);
	Table.PushMinRtt(*A, 0.040, 11.0, 11.0);
	Table.PushMinRtt(*A, 0.060, 12.0, 12.0);
	CHECK(Table.GetMinRtt(*A, 13.0).GetValue() == 0.040);
}

TEST_CASE("Net::AddressSelection::Table::EntriesExpire", "[Net][AddressSelection]")
{
	FTableConfig Config;
	Config.EntryExpirySeconds = 100.0;
	Config.DemotionSeconds = 10.0;
	FAddressRttTable Table(Config);
	const TSharedRef<FInternetAddr> A = Addr(TEXT("203.0.113.5"), 7777);
	Table.PushMinRtt(*A, 0.040, 0.0, 0.0);
	Table.Demote(*A, 0.0, 0.0);
	CHECK(Table.IsDemoted(*A, 9.0));
	CHECK_FALSE(Table.IsDemoted(*A, 11.0));
	CHECK(Table.GetMinRtt(*A, 99.0).IsSet());
	CHECK_FALSE(Table.GetMinRtt(*A, 101.0).IsSet());
}

TEST_CASE("Net::AddressSelection::Table::LruCapEvictsOldest", "[Net][AddressSelection]")
{
	FTableConfig Config;
	Config.MaxEntries = 2;
	FAddressRttTable Table(Config);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.1"), 1), 0.1, 1.0, 1.0);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.2"), 1), 0.1, 2.0, 2.0);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.3"), 1), 0.1, 3.0, 3.0);
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("203.0.113.1"), 1), 3.1).IsSet());
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.2"), 1), 3.1).IsSet());
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.3"), 1), 3.1).IsSet());
}

TEST_CASE("Net::AddressSelection::Table::AReadRefreshesAnEntryForTheLru", "[Net][AddressSelection]")
{
	FTableConfig Config;
	Config.MaxEntries = 2;
	FAddressRttTable Table(Config);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.1"), 1), 0.1, 1.0, 1.0);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.2"), 1), 0.1, 2.0, 2.0);
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.1"), 1), 3.0).IsSet());
	Table.PushMinRtt(*Addr(TEXT("203.0.113.3"), 1), 0.1, 4.0, 4.0);
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.1"), 1), 4.1).IsSet());
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("203.0.113.2"), 1), 4.1).IsSet());
}

TEST_CASE("Net::AddressSelection::Table::FlushOnNetworkChangeClearsEverything", "[Net][AddressSelection]")
{
	FAddressRttTable& Table = FAddressRttTable::Get();
	Table.Flush(0.0);
	// The event flushes at wall-clock time; later tests feed the singleton synthetic times, so it is flushed back to zero on the way out.
	ON_SCOPE_EXIT { FAddressRttTable::Get().Flush(0.0); };
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, 0.0, 0.0);
	FCoreDelegates::OnNetworkConnectionChanged.Broadcast(ENetworkConnectionType::Cell);
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.1).IsSet());
	CHECK_FALSE(Table.GetPreferredFamily(0.1).IsSet());
	// A minimum from before the event is ignored from now on; one observed after it is taken.
	const double Now = FPlatformTime::Seconds();
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, Now - 5.0, Now);
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), Now).IsSet());
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, Now, Now);
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), Now).IsSet());
}

TEST_CASE("Net::AddressSelection::Table::PreferredFamilyIsTheLowestLiveMeasurementNotDemoted", "[Net][AddressSelection]")
{
	FTableConfig Config;
	Config.EntryExpirySeconds = 100.0;
	Config.DemotionSeconds = 50.0;
	FAddressRttTable Table(Config);
	CHECK_FALSE(Table.GetPreferredFamily(0.0).IsSet());
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, 0.0, 0.0);
	Table.PushMinRtt(*Addr(TEXT("2001:db8::5"), 7777), 0.050, 10.0, 10.0);
	CHECK(Table.GetPreferredFamily(20.0) == TOptional<EAddressFamily>(EAddressFamily::IPv4));
	// A demotion takes the lower measurement out of the vote until it expires.
	Table.Demote(*Addr(TEXT("203.0.113.5"), 7777), 20.0, 20.0);
	CHECK(Table.GetPreferredFamily(21.0) == TOptional<EAddressFamily>(EAddressFamily::IPv6));
	CHECK(Table.GetPreferredFamily(71.0) == TOptional<EAddressFamily>(EAddressFamily::IPv4));
	// Each measurement expires on its own clock.
	CHECK(Table.GetPreferredFamily(101.0) == TOptional<EAddressFamily>(EAddressFamily::IPv6));
	CHECK_FALSE(Table.GetPreferredFamily(111.0).IsSet());
}

TEST_CASE("Net::AddressSelection::Table::PreferredFamilyIsTheFastestMeasurementElseTheHintElseIPv6", "[Net][AddressSelection]")
{
	FRaceCandidate V6; V6.Id = 0; V6.Family = EAddressFamily::IPv6;
	FRaceCandidate V4; V4.Id = 1;
	const TOptional<EAddressFamily> NoHint;
	CHECK(ChoosePreferredFamily({ V6, V4 }, NoHint) == EAddressFamily::IPv6);
	CHECK(ChoosePreferredFamily({ V6, V4 }, EAddressFamily::IPv4) == EAddressFamily::IPv4);
	CHECK(ChoosePreferredFamily({ V6, V4 }, EAddressFamily::IPv6) == EAddressFamily::IPv6);
	// A hint for a family that is not offered changes nothing.
	CHECK(ChoosePreferredFamily({ V4 }, EAddressFamily::IPv6) == EAddressFamily::IPv4);
	CHECK(ChoosePreferredFamily({ V6 }, EAddressFamily::IPv4) == EAddressFamily::IPv6);
	// Probes still in flight: whatever has answered so far outranks the hint, and the lowest measurement wins.
	FRaceCandidate V4Measured = V4; V4Measured.TableMinRttSeconds = 0.050;
	CHECK(ChoosePreferredFamily({ V6, V4Measured }, EAddressFamily::IPv6) == EAddressFamily::IPv4);
	FRaceCandidate V6Measured = V6; V6Measured.TableMinRttSeconds = 0.040;
	CHECK(ChoosePreferredFamily({ V6Measured, V4Measured }, EAddressFamily::IPv4) == EAddressFamily::IPv6);
	FRaceCandidate V6Slow = V6; V6Slow.Id = 2; V6Slow.TableMinRttSeconds = 0.080;
	CHECK(ChoosePreferredFamily({ V6Slow, V4Measured, V6 }, NoHint) == EAddressFamily::IPv4);
}

TEST_CASE("Net::AddressSelection::Table::ModeIsTableOnlyWhenEveryCandidateIsKnown", "[Net][AddressSelection]")
{
	FRaceCandidate V6Measured; V6Measured.Id = 0; V6Measured.Family = EAddressFamily::IPv6; V6Measured.TableMinRttSeconds = 0.040;
	FRaceCandidate V4Measured; V4Measured.Id = 1; V4Measured.TableMinRttSeconds = 0.050;
	FRaceCandidate V4Unmeasured; V4Unmeasured.Id = 2;
	FRaceCandidate V6Demoted; V6Demoted.Id = 3; V6Demoted.Family = EAddressFamily::IPv6; V6Demoted.bDemoted = true;
	CHECK(ChooseMode({ V6Measured, V4Measured }) == ERaceMode::Table);
	CHECK(ChooseMode({ V6Measured, V4Unmeasured }) == ERaceMode::Handshake);
	// A demotion is knowledge: a link-local copy on the wrong interface, or a dead address, does not keep the race in handshake mode.
	CHECK(ChooseMode({ V6Measured, V4Measured, V6Demoted }) == ERaceMode::Table);
	// A second address of a measured family is compared on its own merits, so it has to be measured too.
	CHECK(ChooseMode({ V6Measured, V4Measured, V4Unmeasured }) == ERaceMode::Handshake);
	CHECK(ChooseMode({ V6Measured }) == ERaceMode::Table);
	CHECK(ChooseMode({}) == ERaceMode::Handshake);
}

TEST_CASE("Net::AddressSelection::Table::HigherPushesDoNotKeepAMinRttAlive", "[Net][AddressSelection]")
{
	FTableConfig Config;
	Config.EntryExpirySeconds = 100.0;
	FAddressRttTable Table(Config);
	const TSharedRef<FInternetAddr> A = Addr(TEXT("203.0.113.5"), 7777);
	Table.PushMinRtt(*A, 0.025, 0.0, 0.0);
	Table.PushMinRtt(*A, 0.060, 90.0, 90.0);
	CHECK(Table.GetMinRtt(*A, 99.0).GetValue() == 0.025);
	// The 25 ms observation is what expires; the later, higher push did not restart its clock.
	CHECK_FALSE(Table.GetMinRtt(*A, 101.0).IsSet());
	Table.PushMinRtt(*A, 0.060, 102.0, 102.0);
	CHECK(Table.GetMinRtt(*A, 103.0).GetValue() == 0.060);
}

TEST_CASE("Net::AddressSelection::Table::MinimumObservedBeforeAFlushIsIgnored", "[Net][AddressSelection]")
{
	// A probe reply or a connection's tracker minimum from before a network change says nothing about the network now in use.
	FAddressRttTable Table;
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, 5.0, 5.0);
	Table.Flush(10.0);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, 9.0, 11.0);
	CHECK_FALSE(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 11.0).IsSet());
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.050, 10.5, 11.0);
	REQUIRE(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 11.0).IsSet());
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 11.0).GetValue() == 0.050);
}

TEST_CASE("Net::AddressSelection::Table::MinimumOlderThanAnEntryCannotReplaceALiveOne", "[Net][AddressSelection]")
{
	// A connection's tracker can carry a minimum older than the entry expiry; pushed as observed then, it would leave the entry expired.
	FTableConfig Config;
	Config.EntryExpirySeconds = 100.0;
	FAddressRttTable Table(Config);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.050, 1000.0, 1000.0);
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, 800.0, 1001.0);
	REQUIRE(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 1001.0).IsSet());
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 1001.0).GetValue() == 0.050);
}

TEST_CASE("Net::AddressSelection::Table::TextThatIsNotAnAddressRecordsNothing", "[Net][AddressSelection]")
{
	// Two entries fill the table: recording the text under any key would have evicted the first.
	FTableConfig Config;
	Config.MaxEntries = 2;
	FAddressRttTable Table(Config);
	Table.PushMinRtt(TEXT("203.0.113.5"), 0.040, 10.0);
	Table.PushMinRtt(TEXT("2001:db8::5"), 0.050, 11.0);
	Table.PushMinRtt(TEXT("game.example.net"), 0.030, 12.0);
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 13.0).GetValue() == 0.040);
	CHECK(Table.GetMinRtt(*Addr(TEXT("2001:db8::5"), 7777), 13.0).GetValue() == 0.050);
}

TEST_CASE("Net::AddressSelection::Table::ARelayAddressRecordsNothing", "[Net][AddressSelection]")
{
	// One entry fills the table: recording the relay's round-trip time or demotion would have evicted the IPv4 entry; and a relay votes for no
	// family.
	FTableConfig Config;
	Config.MaxEntries = 1;
	FAddressRttTable Table(Config);
	Table.PushMinRtt(FRelayAddr(), 0.001, 10.0, 10.0);
	CHECK_FALSE(Table.GetPreferredFamily(11.0).IsSet());
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, 11.0, 11.0);
	Table.PushMinRtt(FRelayAddr(), 0.001, 12.0, 12.0);
	Table.Demote(FRelayAddr(), 12.0, 12.0);
	CHECK(Table.GetMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 13.0).GetValue() == 0.040);
	CHECK_FALSE(Table.IsDemoted(*Addr(TEXT("203.0.113.5"), 7777), 13.0));
	CHECK(Table.GetPreferredFamily(13.0) == TOptional<EAddressFamily>(EAddressFamily::IPv4));
}

TEST_CASE("Net::AddressSelection::Table::AMappedPrivateAddressDoesNotVoteForAFamily", "[Net][AddressSelection]")
{
	// The table judges a mapped address by the IPv4 address it carries: private, it says nothing about the Internet; global, it votes for IPv4.
	FAddressRttTable Table;
	Table.PushMinRtt(*Addr(TEXT("::ffff:10.0.0.1"), 7777), 0.001, 10.0, 10.0);
	CHECK_FALSE(Table.GetPreferredFamily(11.0).IsSet());
	Table.PushMinRtt(*Addr(TEXT("::ffff:203.0.113.5"), 7777), 0.040, 10.0, 10.0);
	CHECK(Table.GetPreferredFamily(11.0) == TOptional<EAddressFamily>(EAddressFamily::IPv4));
}

TEST_CASE("Net::AddressSelection::Table::PreferredFamilySkipsLocalAddressesAndTiesToIPv6", "[Net][AddressSelection]")
{
	// A LAN or PIE server answers in a millisecond over one family; that says nothing about the family to lead with on the Internet.
	FAddressRttTable Table;
	for (const TCHAR* Local : { TEXT("127.0.0.1"), TEXT("10.0.0.5"), TEXT("172.16.0.5"), TEXT("192.168.1.5"), TEXT("100.64.0.5"), TEXT("169.254.1.5") })
	{
		Table.PushMinRtt(*Addr(Local, 7777), 0.001, 10.0, 10.0);
	}
	for (const TCHAR* Local : { TEXT("::1"), TEXT("fd00::5"), TEXT("fe80::5") })
	{
		Table.PushMinRtt(*Addr(Local, 7777), 0.001, 10.0, 10.0);
	}
	CHECK_FALSE(Table.GetPreferredFamily(11.0).IsSet());
	// The measured addresses still read back; only the preference ignores them.
	CHECK(Table.GetMinRtt(*Addr(TEXT("10.0.0.5"), 7777), 11.0).GetValue() == 0.001);
	Table.PushMinRtt(*Addr(TEXT("2001:db8::5"), 7777), 0.050, 10.0, 10.0);
	CHECK(Table.GetPreferredFamily(11.0) == TOptional<EAddressFamily>(EAddressFamily::IPv6));
	Table.PushMinRtt(*Addr(TEXT("203.0.113.5"), 7777), 0.040, 10.0, 10.0);
	CHECK(Table.GetPreferredFamily(11.0) == TOptional<EAddressFamily>(EAddressFamily::IPv4));
	// Equal minima tie to IPv6.
	Table.PushMinRtt(*Addr(TEXT("2001:db8::6"), 7777), 0.040, 10.0, 10.0);
	CHECK(Table.GetPreferredFamily(11.0) == TOptional<EAddressFamily>(EAddressFamily::IPv6));
}
