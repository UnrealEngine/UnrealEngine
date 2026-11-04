// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/**
 * Stdio proxy mode (-mcp-proxy), what an MCP client starts to share a daemon. Forwards the JSON-RPC lines
 * between stdin/stdout and the daemon of this build, and starts the daemon when none is running.
 * It answers initialize itself and does no engine initialization, so it starts at once.
 *
 * Exits when stdin reaches EOF and the daemon has answered every request sent, or when the process
 * that started it is gone. Returns the process exit code.
 */
int32 RunStdioProxy();
