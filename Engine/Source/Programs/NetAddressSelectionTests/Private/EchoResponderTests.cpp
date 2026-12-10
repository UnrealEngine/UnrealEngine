// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/EchoResponder.h"
#include "TestAddr.h"
#include <catch2/catch_test_macros.hpp>

using namespace UE::Net::EchoResponder;

namespace
{

	// The QoS UDP ping datagram: header, time code, magic words.
	TArray<uint8> Probe()
	{
		TArray<uint8> Bytes;
		Bytes.SetNumZeroed(ProbeSizeBytes);
		// Id, sequence, checksum (not verified here), time code.
		Bytes[0] = 0x12; Bytes[1] = 0x34;
		Bytes[2] = 0x00; Bytes[3] = 0x02;
		Bytes[4] = 0xde; Bytes[5] = 0xad;
		Bytes[13] = 0x01;
		for (int32 Index = 14; Index < 18; ++Index) { Bytes[Index] = 0xaa; }
		for (int32 Index = 18; Index < 22; ++Index) { Bytes[Index] = 0xbb; }
		return Bytes;
	}
}

TEST_CASE("Net::EchoResponder::RecognisesTheProbeBySizeAndMagic", "[Net][AddressSelection]")
{
	TArray<uint8> Bytes = Probe();
	CHECK(IsProbe(Bytes.GetData(), Bytes.Num()));
	CHECK_FALSE(IsProbe(Bytes.GetData(), Bytes.Num() - 1));
	Bytes.Add(0);
	CHECK_FALSE(IsProbe(Bytes.GetData(), Bytes.Num()));
	Bytes.Pop();
	// Either magic word changed.
	Bytes[14] = 0xab;
	CHECK_FALSE(IsProbe(Bytes.GetData(), Bytes.Num()));
	Bytes[14] = 0xaa;
	Bytes[21] = 0xbc;
	CHECK_FALSE(IsProbe(Bytes.GetData(), Bytes.Num()));
	// A handshake initial packet is far larger and carries no magic.
	TArray<uint8> Handshake;
	Handshake.SetNumZeroed(1072);
	CHECK_FALSE(IsProbe(Handshake.GetData(), Handshake.Num()));
}

TEST_CASE("Net::EchoResponder::ReplyIsTheProbeMarkedWithTheServerDelayAndIsNotOne", "[Net][AddressSelection]")
{
	const TArray<uint8> Bytes = Probe();
	uint8 Reply[ProbeSizeBytes];
	REQUIRE(MakeReply(Bytes.GetData(), Bytes.Num(), 0.001234, Reply));
	// Id, sequence and time code come back as sent; the checksum changes; the server's delay in microseconds, network order, replaces the
	// first magic word and the reply marker the second.
	CHECK(FMemory::Memcmp(Reply, Bytes.GetData(), 4) == 0);
	CHECK(FMemory::Memcmp(Reply + 6, Bytes.GetData() + 6, 8) == 0);
	CHECK(FMemory::Memcmp(Reply + 4, Bytes.GetData() + 4, 2) != 0);
	const uint8 Tail[8] = { 0x00, 0x00, 0x04, 0xd2, 0x45, 0x50, 0x49, 0x43 };
	CHECK(FMemory::Memcmp(Reply + 14, Tail, 8) == 0);
	CHECK_FALSE(IsProbe(Reply, ProbeSizeBytes));
	uint8 Again[ProbeSizeBytes];
	CHECK_FALSE(MakeReply(Reply, ProbeSizeBytes, 0.0, Again));
	// A delay the server cannot know is sent as zero.
	REQUIRE(MakeReply(Bytes.GetData(), Bytes.Num(), 0.0, Reply));
	const uint8 None[4] = { 0, 0, 0, 0 };
	CHECK(FMemory::Memcmp(Reply + 14, None, 4) == 0);
}

TEST_CASE("Net::EchoResponder::TheServerDelayIsClampedTo4000Seconds", "[Net][AddressSelection]")
{
	// A longer delay goes out as 4000 s: 0xee6b2800 microseconds, network order, ahead of the reply marker.
	const TArray<uint8> Bytes = Probe();
	uint8 Reply[ProbeSizeBytes];
	REQUIRE(MakeReply(Bytes.GetData(), Bytes.Num(), 5000.0, Reply));
	const uint8 Tail[8] = { 0xee, 0x6b, 0x28, 0x00, 0x45, 0x50, 0x49, 0x43 };
	CHECK(FMemory::Memcmp(Reply + 14, Tail, 8) == 0);
}

