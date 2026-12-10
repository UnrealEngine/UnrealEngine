// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

class IMessageContext;

namespace UE::Messaging
{
	/**
	 * Checks whether a message was sent from this host: by an endpoint in this process, or by a process that a transport
	 * reached over a loopback address.
	 *
	 * A message received from a transport (UdpMessaging, TcpMessaging, ...) enters the bus through IMessageBus::Forward, so it
	 * carries the transport's context as its original context. That context reports whether its peer address was loopback.
	 * A message sent or published by a local endpoint has no original context.
	 *
	 * The scope and addresses recorded in a message are not consulted, because a remote sender chooses them. A message that
	 * has been forwarded more than once, and a message from a transport that does not report loopback, count as not local.
	 * Same-host traffic that a transport receives on a non-loopback address (for example UDP multicast) also counts as not
	 * local, because a host on the network can forge that source address.
	 *
	 * Loopback means the last hop was on this host, not that the request started here. A relay the user runs on this host,
	 * such as UdpMessageTunnel or an SSH port forward to a TcpMessaging endpoint on 127.0.0.1, delivers remote traffic over
	 * loopback, and that traffic counts as local: running the relay is the user choosing to bring it in. For an outgoing
	 * TcpMessaging connection the peer address is the endpoint the user configured.
	 *
	 * Services use this to refuse requests from other hosts unless the user has opted in (see IsRemoteControlAllowed). It
	 * says where a message came from, not who sent it: the message bus does not authenticate senders.
	 *
	 * @param Context The context of the received message.
	 * @return true if the message was sent from this process or over loopback, false otherwise.
	 */
	MESSAGING_API bool IsSentFromLocalHost(const IMessageContext& Context);

	/**
	 * Whether the user opted in to this process acting on control requests from other hosts.
	 *
	 * Opt-in is any of: the top-level switch -Messaging (a process that asked to be reachable; whoever starts a game with it,
	 * the user or a tool on the user's behalf, is asking for it to be controlled over the message bus), the switch
	 * -MessagingAllowRemoteControl, or bAllowRemoteControl=True under [Messaging] in the engine ini.
	 *
	 * Evaluated once per process.
	 */
	MESSAGING_API bool IsRemoteControlAllowed();
}
