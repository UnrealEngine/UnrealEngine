// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Queue.h"
#include "XmppConnection.h"
#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "HAL/ThreadSafeBool.h"

class FXmppConnectionStrophe;
class FStropheStanza;

#if WITH_XMPP_STROPHE

struct FXmppPingReceivedInfo
{
public:
	FXmppUserJid FromJid;
	FString PingId;

public:
	FXmppPingReceivedInfo()
	{
	}

	FXmppPingReceivedInfo(FXmppUserJid&& InFromJid, FString&& InPingId)
		: FromJid(MoveTemp(InFromJid))
		, PingId(MoveTemp(InPingId))
	{
	}
};

class FXmppPingStrophe
	: public FTSTickerObjectBase
{
public:
	// FXmppPingStrophe
	FXmppPingStrophe(FXmppConnectionStrophe& InConnectionManager);
	virtual ~FXmppPingStrophe();

	// FTSTickerObjectBase
	virtual bool Tick(float DeltaTime) override;

	/** Clear any caches on disconnect */
	void OnDisconnect();
	void OnReconnect();

	/** Determine if an incoming stanza is a ping stanza */
	bool ReceiveStanza(const FStropheStanza& IncomingStanza);

	/** Reset the ping timer (usually due to incoming/outgoing traffic) */
	void ResetPingTimer();

	/** Reset the pong timer (usually due to incoming traffic) */
	void ResetPongTimer();

	/** @return true from the app returning to foreground until the ping sent for it, once the network is ready, is answered or times out */
	bool IsVerifyingConnectionAfterAppResume() const;

protected:
	/** Process parsing a ping we have received and queue it to be replied to */
	bool HandlePingStanza(const FStropheStanza& PingStanza);

	/** Queue a reply to a specific ping we received */
	void ReplyToPing(FXmppPingReceivedInfo&& ReceivedPing);

	/** Send a ping from the client to the server */
	void SendClientPing();

	/** Check the current status of our Xmpp ping responses; may lead to disconnection requests */
	void CheckXmppPongTimeout(float DeltaTime);

	/** After the app returned to foreground, send the ping once the network is ready, or log out if it takes too long */
	void TickAppResumeNetworkWait(float DeltaTime);

	/** Remove pending messages and engine KeepAwake calls */
	void CleanupMessages();

	/** Request a ping, the connection may have died while the app was suspended. Can be called from any thread. */
	void HandleApplicationHasEnteredForeground();

private:
	/** Connection manager controls sending data to XMPP thread */
	FXmppConnectionStrophe& ConnectionManager;

	/** Queued pings we have received but haven't processed */
	TQueue<FXmppPingReceivedInfo> IncomingPings;

	/** The time since we last sent the server a ping */
	float TimeSinceLastClientPing;

	/** Are we waiting for a pong? */
	bool bWaitingForPong;

	/** The amount of seconds since the server last responded to our ping request */
	float SecondsSinceLastServerPong;

	/** Have we received a pong since the last tick? */
	FThreadSafeBool bHasReceievedServerPong;

	/** Number of missed pongs */
	int32 MissedPongs;

	/** Set when the app returned to foreground, the ping is sent on the next tick */
	FThreadSafeBool bAppResumePingRequested;

	/** After the app returned to foreground, the ping is held until the platform network is ready */
	bool bWaitingForNetworkAfterAppResume;

	/** Time spent in bWaitingForNetworkAfterAppResume */
	float SecondsWaitingForNetwork;

	/** Is the pong we are waiting for the answer to the ping sent after the app returned to foreground? */
	bool bWaitingForAppResumePong;

	/** Handle to our FCoreDelegates::ApplicationHasEnteredForegroundDelegate binding */
	FDelegateHandle ApplicationHasEnteredForegroundHandle;
};

#endif