TEST_CASE("Net::EchoResponder::RateLimitIsPerSource", "[Net][AddressSelection]")
{
	FReplyRateLimit Limit;
	const TSharedRef<FInternetAddr> A = Addr(TEXT("203.0.113.5"), 50000);
	const TSharedRef<FInternetAddr> SameHostOtherPort = Addr(TEXT("203.0.113.5"), 50001);
	const TSharedRef<FInternetAddr> B = Addr(TEXT("2001:db8::1"), 50000);
	for (int32 Index = 0; Index < 10; ++Index)
	{
		CHECK(Limit.Allow(*A, 10.0, 10.0, 0.0));
	}
	CHECK_FALSE(Limit.Allow(*A, 10.0, 10.0, 0.0));
	// One source, whatever the port.
	CHECK_FALSE(Limit.Allow(*SameHostOtherPort, 10.0, 10.0, 0.0));
	CHECK(Limit.Allow(*B, 10.0, 10.0, 0.0));
	// A tenth of a second refills one token.
	CHECK(Limit.Allow(*A, 10.0, 10.0, 0.1));
	CHECK_FALSE(Limit.Allow(*A, 10.0, 10.0, 0.1));
	// A rate of zero answers nobody.
	CHECK_FALSE(Limit.Allow(*B, 0.0, 10.0, 0.2));
}

TEST_CASE("Net::EchoResponder::TheBurstIsLargerThanTheRate", "[Net][AddressSelection]")
{
	// A venue's players share one source and probe within the same second; afterwards the source is held to its rate.
	FReplyRateLimit Limit;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		CHECK(Limit.Allow(*Addr(TEXT("203.0.113.5"), 1), 1.0, 5.0, 0.0));
	}
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.5"), 1), 1.0, 5.0, 0.0));
	CHECK(Limit.Allow(*Addr(TEXT("203.0.113.5"), 1), 1.0, 5.0, 1.0));
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.5"), 1), 1.0, 5.0, 1.0));
}

TEST_CASE("Net::EchoResponder::TooManySourcesEvictsTheStalestBucket", "[Net][AddressSelection]")
{
	// A full table drops the bucket refilled longest ago, and a source arriving at a full table gets a second's worth of tokens, one here, not the
	// burst of two. At one reply a second, less than a token refills between the checks, so the answers tell the buckets apart.
	FReplyRateLimit Limit(/*MaxSources*/ 2);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		CHECK(Limit.Allow(*Addr(TEXT("203.0.113.2"), 1), 1.0, 2.0, 0.0));
		CHECK(Limit.Allow(*Addr(TEXT("203.0.113.1"), 1), 1.0, 2.0, 0.1));
	}
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.2"), 1), 1.0, 2.0, 0.2));
	// .1 was refilled at 0.1, .2 at 0.2: the newcomer takes .1's place with one token.
	CHECK(Limit.Allow(*Addr(TEXT("203.0.113.3"), 1), 1.0, 2.0, 0.3));
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.3"), 1), 1.0, 2.0, 0.3));
	CHECK(Limit.Num() == 2);
	// .2 is still short of a token at 0.4, which stamps it 0.4; .3 was refilled at 0.3, so .1 coming back takes .3's place, again with one token.
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.2"), 1), 1.0, 2.0, 0.4));
	CHECK(Limit.Allow(*Addr(TEXT("203.0.113.1"), 1), 1.0, 2.0, 0.5));
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.1"), 1), 1.0, 2.0, 0.5));
	CHECK(Limit.Num() == 2);
	// Long after, the stalest bucket has refilled to capacity: its owner could draw a burst anyway, so the newcomer starts with a burst of two.
	CHECK(Limit.Allow(*Addr(TEXT("203.0.113.4"), 1), 1.0, 2.0, 60.0));
	CHECK(Limit.Allow(*Addr(TEXT("203.0.113.4"), 1), 1.0, 2.0, 60.0));
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.4"), 1), 1.0, 2.0, 60.0));
	CHECK(Limit.Num() == 2);
}

