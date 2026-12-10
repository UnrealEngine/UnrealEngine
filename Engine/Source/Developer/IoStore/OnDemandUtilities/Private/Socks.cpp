// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Platform.h"

#if PLATFORM_WINDOWS

#include "Command.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "IoStoreProxy/ProxyServer.h"

#include <cstdio>

namespace UE::IoStore::Tool
{

////////////////////////////////////////////////////////////////////////////////
static void PrintIp(uint32 Ip4)
{
	std::printf(
		"%03u.%03u.%03u.%03u",
		(Ip4 & 0x00'00'00'ff) >> 0,
		(Ip4 & 0x00'00'ff'00) >> 8,
		(Ip4 & 0x00'ff'00'00) >> 16,
		(Ip4 & 0xff'00'00'00) >> 24
	);
}

////////////////////////////////////////////////////////////////////////////////
static void RunConsole(const Proxy::FProxyServer& Server)
{
	uint32 LinesDrawn = 0;
	for (uint32 Tick = 0; !IsEngineExitRequested();)
	{
		FPlatformProcess::Sleep(0.654f);

		const Proxy::FProxySnapshot Snapshot = Server.GetSnapshot();

		if (LinesDrawn > 0)
		{
			std::printf("\x1b[%uF", LinesDrawn);
		}

		const char* SignOfLife = ".oOo";
		std::printf(
			"[%c] Open:%d Total:%d Download:%llu KiB Upload:%llu KiB\x1b[K\n\n",
			SignOfLife[Tick++ & 0x3],
			Snapshot.Connections.Num(),
			Snapshot.TotalConnections,
			Snapshot.DownloadBytes >> 10,
			Snapshot.UploadBytes >> 10
		);
		std::printf("Connections:\n");
		std::printf("%-4s  %-15s    %-15s  %12s  %12s\n", "Id", "Source", "Destination", "Download KiB", "Upload KiB");
		LinesDrawn = 4;

		for (const Proxy::FProxyConnectionInfo& Connection : Snapshot.Connections)
		{
			std::printf("%04d  ", Connection.Id);
			PrintIp(Connection.SourceIp);
			std::printf(" -> ");
			PrintIp(Connection.DestinationIp);
			std::printf("  %12llu  %12llu\x1b[K\n", Connection.DownloadBytes >> 10, Connection.UploadBytes >> 10);
			++LinesDrawn;
		}

		/** Erases rows left over from connections that closed since the last redraw. */
		std::printf("\x1b[J");
	}
}

////////////////////////////////////////////////////////////////////////////////
static int32 SocksCommandEntry(const FContext& Context)
{
	const uint32 Port = Context.Get<uint32>(TEXT("-Port"), 24930u);
	if (Port == 0 || Port > MAX_uint16)
	{
		std::printf("Invalid port %u\n", Port);
		return 1;
	}

	Proxy::FProxyConfig Config;
	Config.Port = static_cast<uint16>(Port);
	Config.bAllowLan = true;

	Proxy::FProxyServer Server;
	if (FIoStatus Status = Server.Start(Config); !Status.IsOk())
	{
		std::printf("%ls\n", *Status.ToString());
		return 1;
	}

	std::printf("Listening on 0.0.0.0:%u\n\n", Config.Port);
	RunConsole(Server);

	Server.Stop();
	return 0;
}

////////////////////////////////////////////////////////////////////////////////
static FCommand SocksCommand(
	SocksCommandEntry,
	TEXT("Socks"),
	TEXT("Rudimentary SOCKS5 proxy to aid in testing IAS traffic"),
	{
		TArgument<uint32>(TEXT("-Port"), TEXT("Port to listen on (default=24930)")),
	}
);

} // namespace UE::IoStore::Tool

#endif // PLATFORM_WINDOWS
