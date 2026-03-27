// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BackgroundableTicker.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

/**
 *  Shared fixture utilities for WebTests (Http and WebSockets tests)
 *  -----------------------------------------------------------------------
 *
 *  Contains:
 *  - CVarHttpInsecureProtocolEnabled extern (defined in HttpModule.cpp)
 *  - FWebTestServerSettings: command-line driven server address helpers
 *  - FWebTestTickRunner: engine tick simulation with quit-requested loop
 *
 *  -----------------------------------------------------------------------
 */

/** Defined in HttpModule.cpp — allows tests to connect over plain http:// / ws:// */
extern TAutoConsoleVariable<bool> CVarHttpInsecureProtocolEnabled;

/**
 * Parses web test server connection settings from the command line.
 * Both Http and WebSocket tests target the same web server process.
 *
 * Command-line parameters:
 *   -web_server_ip=<ip>                    (default: 127.0.0.1)
 *   -web_server_websockets_port=<port>      (default: 8000)
 *   -web_server_http_port=<port>            (default: same as websockets port)
 */
struct FWebTestServerSettings
{
	FWebTestServerSettings()
		: WebServerIp(TEXT("127.0.0.1"))
		, WebServerPort(8000)
	{
		FParse::Value(FCommandLine::Get(), TEXT("web_server_ip="), WebServerIp);
		// Accept either param name; websockets tests historically used web_server_websockets_port.
		if (!FParse::Value(FCommandLine::Get(), TEXT("web_server_http_port="), WebServerPort))
		{
			FParse::Value(FCommandLine::Get(), TEXT("web_server_websockets_port="), WebServerPort);
		}
	}

	/** Base HTTP URL: "http://<ip>:<port>" */
	FString HttpUrlBase() const { return FString::Format(TEXT("http://{0}:{1}"), { *WebServerIp, WebServerPort }); }

	/** URL prefix for the http test routes: "http://<ip>:<port>/webtests/httptests" */
	FString UrlHttpTests() const { return FString::Format(TEXT("{0}/webtests/httptests"), { *HttpUrlBase() }); }

	/** Base WebSocket URL: "ws://<ip>:<port>" */
	FString WsUrlBase() const { return FString::Format(TEXT("ws://{0}:{1}"), { *WebServerIp, WebServerPort }); }

	/** URL prefix for the websocket test routes: "ws://<ip>:<port>/webtests/websocketstests" */
	FString UrlWebSocketsTests() const { return FString::Format(TEXT("{0}/webtests/websocketstests"), { *WsUrlBase() }); }

	FString WebServerIp;
	uint32  WebServerPort;
};

/**
 * Helper that provides engine-tick simulation for integration tests that drive async operations
 * (Http requests, WebSocket connections, etc.) from the game thread.
 *
 * Drives FTSBackgroundableTicker and FTSTicker at 60 FPS until RequestQuit() is called.
 * Intended to be used as a member variable in test fixtures, not as a base class.
 */
class FWebTestTickRunner
{
public:
	void SimulateEngineTick()
	{
		FTSBackgroundableTicker::GetCoreTicker().Tick(TickFrequency);
		FTSTicker::GetCoreTicker().Tick(TickFrequency);
		FPlatformProcess::Sleep(TickFrequency);
	}

	void RunUntilQuitRequested()
	{
		while (!bQuitRequested)
		{
			SimulateEngineTick();
		}
	}

	float TickFrequency  = 1.0f / 60; /*60 FPS*/
	bool  bQuitRequested = false;
	bool  bSucceeded     = false;
};
