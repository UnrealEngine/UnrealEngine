// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "Cooker/CookSockets.h"
#include "IPAddress.h"
#include "Misc/ScopeExit.h"
#include "Misc/Timespan.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "SocketTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookSocketsListenLoopbackTest, "System.Core.Cooker.Sockets.ListenLoopback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookSocketsListenLoopbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;

	int32 Port = 0;
	TSharedPtr<FInternetAddr> ListenAddr;
	FString ConnectAuthority;
	FString ErrorReason;
	FSocket* ListenSocket = Sockets::CreateListenSocket(Port, ListenAddr, ConnectAuthority,
		TEXT("FCookSocketsListenLoopbackTest-Listen"), ErrorReason);
	if (!ListenSocket)
	{
		AddError(FString::Printf(TEXT("CreateListenSocket failed: %s"), *ErrorReason));
		return false;
	}
	FSocket* ClientSocket = nullptr;
	FSocket* AcceptedSocket = nullptr;
	ON_SCOPE_EXIT
	{
		Sockets::CloseSocket(AcceptedSocket);
		Sockets::CloseSocket(ClientSocket);
		Sockets::CloseSocket(ListenSocket);
	};

	TestTrue(TEXT("ListenAddr is IPv4"), ListenAddr->GetProtocolType() == FNetworkProtocolTypes::IPv4);
	TestEqual(TEXT("ListenAddr"), ListenAddr->ToString(false), FString(TEXT("127.0.0.1")));
	TestEqual(TEXT("ConnectAuthority"), ConnectAuthority, FString::Printf(TEXT("127.0.0.1:%d"), Port));

	TSharedPtr<FInternetAddr> CoordinatorAddr = Sockets::GetAddressFromStringWithPort(ConnectAuthority);
	if (!TestTrue(TEXT("GetAddressFromStringWithPort"), CoordinatorAddr.IsValid()))
	{
		return false;
	}
	ClientSocket = Sockets::ConnectToHost(*CoordinatorAddr, TEXT("FCookSocketsListenLoopbackTest-Connect"));
	if (!TestNotNull(TEXT("ConnectToHost"), ClientSocket))
	{
		return false;
	}

	bool bHasPendingConnection = false;
	ListenSocket->WaitForPendingConnection(bHasPendingConnection, FTimespan::FromSeconds(10));
	if (!TestTrue(TEXT("WaitForPendingConnection"), bHasPendingConnection))
	{
		return false;
	}
	TSharedRef<FInternetAddr> PeerAddr = ISocketSubsystem::Get()->CreateInternetAddr();
	AcceptedSocket = ListenSocket->Accept(*PeerAddr, TEXT("FCookSocketsListenLoopbackTest-Accepted"));
	if (!TestNotNull(TEXT("Accept"), AcceptedSocket))
	{
		return false;
	}
	TestEqual(TEXT("PeerAddr"), PeerAddr->ToString(false), FString(TEXT("127.0.0.1")));
	return true;
}

#endif // WITH_AUTOMATION_TESTS
