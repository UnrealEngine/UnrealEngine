// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebTestsServer.h"
#include "WebTestsTlsProxy.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "HttpServerModule.h"
#include "WebSocketServerModule.h"
#include "Modules/ModuleManager.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(WebTestsServerCpp, "WebTestsServerCpp");

// ---------------------------------------------------------------------------
// Deferred response queue implementation (shared with WebTestsHttpServer.cpp)
// ---------------------------------------------------------------------------
static FCriticalSection GDeferredResponsesLock;
static TArray<FDeferredResponse> GDeferredResponses;

void EnqueueDeferredResponse(FHttpResultCallback&& OnComplete, TUniquePtr<FHttpServerResponse>&& Response)
{
	FScopeLock Lock(&GDeferredResponsesLock);
	GDeferredResponses.Add({ MoveTemp(OnComplete), MoveTemp(Response) });
}

void FlushDeferredResponses()
{
	TArray<FDeferredResponse> ToFlush;
	{
		FScopeLock Lock(&GDeferredResponsesLock);
		ToFlush = MoveTemp(GDeferredResponses);
	}
	for (FDeferredResponse& Deferred : ToFlush)
	{
		Deferred.OnComplete(MoveTemp(Deferred.Response));
	}
}

int32 RunWebTestsServer(int32 ArgC, TCHAR** ArgV)
{
	using namespace UE::MainLoop;

	FContext Context(ArgC, ArgV);
	FLoop Loop(Context);
	ON_SCOPE_EXIT
	{
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
	};
	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}

	// Bind to 0.0.0.0 so remote test devices can reach the server via LAN IP
	GConfig->SetString(TEXT("HTTPServer.Listeners"), TEXT("DefaultBindAddress"), TEXT("any"), GEngineIni);

	// Tests open many short-lived connections in quick succession. With the defaults (a backlog of 16 and
	// one accept per tick) the backlog can fill up between ticks, and the OS then refuses new connections.
	GConfig->SetInt(TEXT("HTTPServer.Listeners"), TEXT("DefaultConnectionsBacklogSize"), 1024, GEngineIni);
	GConfig->SetInt(TEXT("HTTPServer.Listeners"), TEXT("DefaultMaxConnectionsAcceptPerFrame"), 256, GEngineIni);

	const uint32 HttpPort = 8000;
	const uint32 WebSocketPort = 8001;

	// TLS test ports in front of the two servers below, see WebTestsTlsProxy.h. They start first: launchers wait for
	// the plain ports to accept connections, and generating the certificates must not delay the info route past
	// the clients' timeout. A failure leaves the plain servers running; /webtests/ssltests/info then answers 404 and
	// clients skip their TLS tests.
	const bool bTlsEnabled = !FParse::Param(FCommandLine::Get(), TEXT("ssl_disable"));
	if (bTlsEnabled)
	{
		FWebTestsTlsSettings TlsSettings;
		FParse::Value(FCommandLine::Get(), TEXT("ssl_base_port="), TlsSettings.BasePort);
		FParse::Value(FCommandLine::Get(), TEXT("ssl_ca_dir="), TlsSettings.CaDirectory, /*bShouldStopOnSeparator=*/false);

		FString SubjectAltNameList;
		if (FParse::Value(FCommandLine::Get(), TEXT("ssl_san="), SubjectAltNameList, /*bShouldStopOnSeparator=*/false))
		{
			SubjectAltNameList.ParseIntoArray(TlsSettings.ExtraSubjectAltNames, TEXT(","), true);
		}

		StartTlsProxies(TlsSettings, HttpPort, WebSocketPort);
	}

	StartHttpServer(HttpPort);
	StartWebSocketServer(WebSocketPort);

	const float TickInterval = 1.0f / 60.0f;
	double LastTickTime = FPlatformTime::Seconds();
	while (!IsEngineExitRequested())
	{
		FlushDeferredResponses();
		// A loop iteration takes longer than the sleep, so the measured time keeps the server's timeouts accurate.
		const double CurrentTime = FPlatformTime::Seconds();
		FTSTicker::GetCoreTicker().Tick(static_cast<float>(CurrentTime - LastTickTime));
		LastTickTime = CurrentTime;
		FPlatformProcess::SleepNoStats(TickInterval);
	}

	// Before the servers it forwards to, so no new connection reaches them while they shut down.
	StopTlsProxies();
	FHttpServerModule::Get().StopAllListeners();
	FWebSocketServerModule::Get().StopAllServers();

	return 0;
}

#if !PLATFORM_MAC
INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	return RunWebTestsServer(ArgC, ArgV);
}
#endif
