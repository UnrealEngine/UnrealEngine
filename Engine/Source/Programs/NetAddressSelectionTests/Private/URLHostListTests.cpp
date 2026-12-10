// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/EngineBaseTypes.h"
#include <catch2/catch_test_macros.hpp>

namespace
{
	FURL Parse(const TCHAR* Text)
	{
		return FURL(nullptr, Text, TRAVEL_Absolute);
	}
}

TEST_CASE("Net::AddressSelection::URL::SingleHostIsOneEntry", "[Net][AddressSelection]")
{
	const FURL URL = Parse(TEXT("203.0.113.5:7777/Map?Opt=1"));
	REQUIRE_FALSE(URL.HasHostList());
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].Host == TEXT("203.0.113.5"));
	CHECK(Entries[0].Port == 7777);
	CHECK(URL.Map == TEXT("/Map"));
}

TEST_CASE("Net::AddressSelection::URL::DotlessHostnameLeadsAListWithoutAScheme", "[Net][AddressSelection]")
{
	// "localhost:7777" alone reads as a protocol; ahead of a comma it is a host-list entry.
	const FURL URL = Parse(TEXT("localhost:7777,127.0.0.1:7778"));
	REQUIRE(URL.HasHostList());
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Host == TEXT("localhost"));
	CHECK(Entries[0].Port == 7777);
	CHECK(Entries[1].Host == TEXT("127.0.0.1"));
	CHECK(Entries[1].Port == 7778);
}

TEST_CASE("Net::AddressSelection::URL::BracketedIPv6SingleHost", "[Net][AddressSelection]")
{
	// 7778: GetHostPortString omits the default port (7777 in this program's config), so a non-default one shows the bracket and port form.
	const FURL URL = Parse(TEXT("[2001:db8::1]:7778"));
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].Host == TEXT("2001:db8::1"));
	CHECK(Entries[0].Port == 7778);
	CHECK(URL.GetHostPortString() == TEXT("[2001:db8::1]:7778"));
}

TEST_CASE("Net::AddressSelection::URL::ZoneIdentifierInABracketedLiteralIsKept", "[Net][AddressSelection]")
{
	// The RFC 4007 form a user types or pastes (RFC 9844 § 5); FURL does no percent-decoding, so it passes through as written.
	const FURL URL = Parse(TEXT("[fe80::1%12]:7777,[fe80::2%eth0]:7778"));
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Host == TEXT("fe80::1%12"));
	CHECK(Entries[0].Port == 7777);
	CHECK(Entries[1].Host == TEXT("fe80::2%eth0"));
	CHECK(Entries[1].Port == 7778);
}

TEST_CASE("Net::AddressSelection::URL::HostListParsesEachEntry", "[Net][AddressSelection]")
{
	const FURL URL = Parse(TEXT("[2001:db8::1]:7777,203.0.113.5:7778/Map"));
	REQUIRE(URL.HasHostList());
	CHECK(URL.Host == TEXT("[2001:db8::1]:7777,203.0.113.5:7778"));
	CHECK(URL.Port == 7777);
	CHECK(URL.Map == TEXT("/Map"));
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Host == TEXT("2001:db8::1"));
	CHECK(Entries[0].Port == 7777);
	CHECK(Entries[1].Host == TEXT("203.0.113.5"));
	CHECK(Entries[1].Port == 7778);
}

TEST_CASE("Net::AddressSelection::URL::HostListSkipsEmptyEntriesAndTrims", "[Net][AddressSelection]")
{
	const FURL URL = Parse(TEXT("203.0.113.5:7777, [2001:db8::1]:7777,"));
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Host == TEXT("203.0.113.5"));
	CHECK(Entries[1].Host == TEXT("2001:db8::1"));
}

TEST_CASE("Net::AddressSelection::URL::HostListRoundTripsThroughToString", "[Net][AddressSelection]")
{
	const FURL URL = Parse(TEXT("[2001:db8::1]:7777,203.0.113.5:7777/Map?Name=X"));
	const FString Text = URL.ToString();
	const FURL Again = Parse(*Text);
	CHECK(Again.Host == URL.Host);
	CHECK(Again.Port == URL.Port);
	CHECK(Again.Map == URL.Map);
	CHECK(Again.GetHostEntries().Num() == 2);
	CHECK(FCString::Strcmp(Again.GetOption(TEXT("Name="), TEXT("")), TEXT("X")) == 0);
}

TEST_CASE("Net::AddressSelection::URL::HostListSurvivesAFullyQualifiedToString", "[Net][AddressSelection]")
{
	const FURL URL = Parse(TEXT("unreal://[2001:db8::1]:7777,203.0.113.5:7778/Map?Opt=1"));
	CHECK(URL.GetHostPortString() == TEXT("[2001:db8::1]:7777,203.0.113.5:7778"));
	CHECK(URL.ToString(true).EndsWith(TEXT("://[2001:db8::1]:7777,203.0.113.5:7778/Map?Opt=1")));
}

TEST_CASE("Net::AddressSelection::URL::HostListPortIsTheFirstEntrysOrTheDefault", "[Net][AddressSelection]")
{
	// The first entry names no port, so the URL's port stays the default; the second entry's port is its own.
	const FURL URL = Parse(TEXT("203.0.113.5,[2001:db8::1]:7778"));
	CHECK(URL.Port == FURL::UrlConfig.DefaultPort);
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Port == FURL::UrlConfig.DefaultPort);
	CHECK(Entries[1].Port == 7778);
}

