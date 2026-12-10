// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Modules/ModuleManager.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "TestHarness.h"
#include "WebSocketsLog.h"
#include "WebTestFixtures.h"
#include "XmppConnection.h"
#include "XmppLog.h"
#include "XmppMessages.h"
#include "XmppModule.h"
#include "catch2/generators/catch_generators.hpp"

/**
 *  XMPP Tests
 *  -----------------------------------------------------------------------------------------------
 *
 *  PURPOSE:
 *
 *  Integration Tests to make sure XMPP client features in C++ work well on different platforms, including but not limited
 *  to login and logout, messaging, and detecting and recovering from lost connections.
 *
 *  The tests need the XMPP endpoint of the web tests server (WebTestsServer), served from the root
 *  path of the websockets port. The server picks its behavior from the user name the test logs in with.
 *
 *  -----------------------------------------------------------------------------------------------
 */

#define XMPP_TAG "[XMPP]"

DEFINE_LOG_CATEGORY_STATIC(LogXmppTests, Log, All);

namespace UE::WebTests::Xmpp
{
	/** User names understood by the test server, see xmpptests/consumers.py */
	const TCHAR* const UserIdNormal = TEXT("webtests_user");
	const TCHAR* const UserIdStopRespondingAfterLogin = TEXT("stop_responding_after_login");
	const TCHAR* const UserIdCloseAfterLogin = TEXT("close_after_login");

	const TCHAR* const Password = TEXT("webtests_password");
	const TCHAR* const Domain = TEXT("webtests.local");
	const TCHAR* const ClientResource = TEXT("WebTests");

	struct FPingSettings
	{
		/** Defaults match FXmppServer */
		float PingInterval = 60.0f;
		float PingTimeout = 30.0f;
		int32 MaxPingRetries = 1;
	};

	/** Seconds from the last server response until the client logs out, when the server stops answering pings */
	static double GetExpectedSecondsToDetectUnresponsiveServer(const FPingSettings& PingSettings)
	{
		return PingSettings.PingInterval * (PingSettings.MaxPingRetries + 1) + PingSettings.PingTimeout;
	}

	/** Sets a console variable until the end of the scope */
	class FScopedConsoleVariable
	{
	public:
		FScopedConsoleVariable(const TCHAR* Name, const TCHAR* Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Variable != nullptr)
			{
				OldValue = Variable->GetString();
				Variable->Set(Value);
			}
		}

		~FScopedConsoleVariable()
		{
			if (Variable != nullptr)
			{
				Variable->Set(*OldValue);
			}
		}

		void Set(const TCHAR* Value)
		{
			if (Variable != nullptr)
			{
				Variable->Set(Value);
			}
		}

		bool IsValid() const
		{
			return Variable != nullptr;
		}

	private:
		IConsoleVariable* Variable = nullptr;
		FString OldValue;
	};
}

class FXmppTestFixture
{
	/**
	 * Declared first so it's set before the WebSockets module loads in the constructor, and restored after it's unloaded.
	 * Test programs don't load ini files, and libwebsockets clients reject a handshake whose subprotocol they don't know.
	 */
	UE::WebTests::Xmpp::FScopedConsoleVariable WebSocketsDefaultProtocols{ TEXT("WebSockets.DefaultProtocols"), TEXT("ws,wss,xmpp") };

public:
	FXmppTestFixture()
	{
#if !UE_BUILD_SHIPPING
		CVarHttpInsecureProtocolEnabled->Set(true);
#endif

		// Loaded through the module manager because the XMPP module resolves WebSockets through it. Both are unloaded in the
		// destructor so tests using their own FWebSocketsModule instance can't leave a stale WebSockets singleton behind.
		FModuleManager::Get().LoadModuleChecked(TEXT("WebSockets"));
		FModuleManager::Get().LoadModuleChecked(TEXT("XMPP"));

		LastTickTime = FPlatformTime::Seconds();
	}

