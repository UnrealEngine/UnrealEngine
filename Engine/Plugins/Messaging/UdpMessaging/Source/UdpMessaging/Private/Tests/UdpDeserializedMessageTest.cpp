// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "UdpMessagingPrivate.h"
#include "Shared/UdpMessagingSettings.h"
#include "Shared/UdpMessagingTime.h"
#include "MessageEndpoint.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "Transport/UdpDeserializedMessage.h"
#include "Transport/UdpReassembledMessage.h"
#include "Transport/UdpSerializedMessage.h"
#include "Transport/UdpSerializeMessageTask.h"
#include "Tests/UdpMessagingTestTypes.h"


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUdpDeserializedMessageTest, "System.Core.Messaging.Transports.Udp.UdpDeserializedMessage", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)


namespace UE::UdpMessaging::Private::DeserializedMessageTest
{
	/** Serializes a mock message with the production serializer. */
	TArray<uint8> SerializeMockMessage(EUdpMessageFormat MessageFormat, uint8 ProtocolVersion)
	{
		const FDateTime TimeSent(2026, 11, 25, 15, 14, 15, 926);
		const TSharedRef<FUdpMockMessageContext, ESPMode::ThreadSafe> Context = MakeShared<FUdpMockMessageContext, ESPMode::ThreadSafe>(FMessageEndpoint::MakeMessage<FUdpMockMessage>(), TimeSent);
		const TSharedRef<FUdpSerializedMessage, ESPMode::ThreadSafe> SerializedMessage = MakeShared<FUdpSerializedMessage, ESPMode::ThreadSafe>(MessageFormat, ProtocolVersion, Context->GetFlags());

		FUdpSerializeMessageTask Task(Context, SerializedMessage, nullptr);
		Task.DoTask(FTaskGraphInterface::Get().GetCurrentThreadIfKnown(), FGraphEventRef());

		return SerializedMessage->GetDataArray();
	}

	/** Delivers the bytes as a single-segment reassembled message and deserializes them. */
	bool Deserialize(uint8 ProtocolVersion, const TArray<uint8>& Bytes, TSharedRef<FUdpDeserializedMessage, ESPMode::ThreadSafe>& OutMessage)
	{
		FUdpReassembledMessage Reassembled(ProtocolVersion, EMessageFlags::None, Bytes.Num(), 1, 0, FIPv4Endpoint::Any);
		Reassembled.Reassemble(0, 0, Bytes, FUdpMessagingTime::Now(), FIPv4Endpoint::Any);

		OutMessage = MakeShared<FUdpDeserializedMessage, ESPMode::ThreadSafe>(nullptr);
		return OutMessage->Deserialize(Reassembled);
	}

	/** Delivers the bytes as a two-segment reassembled message, each segment from its own address, and deserializes them. */
	bool DeserializeFromTwoSenders(uint8 ProtocolVersion, const TArray<uint8>& Bytes, const FIPv4Endpoint& FirstSender, const FIPv4Endpoint& SecondSender, TSharedRef<FUdpDeserializedMessage, ESPMode::ThreadSafe>& OutMessage)
	{
		const int32 FirstSize = Bytes.Num() / 2;
		const TArray<uint8> FirstSegment(Bytes.GetData(), FirstSize);
		const TArray<uint8> SecondSegment(Bytes.GetData() + FirstSize, Bytes.Num() - FirstSize);

		FUdpReassembledMessage Reassembled(ProtocolVersion, EMessageFlags::None, Bytes.Num(), 2, 0, FirstSender);
		Reassembled.Reassemble(0, 0, FirstSegment, FUdpMessagingTime::Now(), FirstSender);
		Reassembled.Reassemble(1, FirstSize, SecondSegment, FUdpMessagingTime::Now(), SecondSender);

		OutMessage = MakeShared<FUdpDeserializedMessage, ESPMode::ThreadSafe>(nullptr);
		return OutMessage->Deserialize(Reassembled);
	}
}


