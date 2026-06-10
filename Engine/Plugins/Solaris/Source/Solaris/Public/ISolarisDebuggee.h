// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FSolarisDebugMessage;
class ISolarisDebuggee;

/**
 * Represents all existing debug clients, e.g. VSCode, Emacs
 */
class ISolarisDebugClients
{
public:
	/**
	 * Pass a message (typically a response or event) to a client
	 */
	virtual void ProcessMessageForClient(const FSolarisDebugMessage& Message) = 0;

	/**
	 * Called when the owning debuggee has been destroyed
	 */
	virtual void OnDebuggeeDestroyed(class ISolarisDebuggee* DestroyedDebuggee) = 0;
};

/**
 * Represents a debug server performing the actual debugging
 */
class ISolarisDebuggee
{
public:
	/**
	 * Inform debuggee how to communicate with client
	 * Must be called before any call to Connect() or ProcessMessage()
	 */
	AUTORTFM_DISABLE virtual void Configure(ISolarisDebugClients* Clients) = 0;

	/**
	 * Pass a message (typically a request) from a client to the debuggee
	 */
	AUTORTFM_DISABLE virtual void ProcessMessageFromClient(const FSolarisDebugMessage& Message) = 0;

};