	virtual ~FXmppTestFixture()
	{
		if (XmppConnection.IsValid())
		{
			if (XmppConnection->GetLoginStatus() == EXmppLoginStatus::LoggedIn)
			{
				XmppConnection->Logout();
				TickUntil([this]() { return XmppConnection->GetLoginStatus() == EXmppLoginStatus::LoggedOut; }, 5.0);
			}

			FXmppModule::Get().RemoveConnection(XmppConnection.ToSharedRef());
			XmppConnection.Reset();

			// Some websocket implementations release their resources asynchronously once their handles are closed. Shutting
			// the WebSockets module down before that can make them release into the next test's instances.
			const double SettleSeconds = 1.0;
			TickUntil([]() { return false; }, SettleSeconds);
		}

		FModuleManager::Get().UnloadModule(TEXT("XMPP"));
		FModuleManager::Get().UnloadModule(TEXT("WebSockets"));

		if (bWarningsDisabled)
		{
			LogXmpp.SetVerbosity(OldXmppVerbosity);
			LogWebSockets.SetVerbosity(OldWebSocketsVerbosity);
		}
	}

	/** For tests where the warnings are the expected outcome, e.g. ping timeouts or sending on a connection the server closed */
	void DisableWarningsInThisTest()
	{
		if (Settings.bVeryVerbose || bWarningsDisabled)
		{
			return;
		}

		bWarningsDisabled = true;
		OldXmppVerbosity = LogXmpp.GetVerbosity();
		LogXmpp.SetVerbosity(ELogVerbosity::Error);
		OldWebSocketsVerbosity = LogWebSockets.GetVerbosity();
		LogWebSockets.SetVerbosity(ELogVerbosity::Error);
	}

	TSharedRef<IXmppConnection> CreateConnection(const FString& UserId, const UE::WebTests::Xmpp::FPingSettings& PingSettings)
	{
		TSharedRef<IXmppConnection> NewConnection = FXmppModule::Get().CreateConnection(UserId);

		FXmppServer Server;
		// The websocket url is built as "<ServerAddr>:<ServerPort>"
		Server.ServerAddr = FString::Format(TEXT("ws://{0}"), { *Settings.WebServerIp });
		Server.ServerPort = Settings.WebServerWsPort;
		Server.Domain = UE::WebTests::Xmpp::Domain;
		Server.ClientResource = UE::WebTests::Xmpp::ClientResource;
		Server.bUseSSL = false;
		Server.PingInterval = PingSettings.PingInterval;
		Server.PingTimeout = PingSettings.PingTimeout;
		Server.MaxPingRetries = PingSettings.MaxPingRetries;
		// Same as the game, so only ping responses count as proof that the connection is alive
		Server.bResetPingTimeoutOnReceiveStanza = false;
		NewConnection->SetServer(Server);

		// Bound for the connection's whole lifetime, which ends after the test body, so it must only capture the fixture
		NewConnection->OnLoginChanged().AddLambda([this](const FXmppUserJid& /*UserJid*/, EXmppLoginStatus::Type LoginState)
		{
			if (LoginState == EXmppLoginStatus::LoggedOut && !LoggedOutTime.IsSet())
			{
				LoggedOutTime = FPlatformTime::Seconds();
			}
		});

		XmppConnection = NewConnection;
		return NewConnection;
	}

	bool LoginAndWait(const TSharedRef<IXmppConnection>& Connection, const FString& UserId, double TimeoutSeconds = 10.0)
	{
		TOptional<bool> bLoginSucceeded;
		FDelegateHandle LoginCompleteHandle = Connection->OnLoginComplete().AddLambda([&bLoginSucceeded](const FXmppUserJid& /*UserJid*/, bool bWasSuccess, const FString& Error)
		{
			if (!bWasSuccess)
			{
				UE_LOGF(LogXmppTests, Warning, "XMPP login failed: %ls", *Error);
			}
			bLoginSucceeded = bWasSuccess;
		});

		Connection->Login(UserId, UE::WebTests::Xmpp::Password);
		TickUntil([&bLoginSucceeded]() { return bLoginSucceeded.IsSet(); }, TimeoutSeconds);

		Connection->OnLoginComplete().Remove(LoginCompleteHandle);
		// Not checking the login status: the server may already have closed the connection within the same tick
		return bLoginSucceeded.Get(false);
	}

