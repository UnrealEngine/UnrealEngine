// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HostPort.h"
#include <catch2/catch_test_macros.hpp>

namespace
{
	void CheckParse(const TCHAR* Text, const TCHAR* Host, const int32 Port)
	{
		const TOptional<UE::Net::FHostPort> Parsed = UE::Net::ParseHostPort(Text, 7777);
		REQUIRE(Parsed.IsSet());
		CHECK(Parsed->Host == Host);
		CHECK(Parsed->Port == Port);
	}
}

TEST_CASE("Net::AddressSelection::HostPort::HostWithAndWithoutPort", "[Net][AddressSelection]")
{
	CheckParse(TEXT("example.net"), TEXT("example.net"), 7777);
	CheckParse(TEXT("example.net:8000"), TEXT("example.net"), 8000);
	CheckParse(TEXT("203.0.113.5:0"), TEXT("203.0.113.5"), 0);
	CheckParse(TEXT(" 203.0.113.5:65535 "), TEXT("203.0.113.5"), 65535);
	// Several colons: the whole text is the host.
	CheckParse(TEXT("host:7777:8888"), TEXT("host:7777:8888"), 7777);
}

TEST_CASE("Net::AddressSelection::HostPort::IPv6BracketedOrBare", "[Net][AddressSelection]")
{
	CheckParse(TEXT("[2001:db8::1]:8000"), TEXT("2001:db8::1"), 8000);
	CheckParse(TEXT("[2001:db8::1]"), TEXT("2001:db8::1"), 7777);
	CheckParse(TEXT("[fe80::1%eth0]:8000"), TEXT("fe80::1%eth0"), 8000);
	// Brackets pass their contents through as written: inner spaces, and the percent form of a zone (RFC 6874) undecoded.
	CheckParse(TEXT("[ ::1 ]"), TEXT(" ::1 "), 7777);
	CheckParse(TEXT("[fe80::1%25eth0]:7777"), TEXT("fe80::1%25eth0"), 7777);
	// Several colons and no brackets: an address, not a host with a port.
	CheckParse(TEXT("2001:db8::1"), TEXT("2001:db8::1"), 7777);
}

TEST_CASE("Net::AddressSelection::HostPort::AnUnterminatedBracketIsNoEntry", "[Net][AddressSelection]")
{
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT("[::1"), 7777).IsSet());
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT("[2001:db8::1:8000"), 7777).IsSet());
}

TEST_CASE("Net::AddressSelection::HostPort::EmptyBracketsAreNoEntry", "[Net][AddressSelection]")
{
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT("[]"), 7777).IsSet());
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT("[]:8000"), 7777).IsSet());
}

TEST_CASE("Net::AddressSelection::HostPort::PortAlone", "[Net][AddressSelection]")
{
	CheckParse(TEXT(":11111"), TEXT(""), 11111);
	CheckParse(TEXT("[2001:db8::1]:"), TEXT("2001:db8::1"), 7777);
}

TEST_CASE("Net::AddressSelection::HostPort::PortTextThatIsNotAPortLeavesTheDefault", "[Net][AddressSelection]")
{
	CheckParse(TEXT("example.net:abc"), TEXT("example.net"), 7777);
	CheckParse(TEXT("example.net:123.5"), TEXT("example.net"), 7777);
	CheckParse(TEXT("example.net:-1"), TEXT("example.net"), 7777);
	// A value past the usual port range stays: a platform's address may pack more than a port into it; past an int32 it is no port.
	CheckParse(TEXT("example.net:65536"), TEXT("example.net"), 65536);
	CheckParse(TEXT("example.net:99999999999"), TEXT("example.net"), 7777);
	CheckParse(TEXT("example.net:2147483648"), TEXT("example.net"), 7777);
	// Leading zeros are digits.
	CheckParse(TEXT("example.net:000080"), TEXT("example.net"), 80);
}

TEST_CASE("Net::AddressSelection::HostPort::EmptyTextIsUnset", "[Net][AddressSelection]")
{
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT(""), 7777).IsSet());
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT("   "), 7777).IsSet());
}

TEST_CASE("Net::AddressSelection::HostPort::TextAfterABracketedHostThatIsNotAPortIsUnset", "[Net][AddressSelection]")
{
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT("[::1]junk:7777"), 7777).IsSet());
	CHECK_FALSE(UE::Net::ParseHostPort(TEXT("[::1]7777"), 7777).IsSet());
}

TEST_CASE("Net::AddressSelection::HostPort::ToStringBracketsIPv6", "[Net][AddressSelection]")
{
	CHECK(UE::Net::FHostPort{ TEXT("203.0.113.5"), 7777 }.ToString() == TEXT("203.0.113.5:7777"));
	CHECK(UE::Net::FHostPort{ TEXT("2001:db8::1"), 7777 }.ToString() == TEXT("[2001:db8::1]:7777"));
	CHECK(UE::Net::FHostPort{ TEXT("fe80::1%eth0"), 7777 }.ToString() == TEXT("[fe80::1%eth0]:7777"));
	CHECK(UE::Net::FHostPort{ TEXT("example.net"), 80 }.ToString() == TEXT("example.net:80"));
}

TEST_CASE("Net::AddressSelection::HostPort::ParseHostListSplitsTrimsAndCaps", "[Net][AddressSelection]")
{
	const TArray<UE::Net::FHostPort> Entries = UE::Net::ParseHostList(TEXT(" 203.0.113.5:8000, ,[2001:db8::1], example.net "), 7777);
	REQUIRE(Entries.Num() == 3);
	CHECK(Entries[0].Host == TEXT("203.0.113.5"));
	CHECK(Entries[0].Port == 8000);
	CHECK(Entries[1].Host == TEXT("2001:db8::1"));
	CHECK(Entries[1].Port == 7777);
	CHECK(Entries[2].Host == TEXT("example.net"));
	CHECK(UE::Net::ParseHostList(TEXT(""), 7777).IsEmpty());
	CHECK(UE::Net::ParseHostList(TEXT(",,"), 7777).IsEmpty());

	// Beyond the cap, entries are dropped: each one costs whoever connects a socket and a probe.
	FString Many;
	for (int32 Index = 0; Index < UE::Net::MaxHostListEntries + 5; ++Index)
	{
		Many += FString::Printf(TEXT("203.0.113.%d,"), Index + 1);
	}
	const TArray<UE::Net::FHostPort> Capped = UE::Net::ParseHostList(Many, 7777);
	REQUIRE(Capped.Num() == UE::Net::MaxHostListEntries);
	CHECK(Capped.Last().Host == TEXT("203.0.113.16"));
}
