// Copyright Epic Games, Inc. All Rights Reserved.

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "HAL/IConsoleManager.h"
#include "Net/AddressSelection.h"
#include "Sockets.h"
#include "TestAddr.h"
#include <catch2/catch_test_macros.hpp>

using namespace UE::Net::AddressSelection;

TEST_CASE("Net::AddressSelection::Sockets::BindAddressesLeadWithTheDualStackAnyAddress", "[Net][AddressSelection]")
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	{
		TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
		TGuardConsoleVariable<int32> DualStack(TEXT("net.ipv6.BindV6Only"), 0);
		TArray<TSharedPtr<FInternetAddr>> Adapters;
		SocketSubsystem->GetLocalAdapterAddresses(Adapters);
		const bool bHasIPv6 = Adapters.ContainsByPredicate([](const TSharedPtr<FInternetAddr>& A) { return A->GetProtocolType() == FNetworkProtocolTypes::IPv6; });
		const TArray<TSharedRef<FInternetAddr>> Bind = SocketSubsystem->GetLocalBindAddresses();
		if (bHasIPv6)
		{
			REQUIRE(Bind.Num() >= 2);
			CHECK(Bind[0]->GetProtocolType() == FNetworkProtocolTypes::IPv6);
			CHECK(Bind[0]->ToString(false) == TEXT("::"));
			CHECK(Bind[1]->GetProtocolType() == FNetworkProtocolTypes::IPv4);
		}
		else
		{
			WARN("no IPv6 interface on this host; the bind list keeps getaddrinfo's order");
		}
	}
	{
		TGuardConsoleVariable<int32> DisableIPv6(TEXT("net.DisableIPv6"), 1);
		const TArray<TSharedRef<FInternetAddr>> Bind = SocketSubsystem->GetLocalBindAddresses();
		REQUIRE(Bind.Num() >= 1);
		CHECK(Bind[0]->GetProtocolType() == FNetworkProtocolTypes::IPv4);
	}
}

TEST_CASE("Net::AddressSelection::Sockets::MappedIPv4PrintsAsIPv4", "[Net][AddressSelection]")
{
	// What a dual-stack socket reports for an IPv4 peer.
	const TSharedRef<FInternetAddr> Mapped = Addr(TEXT("::ffff:203.0.113.5"), 7777);
	REQUIRE(Mapped->GetProtocolType() == FNetworkProtocolTypes::IPv6);
	CHECK(Mapped->ToString(false) == TEXT("203.0.113.5"));
	CHECK(Mapped->ToString(true) == TEXT("203.0.113.5:7777"));
	CHECK_FALSE(Mapped->IsLinkLocal());
	CHECK(Addr(TEXT("::ffff:169.254.1.2"), 7777)->IsLinkLocal());
}

TEST_CASE("Net::AddressSelection::LinkLocal::IsLinkLocalCoversBothFamilies", "[Net][AddressSelection]")
{
	CHECK(Addr(TEXT("fe80::1"))->IsLinkLocal());
	// The end of fe80::/10.
	CHECK(Addr(TEXT("febf::1"))->IsLinkLocal());
	// Site-local, not link-local.
	CHECK_FALSE(Addr(TEXT("fec0::1"))->IsLinkLocal());
	CHECK_FALSE(Addr(TEXT("2001:db8::1"))->IsLinkLocal());
	CHECK(Addr(TEXT("169.254.10.20"))->IsLinkLocal());
	CHECK_FALSE(Addr(TEXT("169.253.10.20"))->IsLinkLocal());
	CHECK_FALSE(Addr(TEXT("203.0.113.5"))->IsLinkLocal());
}

TEST_CASE("Net::AddressSelection::LinkLocal::ScopeIdRoundTripsOnIPv6Only", "[Net][AddressSelection]")
{
	const TSharedRef<FInternetAddr> V6 = Addr(TEXT("fe80::1"), 7777, 12);
	CHECK(V6->GetScopeId() == 12);
	// The text form carries no zone index: a server advertising a link-local address cannot name the client's interface.
	CHECK(V6->ToString(false) == TEXT("fe80::1"));
	const TSharedRef<FInternetAddr> V4 = Addr(TEXT("169.254.10.20"), 7777, 12);
	CHECK(V4->GetScopeId() == 0);
}

