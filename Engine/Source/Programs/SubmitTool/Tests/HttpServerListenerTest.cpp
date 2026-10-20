// Copyright Epic Games, Inc. All Rights Reserved.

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
	CHECK_EQUALS(TEXT("A port held by another socket is reported"), Listener.StartListening(), false);
	CHECK_EQUALS(TEXT("No router is kept after the failure"), Listener.IsListening(), false);

	PortHolder->Close();
	SocketSubsystem->DestroySocket(PortHolder);

	CHECK_EQUALS(TEXT("Once the port is free the same listener binds"), Listener.StartListening(), true);
	Listener.StopListening();
	// StopListening leaves the module's listener on the port.
	FHttpServerModule::Get().StopAllListeners();
}

#endif // WITH_LOW_LEVEL_TESTS