	/** Round trip through the server, which echoes messages back to the sender */
	bool SendMessageToSelfAndWaitForEcho(const TSharedRef<IXmppConnection>& Connection, double TimeoutSeconds = 5.0)
	{
		const FString Payload = FGuid::NewGuid().ToString();
		bool bEchoReceived = false;
		FDelegateHandle MessageHandle = Connection->Messages()->OnReceiveMessage().AddLambda([&bEchoReceived, &Payload](const TSharedRef<IXmppConnection>& /*Connection*/, const FXmppUserJid& /*FromJid*/, const TSharedRef<FXmppMessage>& Message)
		{
			bEchoReceived |= Message->Payload == Payload;
		});

		if (Connection->Messages()->SendMessage(Connection->GetUserJid(), TEXT("webtests"), Payload))
		{
			TickUntil([&bEchoReceived]() { return bEchoReceived; }, TimeoutSeconds);
		}

		Connection->Messages()->OnReceiveMessage().Remove(MessageHandle);
		return bEchoReceived;
	}

	/** Ticks with the real elapsed time, so the ping timers advance at wall clock speed. @return false on timeout */
	bool TickUntil(TFunctionRef<bool()> IsDone, double TimeoutSeconds)
	{
		const double StartTime = FPlatformTime::Seconds();
		while (!IsDone())
		{
			if (FPlatformTime::Seconds() - StartTime > TimeoutSeconds)
			{
				return false;
			}
			Tick();
		}
		return true;
	}

	void Tick()
	{
		const double Now = FPlatformTime::Seconds();
		const float DeltaTime = static_cast<float>(Now - LastTickTime);
		LastTickTime = Now;

		// Also ticks FTSBackgroundableTicker, which the XMPP objects are registered with
		FTSTicker::GetCoreTicker().Tick(DeltaTime);
		FPlatformProcess::Sleep(TickIntervalSeconds);
	}

	FWebTestSettings Settings;
	TSharedPtr<IXmppConnection> XmppConnection;
	/** When the connection first reported LoggedOut */
	TOptional<double> LoggedOutTime;
	double LastTickTime = 0.0;
	float TickIntervalSeconds = 1.0f / 60;
	bool bWarningsDisabled = false;
	ELogVerbosity::Type OldXmppVerbosity = ELogVerbosity::Log;
	ELogVerbosity::Type OldWebSocketsVerbosity = ELogVerbosity::Log;
};

TEST_CASE_METHOD(FXmppTestFixture, "XMPP can log in, receive echoed message and log out", XMPP_TAG)
{
	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdNormal, UE::WebTests::Xmpp::FPingSettings());

	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdNormal));
	CHECK(SendMessageToSelfAndWaitForEcho(Connection));

	Connection->Logout();
	CHECK(TickUntil([&Connection]() { return Connection->GetLoginStatus() == EXmppLoginStatus::LoggedOut; }, 5.0));
}

TEST_CASE_METHOD(FXmppTestFixture, "XMPP stays logged in while server answers pings", XMPP_TAG)
{
	UE::WebTests::Xmpp::FPingSettings PingSettings;
	PingSettings.PingInterval = 1.0f;
	// Well above a pong's round trip on a busy device or network, so one slow pong doesn't log the client out
	PingSettings.PingTimeout = 2.0f;
	PingSettings.MaxPingRetries = 0;

	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdNormal, PingSettings);
	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdNormal));

	// Long enough for unanswered pings to log out twice over
	const double StayLoggedInSeconds = UE::WebTests::Xmpp::GetExpectedSecondsToDetectUnresponsiveServer(PingSettings) * 2;
	const bool bLoggedOut = TickUntil([&Connection]() { return Connection->GetLoginStatus() != EXmppLoginStatus::LoggedIn; }, StayLoggedInSeconds);
	CHECK_FALSE(bLoggedOut);
}

TEST_CASE_METHOD(FXmppTestFixture, "XMPP logs out right away when server closes the connection", XMPP_TAG)
{
	DisableWarningsInThisTest();

	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdCloseAfterLogin, UE::WebTests::Xmpp::FPingSettings());

	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdCloseAfterLogin));
	const double LoggedInTime = FPlatformTime::Seconds();

	// Way below the ping interval: a closed websocket must not wait for ping detection
	const double MaxSecondsToDetect = 5.0;
	REQUIRE(TickUntil([this]() { return LoggedOutTime.IsSet(); }, MaxSecondsToDetect));
	CHECK(LoggedOutTime.GetValue() - LoggedInTime <= MaxSecondsToDetect);
}

