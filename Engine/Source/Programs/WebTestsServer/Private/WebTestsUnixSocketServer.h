// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"

/**
 * HTTP over a Unix domain socket, for the "Http Methods over Unix Domain Socket" client test.
 *
 * Answers GET, POST, PUT and DELETE on /webtests/unixsockettests/<param> with 200 and <param> as the body, and
 * reports the number of request body bytes it read in an X-Request-Body-Length header. Every
 * response closes its connection. The HTTP server module only listens on TCP ports, so this is a minimal HTTP/1.1
 * responder of its own.
 */

/**
 * Binds SocketPath, replacing a socket file left behind by an earlier run, and starts the server thread.
 * Returns false, with the reason logged, when nothing listens on SocketPath: the path is too long, the OS has no
 * Unix domain sockets, or bind, listen or the thread failed.
 */
bool StartUnixSocketServer(const FString& SocketPath);

/** Stops the server thread and removes the socket file. */
void StopUnixSocketServer();
