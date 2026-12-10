// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMServer.h"
#include "VVMSocketDebuggerLog.h"

#include "Misc/OutputDeviceRedirector.h"

namespace Verse::SocketDebugger
{
TSharedRef<FInternetAddr> Server::GetLocalAddress(ISocketSubsystem& SocketSubsystem, int32 Port)
{
	// The IPv4 loopback: the debug adapter dials 127.0.0.1, and the first bind address may be the IPv6 one.
	TSharedRef<FInternetAddr> Addr = SocketSubsystem.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Addr->SetLoopbackAddress();
	Addr->SetPort(Port);
	return Addr;
}

TSharedPtr<FInternetAddr> Server::GetAddress(ISocketSubsystem& SocketSubsystem, const FString& Host, int32 Port)
{
	TSharedPtr<FInternetAddr> Addr = SocketSubsystem.GetAddressFromString(Host);
	if (!Addr)
	{
		return nullptr;
	}
	Addr->SetPort(Port);
	return Addr;
}

FUniqueSocket Server::Listen(ISocketSubsystem& SocketSubsystem, const FInternetAddr& Addr)
{
	FUniqueSocket Socket = SocketSubsystem.CreateUniqueSocket(NAME_Stream, "Verse VM Debugger Server", Addr.GetProtocolType());
	if (!Socket)
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to create the Verse VM debugger server socket: %ls", SocketSubsystem.GetSocketError(SocketSubsystem.GetLastErrorCode()));
		return nullptr;
	}
	Socket->SetReuseAddr();
	if (!Socket->Bind(Addr))
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to bind the Verse VM debugger server socket to %ls: %ls", *Addr.ToString(true), SocketSubsystem.GetSocketError(SocketSubsystem.GetLastErrorCode()));
		return nullptr;
	}
	if (!Socket->Listen(1))
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to listen on the Verse VM debugger server socket at %ls: %ls", *Addr.ToString(true), SocketSubsystem.GetSocketError(SocketSubsystem.GetLastErrorCode()));
		return nullptr;
	}
	// Log the bound address rather than `Addr`, since `Addr` may have requested an ephemeral port.
	TSharedRef<FInternetAddr> BoundAddr = SocketSubsystem.CreateInternetAddr();
	Socket->GetAddress(*BoundAddr);
	UE_LOGF(LogVerseVMSocketDebugger, Log, "Verse VM debugger listening on %ls", *BoundAddr->ToString(true));
	return Socket;
}

FUniqueSocket Server::Accept(ISocketSubsystem& SocketSubsystem, ::FSocket& Socket)
{
	return FUniqueSocket{Socket.Accept("Verse VM Debugger Client"), &SocketSubsystem};
}

FUniqueSocket Server::Accept(::FSocket& Socket)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	if (!SocketSubsystem)
	{
		return nullptr;
	}
	return Accept(*SocketSubsystem, Socket);
}
} // namespace Verse::SocketDebugger