TEST_CASE_METHOD(FXmppTestFixture, "XMPP logs out after missing pings when server stops responding without closing the connection", XMPP_TAG)
{
	DisableWarningsInThisTest();

	UE::WebTests::Xmpp::FPingSettings PingSettings;
	PingSettings.PingInterval = 2.0f;
	PingSettings.PingTimeout = 1.0f;
	PingSettings.MaxPingRetries = GENERATE(0, 1);

	const double ExpectedSecondsToDetect = UE::WebTests::Xmpp::GetExpectedSecondsToDetectUnresponsiveServer(PingSettings);
	const double ToleranceSeconds = 1.0;
	INFO("MaxPingRetries=" << PingSettings.MaxPingRetries << " ExpectedSecondsToDetect=" << ExpectedSecondsToDetect);

	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdStopRespondingAfterLogin, PingSettings);

	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdStopRespondingAfterLogin));
	const double LoggedInTime = FPlatformTime::Seconds();

	REQUIRE(TickUntil([this]() { return LoggedOutTime.IsSet(); }, ExpectedSecondsToDetect + ToleranceSeconds));

	// Until the pings time out the client keeps reporting LoggedIn for a connection the server no longer serves
	const double SecondsToDetect = LoggedOutTime.GetValue() - LoggedInTime;
	CHECK(SecondsToDetect >= ExpectedSecondsToDetect - ToleranceSeconds);
	CHECK(SecondsToDetect <= ExpectedSecondsToDetect + ToleranceSeconds);
}

TEST_CASE_METHOD(FXmppTestFixture, "XMPP pings right away after app resumes and logs out when server doesn't answer", XMPP_TAG)
{
	DisableWarningsInThisTest();

	const bool bPingOnAppResume = GENERATE(true, false);
	const float AppResumePingTimeout = 1.0f;
	const double ToleranceSeconds = 1.0;
	INFO("PingOnAppResume=" << bPingOnAppResume);

	UE::WebTests::Xmpp::FScopedConsoleVariable PingOnAppResume(TEXT("Xmpp.PingOnAppResume"), bPingOnAppResume ? TEXT("1") : TEXT("0"));
	UE::WebTests::Xmpp::FScopedConsoleVariable PingTimeout(TEXT("Xmpp.AppResumePingTimeout"), *LexToString(AppResumePingTimeout));
	REQUIRE(PingOnAppResume.IsValid());
	REQUIRE(PingTimeout.IsValid());

	// Default ping settings, so the regular pings can't detect the dead connection during the test
	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdStopRespondingAfterLogin, UE::WebTests::Xmpp::FPingSettings());

	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdStopRespondingAfterLogin));

	// Test programs may not pump the platform application, so simulate its resume notification
	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Broadcast();
	const double ResumeTime = FPlatformTime::Seconds();
	CHECK(Connection->IsVerifyingConnection() == bPingOnAppResume);

	const bool bLoggedOut = TickUntil([this]() { return LoggedOutTime.IsSet(); }, AppResumePingTimeout * 3);
	CHECK(bLoggedOut == bPingOnAppResume);
	if (bLoggedOut)
	{
		const double SecondsToDetect = LoggedOutTime.GetValue() - ResumeTime;
		CHECK(SecondsToDetect >= AppResumePingTimeout - ToleranceSeconds);
		CHECK(SecondsToDetect <= AppResumePingTimeout + ToleranceSeconds);
	}
}

TEST_CASE_METHOD(FXmppTestFixture, "XMPP stays logged in after app resumes while server answers pings", XMPP_TAG)
{
	const float AppResumePingTimeout = 1.0f;

	UE::WebTests::Xmpp::FScopedConsoleVariable PingOnAppResume(TEXT("Xmpp.PingOnAppResume"), TEXT("1"));
	UE::WebTests::Xmpp::FScopedConsoleVariable PingTimeout(TEXT("Xmpp.AppResumePingTimeout"), *LexToString(AppResumePingTimeout));
	REQUIRE(PingOnAppResume.IsValid());
	REQUIRE(PingTimeout.IsValid());

	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdNormal, UE::WebTests::Xmpp::FPingSettings());
	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdNormal));

	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Broadcast();
	CHECK(Connection->IsVerifyingConnection());
	CHECK(TickUntil([&Connection]() { return !Connection->IsVerifyingConnection(); }, AppResumePingTimeout));

	const bool bLoggedOut = TickUntil([&Connection]() { return Connection->GetLoginStatus() != EXmppLoginStatus::LoggedIn; }, AppResumePingTimeout * 3);
	CHECK_FALSE(bLoggedOut);
	CHECK(SendMessageToSelfAndWaitForEcho(Connection));
}

