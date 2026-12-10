// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "HttpServerModule.h"
#include "IPAddress.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/CredentialsService.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

GROUP_TEST_CASE("HttpServerListenerTest", "SubmitTool::Logic::FHttpServerListener::StartListeningReportsBusyPort", "[SubmitTool][Logic][FHttpServerListener]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	// Test mode silences LogSubmitToolDebug; the Horde log parsing markers below need to reach the output.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::Display);

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	CHECK_EQUALS(TEXT("Socket subsystem available"), SocketSubsystem != nullptr, true);
	if (SocketSubsystem == nullptr)
	{
		return;
	}

	// Same address the HTTP server listener binds (localhost -> loopback), on a free port picked by the OS.
	TSharedRef<FInternetAddr> Address = SocketSubsystem->CreateInternetAddr();
	Address->SetLoopbackAddress();
	Address->SetPort(0);
	FSocket* PortHolder = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("HttpServerListenerTest"), Address->GetProtocolType());
	CHECK_EQUALS(TEXT("Port holder socket created"), PortHolder != nullptr, true);
	if (PortHolder == nullptr)
	{
		return;
	}
	const bool bBound = PortHolder->Bind(*Address);
	CHECK_EQUALS(TEXT("Port holder bound"), bBound, true);
	if (!bBound)
	{
		SocketSubsystem->DestroySocket(PortHolder);
		return;
	}
	const int32 Port = PortHolder->GetPortNo();

	FHttpServerListener Listener(TEXT("/submittool/test"), EHttpServerRequestVerbs::VERB_GET, Port,
		FHttpRequestHandler::CreateLambda([](const FHttpServerRequest&, const FHttpResultCallback&) { return false; }));
	// The expected bind failure logs LogHttpListener: Error, which Horde would otherwise count as a step error.
	UE_LOGF(LogSubmitToolDebug, Display, "<-- Suspend Log Parsing -->");
	CHECK_EQUALS(TEXT("A port held by another socket is reported"), Listener.StartListening(), false);
	UE_LOGF(LogSubmitToolDebug, Display, "<-- Resume Log Parsing -->");
	CHECK_EQUALS(TEXT("No router is kept after the failure"), Listener.IsListening(), false);

	PortHolder->Close();
	SocketSubsystem->DestroySocket(PortHolder);

	// Starting the module's listeners rebinds the ports earlier tests left registered, which can fail on Mac.
	UE_LOGF(LogSubmitToolDebug, Display, "<-- Suspend Log Parsing -->");
	const bool bRebound = Listener.StartListening();
	UE_LOGF(LogSubmitToolDebug, Display, "<-- Resume Log Parsing -->");
	CHECK_EQUALS(TEXT("Once the port is free the same listener binds"), bRebound, true);
	Listener.StopListening();
	// StopListening leaves the module's listener on the port.
	FHttpServerModule::Get().StopAllListeners();
}

#endif // WITH_LOW_LEVEL_TESTS