bool FUdpDeserializedMessageTest::RunTest(const FString& Parameters)
{
	using namespace UE::UdpMessaging::Private::DeserializedMessageTest;

	for (const uint8 ProtocolVersion : { uint8(15), uint8(UDP_MESSAGING_TRANSPORT_PROTOCOL_VERSION) })
	{
		const TArray<uint8> PlatformBytes = SerializeMockMessage(EUdpMessageFormat::CborPlatformEndianness, ProtocolVersion);
		const TArray<uint8> StandardBytes = SerializeMockMessage(EUdpMessageFormat::CborStandardEndianness, ProtocolVersion);

		// The two encodings share a header, so the first differing byte is the wire format id.
		int32 FormatOffset = INDEX_NONE;
		for (int32 Index = 0; Index < FMath::Min(PlatformBytes.Num(), StandardBytes.Num()); ++Index)
		{
			if (PlatformBytes[Index] != StandardBytes[Index])
			{
				FormatOffset = Index;
				break;
			}
		}

		if (!TestTrue(FString::Printf(TEXT("v%u: format byte located"), ProtocolVersion), FormatOffset != INDEX_NONE)
			|| !TestEqual(FString::Printf(TEXT("v%u: format byte is CborPlatformEndianness"), ProtocolVersion), (int32)PlatformBytes[FormatOffset], (int32)EUdpMessageFormat::CborPlatformEndianness))
		{
			continue;
		}

		TSharedRef<FUdpDeserializedMessage, ESPMode::ThreadSafe> Message = MakeShared<FUdpDeserializedMessage, ESPMode::ThreadSafe>(nullptr);

		// Real traffic must still be accepted
		for (const TArray<uint8>* Bytes : { &PlatformBytes, &StandardBytes })
		{
			TestTrue(FString::Printf(TEXT("v%u: CBOR message is accepted"), ProtocolVersion), Deserialize(ProtocolVersion, *Bytes, Message));
			TestTrue(FString::Printf(TEXT("v%u: CBOR message has the mock type"), ProtocolVersion), Message->GetMessageTypeInfo().Get() == FUdpMockMessage::StaticStruct());
			TestNotNull(FString::Printf(TEXT("v%u: CBOR message body is allocated"), ProtocolVersion), Message->GetMessage());
			TestFalse(FString::Printf(TEXT("v%u: message from a non-loopback address is not loopback"), ProtocolVersion), Message->IsReceivedOverLoopback());
		}

		// Loopback origin is reported only when every segment came from a loopback address
		{
			const FIPv4Endpoint Loopback(FIPv4Address(127, 0, 0, 1), 6666);
			const FIPv4Endpoint OtherLoopback(FIPv4Address(127, 1, 2, 3), 6666);
			const FIPv4Endpoint Network(FIPv4Address(10, 0, 0, 5), 6666);

			TestTrue(FString::Printf(TEXT("v%u: all-loopback message is accepted"), ProtocolVersion), DeserializeFromTwoSenders(ProtocolVersion, PlatformBytes, Loopback, OtherLoopback, Message));
			TestTrue(FString::Printf(TEXT("v%u: all-loopback message is loopback"), ProtocolVersion), Message->IsReceivedOverLoopback());

			TestTrue(FString::Printf(TEXT("v%u: mixed-origin message is accepted"), ProtocolVersion), DeserializeFromTwoSenders(ProtocolVersion, PlatformBytes, Loopback, Network, Message));
			TestFalse(FString::Printf(TEXT("v%u: loopback first segment, network second segment is not loopback"), ProtocolVersion), Message->IsReceivedOverLoopback());

			TestTrue(FString::Printf(TEXT("v%u: network-first message is accepted"), ProtocolVersion), DeserializeFromTwoSenders(ProtocolVersion, PlatformBytes, Network, Loopback, Message));
			TestFalse(FString::Printf(TEXT("v%u: network first segment, loopback second segment is not loopback"), ProtocolVersion), Message->IsReceivedOverLoopback());
		}

		// Formats no sender produces on 11+ must be rejected before the message struct is created
		for (const uint8 FormatId : { (uint8)EUdpMessageFormat::None, (uint8)EUdpMessageFormat::Json, (uint8)EUdpMessageFormat::TaggedProperty, uint8(255) })
		{
			TArray<uint8> Bytes = PlatformBytes;
			Bytes[FormatOffset] = FormatId;

			TestFalse(FString::Printf(TEXT("v%u: format %u is rejected"), ProtocolVersion, FormatId), Deserialize(ProtocolVersion, Bytes, Message));
			TestNull(FString::Printf(TEXT("v%u: format %u allocates no message body"), ProtocolVersion, FormatId), Message->GetMessage());
		}

		// A message truncated before the format byte must be rejected
		{
			TArray<uint8> Bytes(PlatformBytes.GetData(), FormatOffset);

			TestFalse(FString::Printf(TEXT("v%u: truncated message is rejected"), ProtocolVersion), Deserialize(ProtocolVersion, Bytes, Message));
			TestNull(FString::Printf(TEXT("v%u: truncated message allocates no message body"), ProtocolVersion), Message->GetMessage());
		}
	}

	return !HasAnyErrors();
}

void EmptyLinkFunctionForStaticInitializationUdpDeserializedMessageTest()
{
	// This function exists to prevent the object file containing this test from being excluded by the linker, because it has no publically referenced symbols.
}
