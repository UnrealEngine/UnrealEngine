// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::Xmpp::Private
{

/**
 * Platform network readiness. After the app resumes, the platform may need a moment to bring the network back, and a ping
 * sent before that can't be answered. Platforms without an implementation report the network as always ready.
 */
class FXmppNetworkConnectivity
{
public:
	static void Init();
	static void Shutdown();

	/** @return true when connections can be used. Can be called from any thread. */
	static bool IsNetworkReady();
};

} // namespace UE::Xmpp::Private