TEST_CASE("Net::AddressSelection::LinkLocal::ZoneIdentifierInTextSurvivesParsing", "[Net][AddressSelection]")
{
	// Windows rejects a zone index that names no interface, so the test uses one of the host's own link-local interfaces; a host without one
	// has nothing to check. The adapter enumeration reports IPv6 only while net.DisableIPv6 is off.
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TArray<TSharedPtr<FInternetAddr>> Local;
	SocketSubsystem->GetLocalAdapterAddresses(Local);
	uint32 Scope = 0;
	for (const TSharedPtr<FInternetAddr>& Address : Local)
	{
		if (Address->GetProtocolType() == FNetworkProtocolTypes::IPv6 && Address->IsLinkLocal() && Address->GetScopeId() != 0)
		{
			Scope = Address->GetScopeId();
			break;
		}
	}
	if (Scope == 0)
	{
		WARN("no link-local IPv6 interface on this host; zone identifier parsing not checked");
		return;
	}
	const FString Text = FString::Printf(TEXT("fe80::1%%%u"), Scope);
	// Parsing keeps the zone, which is how a URL entry names the interface when the user knows it...
	const TSharedPtr<FInternetAddr> Resolved = SocketSubsystem->GetAddressFromString(Text);
	REQUIRE(Resolved.IsValid());
	CHECK(Resolved->GetScopeId() == Scope);
	// ...and so does SetIp from text.
	TSharedRef<FInternetAddr> Set = SocketSubsystem->CreateInternetAddr();
	bool bValid = false;
	Set->SetIp(*Text, bValid);
	REQUIRE(bValid);
	CHECK(Set->GetScopeId() == Resolved->GetScopeId());
}

TEST_CASE("Net::AddressSelection::Address::SetIpKeepsThePortWhenTheTextHasAnInvalidOne", "[Net][AddressSelection]")
{
	TSharedRef<FInternetAddr> Address = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
	Address->SetPort(7777);
	bool bValid = false;
	Address->SetIp(TEXT("192.0.2.1:65536"), bValid);
	CHECK(bValid);
	CHECK(Address->GetPort() == 7777);
	Address->SetIp(TEXT("192.0.2.1:8000"), bValid);
	CHECK(bValid);
	CHECK(Address->GetPort() == 8000);
}

TEST_CASE("Net::AddressSelection::LinkLocal::UnscopedAddressBecomesOneCandidatePerLocalInterface", "[Net][AddressSelection]")
{
	// This host has link-local addresses on interfaces 3 and 7, a global address, and an IPv4 link-local address, which has no zone index.
	const TArray<TSharedPtr<FInternetAddr>> Local = { Addr(TEXT("fe80::aaaa"), 0, 3), Addr(TEXT("fe80::bbbb"), 0, 7), Addr(TEXT("2001:db8::9"), 0), Addr(TEXT("169.254.1.1"), 0) };
	TArray<TSharedRef<FInternetAddr>> Addresses = { Addr(TEXT("fe80::1")), Addr(TEXT("203.0.113.5")), Addr(TEXT("fe80::2"), 7778, 5) };
	ExpandLinkLocalScopes(Local, Addresses);
	REQUIRE(Addresses.Num() == 4);
	CHECK(Addresses[0]->ToString(true) == TEXT("[fe80::1]:7777"));
	CHECK(Addresses[0]->GetScopeId() == 3);
	CHECK(Addresses[1]->ToString(true) == TEXT("[fe80::1]:7777"));
	CHECK(Addresses[1]->GetScopeId() == 7);
	CHECK(Addresses[2]->ToString(true) == TEXT("203.0.113.5:7777"));
	// Already scoped: taken as given.
	CHECK(Addresses[3]->GetScopeId() == 5);
	CHECK(Addresses[3]->GetPort() == 7778);
}

TEST_CASE("Net::AddressSelection::LinkLocal::NoLocalLinkLocalInterfaceLeavesTheAddressAlone", "[Net][AddressSelection]")
{
	const TArray<TSharedPtr<FInternetAddr>> Local = { Addr(TEXT("2001:db8::9"), 0), Addr(TEXT("203.0.113.9"), 0) };
	TArray<TSharedRef<FInternetAddr>> Addresses = { Addr(TEXT("fe80::1")), Addr(TEXT("203.0.113.5")) };
	ExpandLinkLocalScopes(Local, Addresses);
	REQUIRE(Addresses.Num() == 2);
	CHECK(Addresses[0]->GetScopeId() == 0);
}

TEST_CASE("Net::AddressSelection::LinkLocal::ExpansionStopsAtMaxScopesPerAddress", "[Net][AddressSelection]")
{
	TArray<TSharedPtr<FInternetAddr>> Local;
	for (uint32 Scope = 1; Scope <= MaxLinkLocalScopesPerAddress + 2; ++Scope)
	{
		Local.Add(Addr(TEXT("fe80::aaaa"), 0, Scope));
	}
	TArray<TSharedRef<FInternetAddr>> Addresses = { Addr(TEXT("fe80::1")) };
	ExpandLinkLocalScopes(Local, Addresses);
	REQUIRE(Addresses.Num() == MaxLinkLocalScopesPerAddress);
	CHECK(Addresses.Last()->GetScopeId() == MaxLinkLocalScopesPerAddress);
}

