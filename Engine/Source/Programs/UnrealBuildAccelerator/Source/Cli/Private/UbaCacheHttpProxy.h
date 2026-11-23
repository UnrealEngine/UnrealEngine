// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaStringBuffer.h"

namespace uba
{
	class ManualResetEvent;
	class LogWriter;
	class NetworkBackend;

	// Connects to a cache server and hosts a http server showing live cache server status.
	// Runs until exitEvent is set.
	bool RunCacheProxy(LogWriter& logWriter, NetworkBackend& backend, ManualResetEvent& exitEvent, StringView cacheHost, u16 cachePort, u16 httpPort, const u8* cryptoKey128);
}