TEST_CASE("Net::AddressSelection::URL::HostnameEntriesAreAllowed", "[Net][AddressSelection]")
{
	const FURL URL = Parse(TEXT("game.example.net:7777,203.0.113.5:7777"));
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Host == TEXT("game.example.net"));
}

TEST_CASE("Net::AddressSelection::URL::HostListOfDotlessHostnamesIsStillAHostList", "[Net][AddressSelection]")
{
	// Neither entry has a dot or a bracket, which is what the single-host parser keys on. The scheme is needed as it is for a lone
	// "localhost:7777", which FURL otherwise reads as a protocol.
	const FURL URL = Parse(TEXT("unreal://localhost:7777,localhost:7778/Map"));
	REQUIRE(URL.HasHostList());
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Host == TEXT("localhost"));
	CHECK(Entries[0].Port == 7777);
	CHECK(Entries[1].Port == 7778);
	CHECK(URL.Map == TEXT("/Map"));
}

TEST_CASE("Net::AddressSelection::URL::CommasInOptionsDoNotMakeAHostList", "[Net][AddressSelection]")
{
	// Options come off before the host is read, so a comma in one never reaches the host-list test.
	const FURL URL = Parse(TEXT("203.0.113.5:7777/Map?Teams=1,2"));
	CHECK_FALSE(URL.HasHostList());
	CHECK(URL.Host == TEXT("203.0.113.5"));
	CHECK(URL.Map == TEXT("/Map"));
	CHECK(FCString::Strcmp(URL.GetOption(TEXT("Teams="), TEXT("")), TEXT("1,2")) == 0);
	// A bare map name is not read as a host either way; what matters is that the comma did not make it one.
	const FURL MapOnly = Parse(TEXT("Athena_Terrain?Teams=1,2"));
	CHECK_FALSE(MapOnly.HasHostList());
	CHECK(MapOnly.Host.IsEmpty());
}

TEST_CASE("Net::AddressSelection::URL::PortPastAnInt32IsNoPort", "[Net][AddressSelection]")
{
	// The address owns the port's range: a platform may pack more than a port into the value, so a list keeps values past 65535 and drops
	// only what no int32 holds.
	const FURL URL = Parse(TEXT("203.0.113.5:70000,[2001:db8::1]:65536,203.0.113.6:65535,203.0.113.7:4294967297"));
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 4);
	CHECK(Entries[0].Port == 70000);
	CHECK(Entries[1].Port == 65536);
	CHECK(Entries[2].Port == 65535);
	// 2^32 + 1 is no port (it would read as port 1 if narrowed to 32 bits first), so the entry inherits the first entry's.
	CHECK(Entries[3].Port == 70000);
}

TEST_CASE("Net::AddressSelection::URL::HostListWithANonDefaultPortSerializesEveryPort", "[Net][AddressSelection]")
{
	FURL URL = Parse(TEXT("203.0.113.5,[2001:db8::1]"));
	REQUIRE(URL.HasHostList());
	// As set by a caller, or inherited from a base URL: the entries' text alone would read back at the default port.
	URL.Port = 8000;
	CHECK(URL.GetHostPortString() == TEXT("203.0.113.5:8000,[2001:db8::1]:8000"));
	const FURL Again = Parse(*URL.GetHostPortString());
	const TArray<UE::Net::FHostPort> Entries = Again.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Port == 8000);
	CHECK(Entries[1].Port == 8000);
}

TEST_CASE("Net::AddressSelection::URL::SingleHostPortEdgeCasesKeepTheDefaultPort", "[Net][AddressSelection]")
{
	// The single-host split is ParseHostPort's: a port that is absent, empty, not digits or past an int32 leaves the URL's default port.
	const int32 DefaultPort = FURL::UrlConfig.DefaultPort;
	CHECK(Parse(TEXT("203.0.113.5")).Port == DefaultPort);
	CHECK(Parse(TEXT("203.0.113.5:")).Port == DefaultPort);
	CHECK(Parse(TEXT("203.0.113.5:abc")).Port == DefaultPort);
	CHECK(Parse(TEXT("203.0.113.5:99999999999")).Port == DefaultPort);
	CHECK(Parse(TEXT("203.0.113.5:8000")).Port == 8000);
	const FURL Bare = Parse(TEXT("[2001:db8::1]"));
	CHECK(Bare.Host == TEXT("2001:db8::1"));
	CHECK(Bare.Port == DefaultPort);
	const FURL WithZone = Parse(TEXT("[fe80::1%eth0]:8000"));
	CHECK(WithZone.Host == TEXT("fe80::1%eth0"));
	CHECK(WithZone.Port == 8000);
}

TEST_CASE("Net::AddressSelection::URL::AListWithNoParsableEntryIsInvalid", "[Net][AddressSelection]")
{
	// A list with no parsable entry leaves nothing to connect to, as a lone host that is no host does.
	CHECK_FALSE(Parse(TEXT("[::1]junk")).Valid);
	CHECK_FALSE(Parse(TEXT("[::1]junk,")).Valid);
	CHECK(Parse(TEXT("[::1]junk,203.0.113.5")).Valid);
}

TEST_CASE("Net::AddressSelection::URL::FirstEntrysPortIsTheURLsPort", "[Net][AddressSelection]")
{
	// Not the default: the first entry names a port, so the URL carries it and the entry without one inherits it.
	const FURL URL = Parse(TEXT("203.0.113.5:8000,[2001:db8::1]"));
	CHECK(URL.Port == 8000);
	const TArray<UE::Net::FHostPort> Entries = URL.GetHostEntries();
	REQUIRE(Entries.Num() == 2);
	CHECK(Entries[0].Port == 8000);
	CHECK(Entries[1].Port == 8000);
}
