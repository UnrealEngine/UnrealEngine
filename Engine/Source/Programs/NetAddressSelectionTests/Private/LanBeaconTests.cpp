// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "IPAddress.h"
#include "Online/LANBeacon.h"
#include "Online/NboSerializer.h"
#include "SocketSubsystem.h"
#include <catch2/catch_test_macros.hpp>
// SKIP expands to Catch::Detail::Unreachable, which catch_test_macros.hpp does not declare.
#include <catch2/internal/catch_unreachable.hpp>

namespace
{
	// Polls the beacon for up to a second.
	int32 ReceiveWithin(FLanBeacon& Beacon, uint8* Buffer, const int32 BufferSize)
	{
		for (int32 Attempt = 0; Attempt < 50; ++Attempt)
		{
			const int32 Read = Beacon.ReceivePacket(Buffer, BufferSize);
			if (Read > 0)
			{
				return Read;
			}
			FPlatformProcess::Sleep(0.02f);
		}
		return 0;
	}
}

TEST_CASE("Net::AddressSelection::LanBeacon::GroupReachesAnotherBeaconOnTheHost", "[Net][AddressSelection]")
{
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	FLanBeacon Host;
	FLanBeacon Searcher;
	if (!Host.Init(14099) || !Searcher.Init(14099))
	{
		SKIP("the LAN beacon could not bind its sockets or join its groups here");
	}

	uint8 Query[] = { 1, 2, 3, 4 };
	REQUIRE(Searcher.BroadcastPacket(Query, sizeof(Query)));
	uint8 Buffer[64];
	const int32 Read = ReceiveWithin(Host, Buffer, sizeof(Buffer));
	REQUIRE(Read == sizeof(Query));
	CHECK(FMemory::Memcmp(Buffer, Query, sizeof(Query)) == 0);
}

TEST_CASE("Net::AddressSelection::LanBeacon::ARejoinIsDueOnceItsIntervalHasPassedAndKeepsTheGroupReachable", "[Net][AddressSelection]")
{
	TGuardConsoleVariable<int32> EnableIPv6(TEXT("net.DisableIPv6"), 0);
	FLanBeacon::FSettings Settings;
	Settings.RejoinSeconds = 2.0;
	FLanBeacon Host;
	FLanBeacon Searcher;
	if (!Host.Init(14097, Settings) || !Searcher.Init(14097, Settings))
	{
		SKIP("the LAN beacon could not bind its sockets or join its groups here");
	}

	// Init stamped the join; the offsets leave room for a slow Init on either side of the 2 s interval.
	const double Now = FPlatformTime::Seconds();
	CHECK(Host.RefreshMemberships(Now + 0.5) == INDEX_NONE);
	REQUIRE(Host.NumMemberships() > 0);
	CHECK(Host.RefreshMemberships(Now + 10.0) == Host.NumMemberships());
	CHECK(Host.RefreshMemberships(Now + 10.5) == INDEX_NONE);

	uint8 Query[] = { 5, 6, 7, 8 };
	REQUIRE(Searcher.BroadcastPacket(Query, sizeof(Query)));
	uint8 Buffer[64];
	REQUIRE(ReceiveWithin(Host, Buffer, sizeof(Buffer)) == sizeof(Query));
	CHECK(FMemory::Memcmp(Buffer, Query, sizeof(Query)) == 0);
}

TEST_CASE("Net::AddressSelection::LanBeacon::BroadcastFallbackReachesAnotherBeaconWhenNoGroupJoins", "[Net][AddressSelection]")
{
	TGuardConsoleVariable<int32> DisableIPv6(TEXT("net.DisableIPv6"), 1);
	FLanBeacon::FSettings Settings;
	Settings.MulticastGroupIPv4 = TEXT("not an address");
	Settings.bBroadcastIPv4 = false;
	FLanBeacon Host;
	FLanBeacon Searcher;
	if (!Host.Init(14098, Settings) || !Searcher.Init(14098, Settings))
	{
		SKIP("the LAN beacon could not bind its sockets or join its groups here");
	}

	uint8 Query[] = { 9, 8, 7 };
	REQUIRE(Searcher.BroadcastPacket(Query, sizeof(Query)));
	uint8 Buffer[64];
	REQUIRE(ReceiveWithin(Host, Buffer, sizeof(Buffer)) == sizeof(Query));
	CHECK(FMemory::Memcmp(Buffer, Query, sizeof(Query)) == 0);
}

TEST_CASE("Net::AddressSelection::LanBeacon::AHostileAddressLengthOverflowsWithoutAllocating", "[Net][AddressSelection]")
{
	// A LAN peer's packet names its own address length; one past the buffer is an overflow before any memory is asked for.
	uint8 Packet[12] = { 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 0 };
	FNboSerializeFromBuffer Reader(Packet, sizeof(Packet));
	TSharedRef<FInternetAddr> Address = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
	Reader >> *Address;
	CHECK(Reader.HasOverflow());
}