TEST_CASE("Net::EchoResponder::ANewcomerAtAFullTableGetsAtLeastOneToken", "[Net][AddressSelection]")
{
	// At a rate below one a second, a second's worth is less than a token and the limiter would never admit the newcomer.
	FReplyRateLimit Limit(/*MaxSources*/ 1);
	CHECK(Limit.Allow(*Addr(TEXT("203.0.113.1"), 1), 0.5, 2.0, 0.0));
	CHECK(Limit.Allow(*Addr(TEXT("203.0.113.2"), 1), 0.5, 2.0, 0.1));
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("203.0.113.2"), 1), 0.5, 2.0, 0.1));
}

TEST_CASE("Net::EchoResponder::AnIPv4PeerOfADualStackSocketIsOneHost", "[Net][AddressSelection]")
{
	// A mapped IPv4 address is keyed as one host.
	FReplyRateLimit Limit;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		CHECK(Limit.Allow(*Addr(TEXT("::ffff:203.0.113.1"), 1), 10.0, 10.0, 0.0));
	}
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("::ffff:203.0.113.1"), 1), 10.0, 10.0, 0.0));
	CHECK(Limit.Allow(*Addr(TEXT("::ffff:203.0.113.2"), 1), 10.0, 10.0, 0.0));
	CHECK(Limit.Num() == 2);
}

TEST_CASE("Net::EchoResponder::AnIPv4SourceAndItsMappedFormAreOneHost", "[Net][AddressSelection]")
{
	// The IPv4 socket sees the host natively, the dual-stack socket as a mapped address; one bucket serves both.
	FReplyRateLimit Limit;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		CHECK(Limit.Allow(*Addr(TEXT("203.0.113.1"), 1), 10.0, 10.0, 0.0));
	}
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("::ffff:203.0.113.1"), 1), 10.0, 10.0, 0.0));
	CHECK(Limit.Num() == 1);
}

TEST_CASE("Net::EchoResponder::ASourceOfNoIPAddressSharesTheZeroKey", "[Net][AddressSelection]")
{
	// A relay's address has no IP bytes and keys as all zeros, as the IPv6 loopback does once truncated to its /64; IsUnicastSource keeps such
	// sources from the responder, and the limit itself treats the key like any other.
	FReplyRateLimit Limit;
	CHECK(FReplyRateLimit::FSourceKey(FRelayAddr()) == FReplyRateLimit::FSourceKey(*Addr(TEXT("::1"), 1)));
	CHECK(Limit.Allow(FRelayAddr(), 10.0, 10.0, 0.0));
	CHECK(Limit.Num() == 1);
}

TEST_CASE("Net::EchoResponder::AnIPv6SourceIsItsPrefix", "[Net][AddressSelection]")
{
	// Two addresses in one /64 share a bucket.
	FReplyRateLimit Limit;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		CHECK(Limit.Allow(*Addr(TEXT("2001:db8:1:2::1"), 1), 10.0, 10.0, 0.0));
	}
	CHECK_FALSE(Limit.Allow(*Addr(TEXT("2001:db8:1:2:ffff::9"), 1), 10.0, 10.0, 0.0));
	CHECK(Limit.Allow(*Addr(TEXT("2001:db8:1:3::1"), 1), 10.0, 10.0, 0.0));
	CHECK(Limit.Num() == 2);
}

TEST_CASE("Net::EchoResponder::OnlyAUnicastSourceIsAnswered", "[Net][AddressSelection]")
{
	CHECK(IsUnicastSource(*Addr(TEXT("203.0.113.1"), 1)));
	CHECK(IsUnicastSource(*Addr(TEXT("2001:db8::1"), 1)));
	CHECK_FALSE(IsUnicastSource(*Addr(TEXT("239.255.0.1"), 1)));
	CHECK_FALSE(IsUnicastSource(*Addr(TEXT("255.255.255.255"), 1)));
	CHECK_FALSE(IsUnicastSource(*Addr(TEXT("0.0.0.0"), 1)));
	CHECK_FALSE(IsUnicastSource(*Addr(TEXT("ff02::1"), 1)));
	CHECK_FALSE(IsUnicastSource(*Addr(TEXT("::"), 1)));
	CHECK_FALSE(IsUnicastSource(*Addr(TEXT("::ffff:224.0.0.1"), 1)));
	CHECK(IsUnicastSource(*Addr(TEXT("::ffff:203.0.113.1"), 1)));
}
