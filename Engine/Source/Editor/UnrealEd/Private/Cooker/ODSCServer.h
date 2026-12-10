// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "CookOnTheFlyNetServer.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class ITargetPlatform;

namespace UE::Cook
{

class FODSCClientData;
class FODSCRequestQueue;

struct FODSCServerOptions
{
	/** Platforms clients may connect as. Empty allows every platform, each prepared when its first request arrives. */
	TArray<ITargetPlatform*> TargetPlatforms;

	ECookOnTheFlyNetworkServerProtocol Protocol = ECookOnTheFlyNetworkServerProtocol::Tcp;

	/** INDEX_NONE binds the default port. */
	int32 Port = INDEX_NONE;

	/**
	 * The server shares its process with an editor. Requests then leave package file handles and garbage collection alone,
	 * since either would disturb open assets, and they compile from the editor's live materials, unsaved edits included.
	 */
	bool bHostedInEditor = false;
};

enum class EODSCServerRequestResult : uint8
{
	/** Nothing was queued. */
	None,

	/** A recompile ran, the loaded materials may have changed. */
	Recompiled,

	/** The client reset its cache, which is the point where it has changed content. */
	CacheReset,
};

/**
 * Answers on demand shader compilation requests from cooked clients. Connection threads queue the requests and block, and the
 * owner of the server runs them on the game thread by calling ProcessPendingRequest, because only the game thread can load
 * materials and compile shaders. Hosted by the ODSC server commandlet and by the editor.
 */
class FODSCServer
{
public:
	explicit FODSCServer(FODSCServerOptions InOptions);
	~FODSCServer();

	FODSCServer(FODSCServer const&) = delete;
	FODSCServer& operator=(FODSCServer const&) = delete;

	/**
	 * Fetches or compiles the global shader map of every given platform that has not been prepared yet. A platform nobody warmed
	 * is prepared when its first request arrives, so calling this only moves that cost ahead of the first client, for example before
	 * Start so the ready line means the platform can be served. Game thread only.
	 *
	 * Hosted in an editor, a shader platform that already has a global shader map is left alone. The editor has one for the platform it
	 * renders with, and building it again for a target platform replaces the map the renderer is using. That map serves the same platform's clients.
	 */
	void WarmGlobalShaders(TConstArrayView<ITargetPlatform*> InTargetPlatforms);

	/** Creates the network server and starts listening. Logs the failure and returns false when it cannot. */
	bool Start();

	/**
	 * Cancels queued requests, releasing the connection threads blocked on them, and destroys the network server. Safe to
	 * call more than once. A stopped server cannot be started again, make a new one.
	 */
	void Stop();

	bool IsRunning() const;

	/** Game thread only. Runs at most one queued request. */
	EODSCServerRequestResult ProcessPendingRequest();

	/** Blocks until a request is queued or the timeout passes. */
	void WaitForRequests(uint32 InTimeoutMs);

	int32 NumConnections() const;

	/**
	 * Tells every connected client that shaders changed, so each one requests them again. A command makes the client run that
	 * RecompileShaders command, one of Global, Changed or All, and the materials at the object paths are recompiled together with
	 * the instances that depend on them. Either can be empty. Returns how many clients the message reached.
	 */
	int32 BroadcastShadersChanged(FString const& InCommand, TConstArrayView<FString> InObjectPaths);

	/** Empty until Start has succeeded. */
	FString const& GetListenAddress() const
	{
		return ListenAddress;
	}

private:
	FODSCServerOptions Options;
	FString ListenAddress;

	/** Platforms whose global shaders were prepared, by PlatformName. Game thread only. */
	TSet<FString> WarmedPlatformNames;

	struct FConnectionEntry
	{
		ICookOnTheFlyClientConnection* Connection = nullptr;

		/** A message is written to the socket in several steps. The responses come from the connection's worker thread and the broadcasts from the game thread. */
		TSharedRef<FCriticalSection> SendLock = MakeShared<FCriticalSection>();
	};

	/**
	 * Sends a message with the connection's send lock held. Only for the connection of the calling thread, which is its worker. A connection
	 * is destroyed only after its worker has exited, so it outlives this call without ConnectionsLock being held across the send. Holding
	 * it there would stall every other connection's lookup, and the broadcast, behind a slow client.
	 */
	bool SendLocked(ICookOnTheFlyClientConnection& InConnection, UE::Cook::FCookOnTheFlyMessage const& InMessage);

	/** Connected clients. A connection is removed here before it is destroyed, so the lock is held while sending. */
	FCriticalSection ConnectionsLock;
	TArray<FConnectionEntry> Connections;

	// The network server is declared last so it is destroyed first, joining the connection threads before the state their handlers point at.
	TUniquePtr<FODSCRequestQueue> RequestQueue;
	TUniquePtr<FODSCClientData> ClientData;
	TSharedPtr<ICookOnTheFlyNetworkServer> NetworkServer;
};

}