TEST_CASE_METHOD(FXmppTestFixture, "XMPP holds the resume ping until the network is ready", XMPP_TAG)
{
	DisableWarningsInThisTest();

	const float AppResumePingTimeout = 1.0f;
	const float AppResumeNetworkWaitTimeout = 10.0f;

	UE::WebTests::Xmpp::FScopedConsoleVariable PingOnAppResume(TEXT("Xmpp.PingOnAppResume"), TEXT("1"));
	UE::WebTests::Xmpp::FScopedConsoleVariable PingTimeout(TEXT("Xmpp.AppResumePingTimeout"), *LexToString(AppResumePingTimeout));
	UE::WebTests::Xmpp::FScopedConsoleVariable NetworkWaitTimeout(TEXT("Xmpp.AppResumeNetworkWaitTimeout"), *LexToString(AppResumeNetworkWaitTimeout));
	UE::WebTests::Xmpp::FScopedConsoleVariable SimulateNetworkNotReady(TEXT("Xmpp.Debug.SimulateNetworkNotReady"), TEXT("1"));
	REQUIRE(PingOnAppResume.IsValid());
	REQUIRE(PingTimeout.IsValid());
	REQUIRE(NetworkWaitTimeout.IsValid());
	REQUIRE(SimulateNetworkNotReady.IsValid());

	// The server stops answering, so the resume ping would log out within AppResumePingTimeout if it was sent
	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdStopRespondingAfterLogin, UE::WebTests::Xmpp::FPingSettings());
	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdStopRespondingAfterLogin));

	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Broadcast();

	const bool bLoggedOutWithoutNetwork = TickUntil([this]() { return LoggedOutTime.IsSet(); }, AppResumePingTimeout * 3);
	CHECK_FALSE(bLoggedOutWithoutNetwork);
	CHECK(Connection->IsVerifyingConnection());

	SimulateNetworkNotReady.Set(TEXT("0"));
	const double NetworkReadyTime = FPlatformTime::Seconds();

	REQUIRE(TickUntil([this]() { return LoggedOutTime.IsSet(); }, AppResumePingTimeout * 3));
	CHECK(LoggedOutTime.GetValue() - NetworkReadyTime <= AppResumePingTimeout + 1.0);
}

TEST_CASE_METHOD(FXmppTestFixture, "XMPP logs out when the network isn't ready in time after app resumes", XMPP_TAG)
{
	DisableWarningsInThisTest();

	const float AppResumeNetworkWaitTimeout = 1.0f;
	const double ToleranceSeconds = 1.0;

	UE::WebTests::Xmpp::FScopedConsoleVariable PingOnAppResume(TEXT("Xmpp.PingOnAppResume"), TEXT("1"));
	UE::WebTests::Xmpp::FScopedConsoleVariable NetworkWaitTimeout(TEXT("Xmpp.AppResumeNetworkWaitTimeout"), *LexToString(AppResumeNetworkWaitTimeout));
	UE::WebTests::Xmpp::FScopedConsoleVariable SimulateNetworkNotReady(TEXT("Xmpp.Debug.SimulateNetworkNotReady"), TEXT("1"));
	REQUIRE(PingOnAppResume.IsValid());
	REQUIRE(NetworkWaitTimeout.IsValid());
	REQUIRE(SimulateNetworkNotReady.IsValid());

	// A server that answers, so only the network wait can cause the logout
	TSharedRef<IXmppConnection> Connection = CreateConnection(UE::WebTests::Xmpp::UserIdNormal, UE::WebTests::Xmpp::FPingSettings());
	REQUIRE(LoginAndWait(Connection, UE::WebTests::Xmpp::UserIdNormal));

	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Broadcast();
	const double ResumeTime = FPlatformTime::Seconds();

	REQUIRE(TickUntil([this]() { return LoggedOutTime.IsSet(); }, AppResumeNetworkWaitTimeout * 3));
	const double SecondsToLogOut = LoggedOutTime.GetValue() - ResumeTime;
	CHECK(SecondsToLogOut >= AppResumeNetworkWaitTimeout - ToleranceSeconds);
	CHECK(SecondsToLogOut <= AppResumeNetworkWaitTimeout + ToleranceSeconds);
}