TEST_CASE("Net::AddressSelection::Sockets::ViewRawAddressIsTheAddressBytes", "[Net][AddressSelection]")
{
	const TSharedRef<FInternetAddr> IPv4 = Addr(TEXT("203.0.113.5"), 7777);
	const TSharedRef<FInternetAddr> IPv6 = Addr(TEXT("2001:db8::1"), 7777);
	CHECK(TArray<uint8>(IPv4->ViewRawAddress()) == IPv4->GetRawIp());
	CHECK(TArray<uint8>(IPv6->ViewRawAddress()) == IPv6->GetRawIp());
	REQUIRE(IPv4->ViewRawAddress().Num() == 4);
	REQUIRE(IPv6->ViewRawAddress().Num() == 16);
	CHECK(IPv6->ViewRawAddress()[15] == 1);
}

TEST_CASE("Net::AddressSelection::Sockets::TypeHashFollowsEquality", "[Net][AddressSelection]")
{
	// The scope is not part of equality, so not of the hash; the port is; an IPv4 address and its mapped form are different keys.
	CHECK(Addr(TEXT("2001:db8::1"), 7777, 3)->GetTypeHash() == Addr(TEXT("2001:db8::1"), 7777, 0)->GetTypeHash());
	CHECK_FALSE(*Addr(TEXT("2001:db8::1"), 7777) == *Addr(TEXT("2001:db8::1"), 7778));
	CHECK(Addr(TEXT("2001:db8::1"), 7777)->GetTypeHash() != Addr(TEXT("2001:db8::1"), 7778)->GetTypeHash());
	CHECK(Addr(TEXT("203.0.113.5"), 7777)->GetTypeHash() != Addr(TEXT("::ffff:203.0.113.5"), 7777)->GetTypeHash());
	CHECK(Addr(TEXT("203.0.113.5"), 7777)->GetTypeHash() == Addr(TEXT("203.0.113.5"), 7777)->GetTypeHash());
}

TEST_CASE("Net::AddressSelection::Sockets::AdapterListFamilies", "[Net][AddressSelection]")
{
	// With IPv6 disabled the adapter list is the IPv4 part of the list with IPv6 enabled, in order.
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TArray<TSharedPtr<FInternetAddr>> IPv4;
	{
		TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
		TArray<TSharedPtr<FInternetAddr>> Enabled;
		SocketSubsystem->GetLocalAdapterAddresses(Enabled);
		IPv4 = Enabled.FilterByPredicate([](const TSharedPtr<FInternetAddr>& A) { return A->GetProtocolType() == FNetworkProtocolTypes::IPv4; });
	}
	{
		TGuardConsoleVariable<int32> DisableIPv6(TEXT("net.DisableIPv6"), 1);
		TArray<TSharedPtr<FInternetAddr>> Disabled;
		SocketSubsystem->GetLocalAdapterAddresses(Disabled);
		REQUIRE(Disabled.Num() == IPv4.Num());
		for (int32 Index = 0; Index < Disabled.Num(); ++Index)
		{
			CHECK(*Disabled[Index] == *IPv4[Index]);
		}
	}
}

TEST_CASE("Net::AddressSelection::Sockets::LookupWithoutAFamilyListsTheDefaultFamilyFirst", "[Net][AddressSelection]")
{
	// The default socket family first, for callers that take the first result into a socket of that family.
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const FAddressInfoResult Result = SocketSubsystem->GetAddressInfo(TEXT("localhost"), nullptr, EAddressInfoFlags::AllResultsWithMapping | EAddressInfoFlags::OnlyUsableAddresses, NAME_None);
	const auto HasFamily = [&Result](const FName Family)
	{
		return Algo::AnyOf(Result.Results, [Family](const FAddressInfoResultData& Data) { return Data.AddressProtocolName == Family; });
	};
	if (Result.ReturnCode != SE_NO_ERROR || !HasFamily(FNetworkProtocolTypes::IPv4) || !HasFamily(FNetworkProtocolTypes::IPv6))
	{
		WARN("localhost did not resolve to both families here; nothing to order");
		return;
	}
	// The platforms this program runs on default to IPv4 sockets; iOS defaults to IPv6 and would list that first.
	const FName FirstFamily = FNetworkProtocolTypes::IPv4;
	bool bSeenOther = false;
	for (const FAddressInfoResultData& Data : Result.Results)
	{
		const bool bOther = Data.AddressProtocolName != FirstFamily;
		CHECK_FALSE((bSeenOther && !bOther));
		bSeenOther |= bOther;
	}
}

TEST_CASE("Net::AddressSelection::Sockets::MulticastJoinRefusesAnInterfaceOfTheOtherFamily", "[Net][AddressSelection]")
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Socket = SocketSubsystem->CreateUniqueSocket(NAME_DGram, TEXT("multicast family test"), FNetworkProtocolTypes::IPv4);
	REQUIRE(Socket.IsValid());
	TSharedRef<FInternetAddr> Any = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Any->SetAnyAddress();
	REQUIRE(Socket->Bind(*Any));
	CHECK_FALSE(Socket->JoinMulticastGroup(*Addr(TEXT("239.255.0.1"), 0), *Addr(TEXT("::1"), 0)));
	CHECK_FALSE(Socket->LeaveMulticastGroup(*Addr(TEXT("239.255.0.1"), 0), *Addr(TEXT("::1"), 0)));
}
