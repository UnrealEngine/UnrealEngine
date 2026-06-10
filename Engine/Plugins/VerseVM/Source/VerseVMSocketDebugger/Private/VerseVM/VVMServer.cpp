// Copyright Epic Games, Inc. All Rights Reserved.

#include "VVMServer.h"

#include "Misc/OutputDeviceRedirector.h"

namespace Verse::SocketDebugger
{
TSharedRef<FInternetAddr> Server::GetLocalAddress(ISocketSubsystem& SocketSubsystem, int32 Port)
{
	TSharedRef<FInternetAddr> Addr = SocketSubsystem.GetLocalBindAddr(*GLog);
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
		return nullptr;
	}
	Socket->SetReuseAddr();
	if (!Socket->Bind(Addr))
	{
		return nullptr;
	}
	if (!Socket->Listen(1))
	{
		return nullptr;
	}
	return Socket;
}

FUniqueSocket Server::Accept(ISocketSubsystem& SocketSubsystem, FSocket& Socket)
{
	return FUniqueSocket{Socket.Accept("Verse VM Debugger Client"), &SocketSubsystem};
}

FUniqueSocket Server::Accept(FSocket& Socket)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	if (!SocketSubsystem)
	{
		return nullptr;
	}
	return Accept(*SocketSubsystem, Socket);
}
} // namespace Verse::SocketDebugger
