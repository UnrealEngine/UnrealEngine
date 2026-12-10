// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_TESTS && (PLATFORM_HAS_BSD_SOCKETS || PLATFORM_HAS_BSD_IPV6_SOCKETS)

#include "BSDSockets/SocketsBSD.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::Sockets::Tests
{

class FSendFlagsSocket : public FSocketBSD
{
public:
	FSendFlagsSocket()
		: FSocketBSD(INVALID_SOCKET, SOCKTYPE_Streaming, TEXT("Send flags test"), FNetworkProtocolTypes::IPv4, nullptr)
	{
	}

	using FSocketBSD::SendFlags;
};

struct FSendFlagCase
{
	ESocketSendFlags Flag;
	int NativeFlag;
};

static constexpr FSendFlagCase SendFlagCases[] =
{
#if defined(MSG_EOR)
	{ ESocketSendFlags::EndOfRecord, MSG_EOR },
#else
	{ ESocketSendFlags::EndOfRecord, 0 },
#endif
#if defined(MSG_OOB)
	{ ESocketSendFlags::OutOfBand, MSG_OOB },
#else
	{ ESocketSendFlags::OutOfBand, 0 },
#endif
#if defined(MSG_NOSIGNAL)
	{ ESocketSendFlags::NoSignal, MSG_NOSIGNAL },
#else
	{ ESocketSendFlags::NoSignal, 0 },
#endif
};

static constexpr int UnrelatedFlags = 0x40000000;
static_assert((UnrelatedFlags & (SendFlagCases[0].NativeFlag | SendFlagCases[1].NativeFlag | SendFlagCases[2].NativeFlag)) == 0);

TEST_CASE_NAMED(FSocketSendFlagsDefaultsTest, "System::Sockets::SendFlags::Defaults", "[Sockets][SendFlags]")
{
	FSendFlagsSocket Socket;
	FSendFlagsSocket OtherSocket;
	CHECK(Socket.SendFlags == 0);
	CHECK(OtherSocket.SendFlags == 0);
	CHECK(Socket.SetSendFlags(ESocketSendFlags::None));
	CHECK(Socket.ClearSendFlags(ESocketSendFlags::None));
	CHECK(Socket.SendFlags == 0);

	Socket.SendFlags = UnrelatedFlags;
	CHECK(Socket.SetSendFlags(ESocketSendFlags::None));
	CHECK(Socket.ClearSendFlags(ESocketSendFlags::None));
	CHECK(Socket.SendFlags == UnrelatedFlags);

	for (const FSendFlagCase& FlagCase : SendFlagCases)
	{
		CHECK(Socket.SetSendFlags(FlagCase.Flag) == (FlagCase.NativeFlag != 0));
		CHECK(OtherSocket.SendFlags == 0);
	}
}

TEST_CASE_NAMED(FSocketSendFlagsTranslationTest, "System::Sockets::SendFlags::Translation", "[Sockets][SendFlags]")
{
	for (const FSendFlagCase& FlagCase : SendFlagCases)
	{
		FSendFlagsSocket Socket;
		Socket.SendFlags = UnrelatedFlags;
		const bool bSupported = FlagCase.NativeFlag != 0;

		CHECK(Socket.SetSendFlags(FlagCase.Flag) == bSupported);
		CHECK(Socket.SendFlags == (UnrelatedFlags | FlagCase.NativeFlag));
		CHECK(Socket.SetSendFlags(FlagCase.Flag) == bSupported);
		CHECK(Socket.SendFlags == (UnrelatedFlags | FlagCase.NativeFlag));
		CHECK(Socket.ClearSendFlags(FlagCase.Flag) == bSupported);
		CHECK(Socket.SendFlags == UnrelatedFlags);
		CHECK(Socket.ClearSendFlags(FlagCase.Flag) == bSupported);
		CHECK(Socket.SendFlags == UnrelatedFlags);
	}
}

TEST_CASE_NAMED(FSocketSendFlagsCombinationsTest, "System::Sockets::SendFlags::Combinations", "[Sockets][SendFlags]")
{
	for (int32 FirstIndex = 0; FirstIndex < UE_ARRAY_COUNT(SendFlagCases); ++FirstIndex)
	{
		for (int32 SecondIndex = FirstIndex + 1; SecondIndex < UE_ARRAY_COUNT(SendFlagCases); ++SecondIndex)
		{
			const FSendFlagCase& First = SendFlagCases[FirstIndex];
			const FSendFlagCase& Second = SendFlagCases[SecondIndex];
			const ESocketSendFlags Combined = First.Flag | Second.Flag;
			FSendFlagsSocket Socket;
			Socket.SendFlags = UnrelatedFlags;

			if (First.NativeFlag == 0 || Second.NativeFlag == 0)
			{
				CHECK_FALSE(Socket.SetSendFlags(Combined));
				CHECK(Socket.SendFlags == UnrelatedFlags);
				Socket.SendFlags |= First.NativeFlag | Second.NativeFlag;
				CHECK_FALSE(Socket.ClearSendFlags(Combined));
				CHECK(Socket.SendFlags == (UnrelatedFlags | First.NativeFlag | Second.NativeFlag));
				continue;
			}

			CHECK(Socket.SetSendFlags(Combined));
			CHECK(Socket.SendFlags == (UnrelatedFlags | First.NativeFlag | Second.NativeFlag));
			CHECK(Socket.ClearSendFlags(First.Flag));
			CHECK(Socket.SendFlags == (UnrelatedFlags | Second.NativeFlag));
			CHECK(Socket.SetSendFlags(First.Flag));
			CHECK(Socket.SendFlags == (UnrelatedFlags | First.NativeFlag | Second.NativeFlag));
			CHECK(Socket.ClearSendFlags(Second.Flag));
			CHECK(Socket.SendFlags == (UnrelatedFlags | First.NativeFlag));
			CHECK(Socket.ClearSendFlags(Combined));
			CHECK(Socket.SendFlags == UnrelatedFlags);
		}
	}
}

TEST_CASE_NAMED(FSocketSendFlagsRejectedMasksTest, "System::Sockets::SendFlags::RejectedMasks", "[Sockets][SendFlags]")
{
	FSendFlagsSocket Socket;
	const int InitialFlags = UnrelatedFlags | SendFlagCases[0].NativeFlag | SendFlagCases[1].NativeFlag | SendFlagCases[2].NativeFlag;

	for (uint32 Mask = 8; Mask <= MAX_uint8; ++Mask)
	{
		const ESocketSendFlags Flags = static_cast<ESocketSendFlags>(Mask);
		Socket.SendFlags = UnrelatedFlags;
		CHECK_FALSE(Socket.SetSendFlags(Flags));
		CHECK(Socket.SendFlags == UnrelatedFlags);
		Socket.SendFlags = InitialFlags;
		CHECK_FALSE(Socket.ClearSendFlags(Flags));
		CHECK(Socket.SendFlags == InitialFlags);
	}
}

}

#endif
