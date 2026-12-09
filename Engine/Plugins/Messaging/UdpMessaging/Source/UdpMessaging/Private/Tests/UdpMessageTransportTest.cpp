// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "IMessageTransportHandler.h"
#include "Templates/SharedPointerInternals.h"
#include "Transport/UdpMessageTransport.h"
#include "Tests/UdpMessagingTestTypes.h"
#include "MessageEndpoint.h"
#include "Common/UdpSocketBuilder.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUdpMessageTransportTest, "System.Core.Messaging.Transports.Udp.UdpMessageTransport", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUdpMessageDiscoveryTest, "System.Core.Messaging.Transports.Udp.UdpMessageDiscovery", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

class FUdpMessageTransportTestState
	: public IMessageTransportHandler
{
public:

	FUdpMessageTransportTestState(FAutomationTestBase& InTest, const FIPv4Endpoint& UnicastEndpoint, const FIPv4Endpoint& MulticastEndpoint, uint8 MulticastTimeToLive, TArray<FIPv4Endpoint> StaticEndpoints = TArray<FIPv4Endpoint>())
		: NumReceivedMessages(0)
	{
		TArray<FString> ExcludeEndpoints;
		Transport = MakeShared<FUdpMessageTransport, ESPMode::ThreadSafe>(UnicastEndpoint, MulticastEndpoint,
																		  MoveTemp(StaticEndpoints),
																		  MoveTemp(ExcludeEndpoints), MulticastTimeToLive);
	}

public:

	TArray<FGuid> GetDiscoveredNodes() const
	{
		FScopeLock ScopeLock(&NodesLock);
		return DiscoveredNodes;
	}

	TArray<FGuid> GetLostNodes() const
	{
		FScopeLock ScopeLock(&NodesLock);
		return LostNodes;
	}

	int32 GetNumReceivedMessages() const
	{
		return NumReceivedMessages;
	}

	bool Publish(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
	{
		return Transport->TransportMessage(Context, TArray<FGuid>());
	}

	bool Start()
	{
		return Transport->StartTransport(*this);
	}

	void Stop()
	{
		Transport->StopTransport();
	}

public:

	//~ IMessageTransportHandler interface

	virtual void DiscoverTransportNode(const FGuid& NodeId) override
	{
		FScopeLock ScopeLock(&NodesLock);
		DiscoveredNodes.Add(NodeId);
	}

	virtual void ForgetTransportNode(const FGuid& NodeId) override
	{
		FScopeLock ScopeLock(&NodesLock);
		LostNodes.Add(NodeId);
	}

	virtual void ReceiveTransportMessage(const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context, const FGuid& NodeId) override
	{
		FPlatformAtomics::InterlockedIncrement(&NumReceivedMessages);
		FScopeLock LastMessageContextScopeLock(&LastMessageContextLock);
		LastMessageContext = Context;
	}

	TSharedPtr<IMessageContext, ESPMode::ThreadSafe> GetLastMessage() const
	{
		FScopeLock LastMessageContextScopeLock(&LastMessageContextLock);
		return LastMessageContext;
	}

private:

	void TestWildcardEndpointExclusion();

	mutable FCriticalSection NodesLock;
	TArray<FGuid> DiscoveredNodes;
	TArray<FGuid> LostNodes;
	int32 NumReceivedMessages;
	mutable FCriticalSection LastMessageContextLock;
	TSharedPtr<IMessageTransport, ESPMode::ThreadSafe> Transport;
	TSharedPtr<IMessageContext, ESPMode::ThreadSafe> LastMessageContext;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUdpMessageTransportTestExclusionList, "System.Core.Messaging.Transports.Udp.UdpMessageTransportExclusionList", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FUdpMessageTransportTestExclusionList::RunTest(const FString& Parameters)
{
	const FIPv4Endpoint SimpleEndpoint(FIPv4Address(192, 168, 10, 120), 12777);

	TArray<FString> PassTests = {
		TEXT("192.16?.10.*"),
		TEXT("192.168.10.120"),
		TEXT("192.168.10.*:0"),
		TEXT("192.168.10.120:12777"),
		TEXT("*.*.*.*:12777")
	};
	for (const FString& Test : PassTests)
	{
		AddInfo(FString::Printf(TEXT("Testing wildcard string %s against target %s"), *Test, *SimpleEndpoint.ToString()));
		TestTrue(TEXT("Wilcard match should succeed."),	 FUdpMessageTransport::MatchesEndpoint(Test, SimpleEndpoint));
	}

	TArray<FString> FailTests = {
		TEXT("192.168.10.11"),
		TEXT("192.168.10.120:1210"),
		TEXT("192.168.*.55:0"),
		TEXT("192.168.11.11")
	};

	for (const FString& Test : FailTests)
	{
		AddInfo(FString::Printf(TEXT("Testing wildcard string %s against target %s"), *Test, *SimpleEndpoint.ToString()));
		TestFalse(TEXT("Wilcard match should not succeed."), FUdpMessageTransport::MatchesEndpoint(Test, SimpleEndpoint));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUdpMessageTransportTestLocalAddress, "System.Core.Messaging.Transports.Udp.UdpMessageTransportLocalAddress", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FUdpMessageTransportTestLocalAddress::RunTest(const FString& Parameters)
{
	const TSet<FIPv4Address> LocalAdapterAddresses = { FIPv4Address(192, 168, 10, 120), FIPv4Address(10, 0, 0, 5) };

	TestTrue(TEXT("127.0.0.1 is local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(127, 0, 0, 1), LocalAdapterAddresses));
	TestTrue(TEXT("Any 127.0.0.0/8 address is local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(127, 1, 2, 3), LocalAdapterAddresses));
	TestTrue(TEXT("A local adapter address is local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(192, 168, 10, 120), LocalAdapterAddresses));
	TestTrue(TEXT("Another local adapter address is local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(10, 0, 0, 5), LocalAdapterAddresses));
	TestTrue(TEXT("Loopback is local without adapters"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(127, 0, 0, 1), TSet<FIPv4Address>()));

	TestFalse(TEXT("A host on the same subnet is not local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(192, 168, 10, 121), LocalAdapterAddresses));
	TestFalse(TEXT("A remote host is not local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(8, 8, 8, 8), LocalAdapterAddresses));
	TestFalse(TEXT("The any address is not local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address::Any, LocalAdapterAddresses));
	TestFalse(TEXT("A multicast group is not local"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(230, 0, 0, 1), LocalAdapterAddresses));
	TestFalse(TEXT("Nothing but loopback is local without adapters"), FUdpMessageTransport::IsLocalAddress(FIPv4Address(192, 168, 10, 120), TSet<FIPv4Address>()));
	return true;
}

/**
 * The address the test transports bind to. Desktop binds to loopback so the multicast socket joins the group on loopback only and
 * stray peers on LAN interfaces are not discovered. Other platforms keep the any address the tests used before that change.
 */
static FIPv4Address GetTestUnicastAddress()
{
#if PLATFORM_DESKTOP
	return FIPv4Address::InternalLoopback;
#else
	return FIPv4Address::Any;
#endif
}

/**
 * Returns a UDP port no other socket is bound to, so concurrent test runs on one desktop machine do not share a multicast port.
 * Other platforms return FallbackPort: the OS hands out ports from the ephemeral range, and some platforms refuse to let an app bind a
 * port from that range explicitly (SE_EACCES), so the multicast socket would fail to bind and the transport would not start.
 */
static uint16 AllocateUnusedUdpPort(uint16 FallbackPort)
{
#if !PLATFORM_DESKTOP
	return FallbackPort;
#else
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSubsystem == nullptr)
	{
		return FallbackPort;
	}

	FSocket* ProbeSocket = FUdpSocketBuilder(TEXT("UdpMessageTestPortProbe"))
		.BoundToEndpoint(FIPv4Endpoint(GetTestUnicastAddress(), 0));
	if (ProbeSocket == nullptr)
	{
		return FallbackPort;
	}

	const int32 BoundPort = ProbeSocket->GetPortNo();
	SocketSubsystem->DestroySocket(ProbeSocket);
	return (BoundPort > 0 && BoundPort <= UINT16_MAX) ? static_cast<uint16>(BoundPort) : FallbackPort;
#endif
}

static FString FormatDiscoveredNodes(const TArray<FGuid>& Nodes)
{
	const FString NodeIds = FString::JoinBy(Nodes, TEXT(", "), [](const FGuid& Id) { return Id.ToString(); });
	return FString::Printf(TEXT("count=%d, nodes=[%s]"), Nodes.Num(), *NodeIds);
}

static bool TestTransportNodeDiscovery(FAutomationTestBase& Test, FUdpMessageTransportTestState& Transport1, FUdpMessageTransportTestState& Transport2)
{
	if (!Test.TestTrue(TEXT("The first transport must start"), Transport1.Start()))
	{
		return false;
	}
	FPlatformProcess::Sleep(3.0f);

	const TArray<FGuid> InitialNodes1 = Transport1.GetDiscoveredNodes();
	if (InitialNodes1.Num() != 0)
	{
		Test.AddError(FString::Printf(TEXT("A single message transport must not discover any remote nodes (%s)"),
			*FormatDiscoveredNodes(InitialNodes1)));
	}

	if (!Test.TestTrue(TEXT("The second transport must start"), Transport2.Start()))
	{
		return false;
	}
	FPlatformProcess::Sleep(3.0f);

	const TArray<FGuid> DiscoveredNodes1 = Transport1.GetDiscoveredNodes();
	const TArray<FGuid> DiscoveredNodes2 = Transport2.GetDiscoveredNodes();

	if (DiscoveredNodes1.Num() == 0)
	{
		Test.AddError(TEXT("The first transport did not discover any nodes"));
		return false;
	}

	if (DiscoveredNodes2.Num() == 0)
	{
		Test.AddError(TEXT("The second transport did not discover any nodes"));
		return false;
	}

	if (DiscoveredNodes1.Num() != 1)
	{
		Test.AddError(FString::Printf(TEXT("The first transport must discover exactly one node (%s)"),
			*FormatDiscoveredNodes(DiscoveredNodes1)));
	}
	if (DiscoveredNodes2.Num() != 1)
	{
		Test.AddError(FString::Printf(TEXT("The second transport must discover exactly one node (%s)"),
			*FormatDiscoveredNodes(DiscoveredNodes2)));
	}
	Test.TestTrue(TEXT("The discovered node IDs must be valid"), DiscoveredNodes1[0].IsValid() && DiscoveredNodes2[0].IsValid());
	Test.TestTrue(TEXT("The discovered node IDs must be unique"), DiscoveredNodes1[0] != DiscoveredNodes2[0]);

	return !Test.HasAnyErrors();
}

bool FUdpMessageDiscoveryTest::RunTest(const FString& Parameters)
{
	const uint16 MulticastPort = AllocateUnusedUdpPort(7777);
	const FIPv4Endpoint MulticastEndpoint(FIPv4Address(231, 0, 0, 1), MulticastPort);
	const FIPv4Endpoint UnicastEndpoint(GetTestUnicastAddress(), 0);
	const uint8 MulticastTimeToLive = 0;

	FUdpMessageTransportTestState Transport1(*this, UnicastEndpoint, MulticastEndpoint, MulticastTimeToLive);
	FUdpMessageTransportTestState Transport2(*this, UnicastEndpoint, MulticastEndpoint, MulticastTimeToLive);

	return TestTransportNodeDiscovery(*this, Transport1, Transport2);
}

bool FUdpMessageTransportTest::RunTest(const FString& Parameters)
{
	const uint16 Port1 = AllocateUnusedUdpPort(7777);
	uint16 Port2 = AllocateUnusedUdpPort(7778);
	if (Port2 == Port1)
	{
		Port2 = (Port1 == UINT16_MAX) ? 7778 : Port1 + 1;
	}

	const FIPv4Endpoint MulticastEndpoint1(FIPv4Address(231, 0, 0, 1), Port1);
	const FIPv4Endpoint MulticastEndpoint2(FIPv4Address(231, 0, 0, 1), Port2);
	const FIPv4Endpoint UnicastEndpoint(GetTestUnicastAddress(), 0);
	const uint8 MulticastTimeToLive = 0;
	const int32 NumTestMessages = 10000;
	const int32 MessageSize = 1280;

	// Give each transport a distinct receive port, which is required on platforms without a separate
	// unicast socket. Sharing a port can route unicast message data to the wrong transport even
	// when automatic discovery succeeds.
	TArray<FIPv4Endpoint> StaticEndpoints2 = { FIPv4Endpoint(FIPv4Address::InternalLoopback, MulticastEndpoint1.Port) };
	FUdpMessageTransportTestState Transport1(*this, UnicastEndpoint, MulticastEndpoint1, MulticastTimeToLive);
	FUdpMessageTransportTestState Transport2(*this, UnicastEndpoint, MulticastEndpoint2, MulticastTimeToLive, MoveTemp(StaticEndpoints2));

	if (!TestTransportNodeDiscovery(*this, Transport1, Transport2))
	{
		return false;
	}

	// stress test message sending
	{
		const FDateTime StartTime = FDateTime::UtcNow();

		for (int32 Count = 0; Count < NumTestMessages; ++Count)
		{
			FUdpMockMessage* Message = FMessageEndpoint::MakeMessage<FUdpMockMessage>(MessageSize);
			// Send messages reliably otherwise they may not send due to congestion and potentially dropped by the processor.
			TSharedRef<IMessageContext, ESPMode::ThreadSafe> Context = MakeShareable(new FUdpMockMessageContext(Message, StartTime, EMessageFlags::Reliable));

			Transport1.Publish(Context);
		}

		AddInfo(FString::Printf(TEXT("Sent %i messages in %s"), NumTestMessages, *(FDateTime::UtcNow() - StartTime).ToString()));

		while ((Transport2.GetNumReceivedMessages() < NumTestMessages) && ((FDateTime::UtcNow() - StartTime) < FTimespan::FromSeconds(120.0)))
		{
			FPlatformProcess::Sleep(0.0f);
		}

		AddInfo(FString::Printf(TEXT("Received %i messages in %s"), Transport2.GetNumReceivedMessages(), *(FDateTime::UtcNow() - StartTime).ToString()));
		TestTrue(TEXT("All sent messages must have been received"), Transport2.GetNumReceivedMessages() == NumTestMessages);
	}

	if (Transport2.GetNumReceivedMessages() != NumTestMessages)
	{
		return false;
	}

	{
		const FDateTime StartTime = FDateTime::UtcNow();

		// 100 MB Test message.
		const int32 LargeMessageSize = 1024*1024*100;
		FUdpMockMessage* MockMessageToSend = FMessageEndpoint::MakeMessage<FUdpMockMessage>(LargeMessageSize);
		// Send messages reliably otherwise they may not send due to congestion and potentially dropped by the processor.
		TSharedRef<IMessageContext, ESPMode::ThreadSafe> Context = MakeShareable(new FUdpMockMessageContext(MockMessageToSend, StartTime, EMessageFlags::Reliable));

		const uint32 SenderCRC = MockMessageToSend->ComputeCRC();
		Transport1.Publish(Context);

		while ((Transport2.GetNumReceivedMessages() < NumTestMessages+1) && ((FDateTime::UtcNow() - StartTime) < FTimespan::FromSeconds(120.0)))
		{
			FPlatformProcess::Sleep(0.0f);
		}

		if ((Transport2.GetNumReceivedMessages() == NumTestMessages+1))
		{
			TSharedPtr<IMessageContext, ESPMode::ThreadSafe> ReceivedContext = Transport2.GetLastMessage();
			const UScriptStruct* MessageTypeInfo = Context->GetMessageTypeInfo().Get();

			const bool bIsAMockMessage = MessageTypeInfo->IsChildOf(FUdpMockMessage::StaticStruct());
			TestTrue(TEXT("Is Udp Mock Message"), bIsAMockMessage);

			if (bIsAMockMessage)
			{
				const FUdpMockMessage* ReceivedMockMessage = static_cast<const FUdpMockMessage*>(Context->GetMessage());
				TestTrue(TEXT("Mock message size matches"), ReceivedMockMessage->Data.Num() == MockMessageToSend->Data.Num());
				const uint32 ReceiverCRC = ReceivedMockMessage->ComputeCRC();
				TestTrue(TEXT("CRC Match for large message send. "), ReceiverCRC == SenderCRC);
			}

			AddInfo(TEXT("Completed large message test."));
		}
	}

	return true;
}


void EmptyLinkFunctionForStaticInitializationUdpMessageTransportTest()
{
	// This function exists to prevent the object file containing this test from being excluded by the linker, because it has no publicly referenced symbols.
}
