// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "XmppStrophe/XmppPingStrophe.h"
#include "XmppStrophe/StropheStanza.h"
#include "XmppStrophe/StropheStanzaConstants.h"
#include "XmppStrophe/XmppConnectionStrophe.h"
#include "XmppLog.h"
#include "XmppNetworkConnectivity.h"
#include "Misc/Guid.h"
#include "Misc/EmbeddedCommunication.h"
#include "Containers/BackgroundableTicker.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Stats/Stats.h"

#if WITH_XMPP_STROPHE

#define TickRequesterId FName("StrophePing")

static TAutoConsoleVariable<bool> CVarXmppPingOnAppResume(
	TEXT("Xmpp.PingOnAppResume"),
	XMPP_PING_ON_APP_RESUME_BY_DEFAULT != 0,
	TEXT("When the app returns to foreground, ping the server right away and log out if it doesn't answer within Xmpp.AppResumePingTimeout. ")
	TEXT("A connection that was suspended can be dead without reporting any error, and would otherwise only be detected by the regular ping timeouts."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarXmppAppResumePingTimeout(
	TEXT("Xmpp.AppResumePingTimeout"),
	5.0f,
	TEXT("Seconds to wait for the answer to the ping sent when the app returns to foreground, see Xmpp.PingOnAppResume."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarXmppAppResumeNetworkWaitTimeout(
	TEXT("Xmpp.AppResumeNetworkWaitTimeout"),
	10.0f,
	TEXT("Seconds to wait for the platform network to be ready before sending the ping when the app returns to foreground. ")
	TEXT("The connection is logged out if the network isn't ready by then, see Xmpp.PingOnAppResume."),
	ECVF_Default);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<bool> CVarXmppDebugSimulateNetworkNotReady(
	TEXT("Xmpp.Debug.SimulateNetworkNotReady"),
	false,
	TEXT("Testing: report the platform network as not ready to the ping sent when the app returns to foreground."),
	ECVF_Default);
#endif

static bool IsNetworkReadyForAppResumePing()
{
#if !UE_BUILD_SHIPPING
	if (CVarXmppDebugSimulateNetworkNotReady.GetValueOnAnyThread())
	{
		return false;
	}
#endif
	return UE::Xmpp::Private::FXmppNetworkConnectivity::IsNetworkReady();
}

FXmppPingStrophe::FXmppPingStrophe(FXmppConnectionStrophe& InConnectionManager)
	: FTSTickerObjectBase(0.0f, FTSBackgroundableTicker::GetCoreTicker())
	, ConnectionManager(InConnectionManager)
	, TimeSinceLastClientPing(0.0f)
	, bWaitingForPong(false)
	, SecondsSinceLastServerPong(0.0f)
	, bHasReceievedServerPong(false)
	, MissedPongs(0)
	, bAppResumePingRequested(false)
	, bWaitingForNetworkAfterAppResume(false)
	, SecondsWaitingForNetwork(0.0f)
	, bWaitingForAppResumePong(false)
{
	ApplicationHasEnteredForegroundHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddRaw(this, &FXmppPingStrophe::HandleApplicationHasEnteredForeground);
}

FXmppPingStrophe::~FXmppPingStrophe()
{
	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(ApplicationHasEnteredForegroundHandle);
	CleanupMessages();
}

bool FXmppPingStrophe::Tick(float DeltaTime)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FXmppPingStrophe_Tick);

	// Process our ping queue and send pongs
	while (!IncomingPings.IsEmpty())
	{
		FXmppPingReceivedInfo ReceivedPing;
		if (IncomingPings.Dequeue(ReceivedPing))
		{
			FEmbeddedCommunication::AllowSleep(TickRequesterId);
			ReplyToPing(MoveTemp(ReceivedPing));
		}
	}

	// Consumed even when logged out, so a resume from before the login doesn't trigger a check later
	const bool bAppResumed = bAppResumePingRequested.AtomicSet(false);
	if (ConnectionManager.GetLoginStatus() != EXmppLoginStatus::LoggedIn)
	{
		return true;
	}

	if (bAppResumed && CVarXmppPingOnAppResume.GetValueOnAnyThread())
	{
		UE_LOGF(LogXmpp, Log, "App returned to foreground, checking the XMPP connection is still alive once the network is ready");
		ResetPongTimer();
		bWaitingForNetworkAfterAppResume = true;
		SecondsWaitingForNetwork = 0.0f;
	}

	if (bWaitingForNetworkAfterAppResume)
	{
		// The resume tick's DeltaTime may include time spent suspended, don't count it
		TickAppResumeNetworkWait(bAppResumed ? 0.0f : DeltaTime);
		return true;
	}

	// Handle XMPP client pings
	TimeSinceLastClientPing += DeltaTime;
	if (TimeSinceLastClientPing >= ConnectionManager.GetServer().PingInterval)
	{
		SendClientPing();
		return true;
	}

	if (bWaitingForPong)
	{
		CheckXmppPongTimeout(DeltaTime);
	}

	// Continue ticking
	return true;
}

void FXmppPingStrophe::TickAppResumeNetworkWait(float DeltaTime)
{
	SecondsWaitingForNetwork += DeltaTime;

	if (IsNetworkReadyForAppResumePing())
	{
		UE_LOGF(LogXmpp, Log, "Network ready after %0.2f seconds, sending XMPP ping", SecondsWaitingForNetwork);
		bWaitingForNetworkAfterAppResume = false;
		SendClientPing();
		bWaitingForAppResumePong = bWaitingForPong;
		return;
	}

	const float AppResumeNetworkWaitTimeout = CVarXmppAppResumeNetworkWaitTimeout.GetValueOnAnyThread();
	if (SecondsWaitingForNetwork < AppResumeNetworkWaitTimeout)
	{
		return;
	}

	// The connection can't have survived that long without network, the regular reconnect waits for the network
	UE_LOGF(LogXmpp, Warning, "Network not ready after %0.2f seconds since the app returned to foreground, logging out of XMPP", AppResumeNetworkWaitTimeout);
	ResetPongTimer();
	ConnectionManager.Logout();
}

void FXmppPingStrophe::OnDisconnect()
{
	CleanupMessages();

	// Reset our client ping timer
	ResetPingTimer();

	// Reset our client ping response timer
	ResetPongTimer();
}

void FXmppPingStrophe::OnReconnect()
{

}

bool FXmppPingStrophe::ReceiveStanza(const FStropheStanza& IncomingStanza)
{
	// All ping stanzas are IQ
	if (IncomingStanza.GetName() != Strophe::SN_IQ) // Must be an IQ element
	{
		return false;
	}

	// Store StanzaType for multiple comparisons
	const FString StanzaType = IncomingStanza.GetType();

	const bool bIsErrorType = StanzaType == Strophe::ST_ERROR;
	const bool bIsGetType = StanzaType == Strophe::ST_GET;
	const bool bIsResultType = StanzaType == Strophe::ST_RESULT;
	// Check if this is a ping stanza type (type of "get", "Result" or "error")
	if (!bIsGetType && !bIsResultType && !bIsErrorType )
	{
		return false;
	}

	// Check if this is a server-pong (result type)
	if (bIsResultType)
	{
		// Log that a pong has happened
		bHasReceievedServerPong = true;
		return true;
	}

	// Check if we have a ping child in the ping namespace
	if (!IncomingStanza.HasChildByNameAndNamespace(Strophe::SN_PING, Strophe::SNS_PING))
	{
		return false;
	}

	// Ignore ping errors (it means whoever we pinged just didn't support pings)
	if (bIsErrorType)
	{
		return true;
	}

	return HandlePingStanza(IncomingStanza);
}

void FXmppPingStrophe::ResetPingTimer()
{
	UE_LOGF(LogXmpp, VeryVerbose, "Resetting timer for Client-To-Server XMPP Ping");
	TimeSinceLastClientPing = 0.0f;
}

void FXmppPingStrophe::ResetPongTimer()
{
	UE_LOGF(LogXmpp, VeryVerbose, "Resetting timer for Client-To-Server XMPP Pong");

	bWaitingForPong = false;
	bHasReceievedServerPong = false;
	SecondsSinceLastServerPong = 0.0f;
	MissedPongs = 0;
	bWaitingForNetworkAfterAppResume = false;
	bWaitingForAppResumePong = false;
}

bool FXmppPingStrophe::IsVerifyingConnectionAfterAppResume() const
{
	// The request counts too, so nothing slips through between the app resuming and the next tick sending the ping
	return CVarXmppPingOnAppResume.GetValueOnAnyThread() && (bAppResumePingRequested || bWaitingForNetworkAfterAppResume || bWaitingForAppResumePong);
}

void FXmppPingStrophe::HandleApplicationHasEnteredForeground()
{
	bAppResumePingRequested = true;
}

bool FXmppPingStrophe::HandlePingStanza(const FStropheStanza& PingStanza)
{
	FEmbeddedCommunication::KeepAwake(TickRequesterId, false);
	IncomingPings.Enqueue(FXmppPingReceivedInfo(PingStanza.GetFrom(), PingStanza.GetId()));
	return true;
}

void FXmppPingStrophe::ReplyToPing(FXmppPingReceivedInfo&& ReceivedPing)
{
	if (ConnectionManager.GetLoginStatus() != EXmppLoginStatus::LoggedIn)
	{
		return;
	}

	FStropheStanza PingReply(ConnectionManager, Strophe::SN_IQ);
	{
		PingReply.SetFrom(ConnectionManager.GetUserJid());
		PingReply.SetTo(ReceivedPing.FromJid);
		PingReply.SetId(MoveTemp(ReceivedPing.PingId));
		PingReply.SetType(Strophe::ST_RESULT);
	}

	ConnectionManager.SendStanza(MoveTemp(PingReply));
}

void FXmppPingStrophe::SendClientPing()
{
	UE_LOGF(LogXmpp, Verbose, "Sending Client-To-Server XMPP Ping");

	FStropheStanza ClientPing(ConnectionManager, Strophe::SN_IQ);
	{
		ClientPing.SetFrom(ConnectionManager.GetUserJid());
		ClientPing.SetTo(ConnectionManager.GetServer().Domain);
		ClientPing.SetType(Strophe::ST_GET);
		ClientPing.SetId(FGuid::NewGuid().ToString());

		FStropheStanza PingChild(ConnectionManager, Strophe::SN_PING);
		{
			PingChild.SetNamespace(Strophe::SNS_PING);
		}
		ClientPing.AddChild(PingChild);
	}

	if (ConnectionManager.SendStanza(MoveTemp(ClientPing)))
	{
		ResetPingTimer();
		bWaitingForPong = true;
	}
}

void FXmppPingStrophe::CheckXmppPongTimeout(float DeltaTime)
{
	// Check if we have received our ping response
	if (bHasReceievedServerPong)
	{
		// Reset our ping tracking
		ResetPongTimer();
	}
	else
	{
		const FXmppServer& XmppServer = ConnectionManager.GetServer();

		// We haven't received our ping response yet, so increment our timer
		SecondsSinceLastServerPong += DeltaTime;
		if (bWaitingForAppResumePong)
		{
			// No retries: after a suspension, a connection that doesn't answer quickly is most likely dead
			const float AppResumePingTimeout = CVarXmppAppResumePingTimeout.GetValueOnAnyThread();
			if (SecondsSinceLastServerPong >= AppResumePingTimeout)
			{
				UE_LOGF(LogXmpp, Warning, "XMPP Ping Timeout of %0.2f seconds reached after the app returned to foreground", AppResumePingTimeout);
				ResetPongTimer();
				ConnectionManager.Logout();
			}
		}
		else if (SecondsSinceLastServerPong >= XmppServer.PingTimeout)
		{
			++MissedPongs;
			UE_LOGF(LogXmpp, Warning, "XMPP Ping Timeout of %0.2f seconds reached, of %d/%d allowed", XmppServer.PingTimeout, MissedPongs, XmppServer.MaxPingRetries);
			if (MissedPongs > XmppServer.MaxPingRetries)
			{
				// We have detected a timeout, so disconnect from xmpp
				UE_LOGF(LogXmpp, Warning, "Max missed XMPP pings detected (%d/%d)", MissedPongs, XmppServer.MaxPingRetries);
				ResetPongTimer();
				ConnectionManager.Logout();
			}
			else
			{
				// We have not reached our maximum amount of missed ping responses
				bWaitingForPong = false;
				SecondsSinceLastServerPong = 0.0f;
			}
		}
	}
}

void FXmppPingStrophe::CleanupMessages()
{
	while (!IncomingPings.IsEmpty())
	{
		FXmppPingReceivedInfo ReceivedPing;
		IncomingPings.Dequeue(ReceivedPing);
		FEmbeddedCommunication::AllowSleep(TickRequesterId);
	}
}

#undef TickRequesterId

#endif
