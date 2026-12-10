// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "XmppNetworkConnectivity.h"

#if !XMPP_WITH_PLATFORM_NETWORK_CONNECTIVITY

namespace UE::Xmpp::Private
{

void FXmppNetworkConnectivity::Init()
{
}

void FXmppNetworkConnectivity::Shutdown()
{
}

bool FXmppNetworkConnectivity::IsNetworkReady()
{
	return true;
}

} // namespace UE::Xmpp::Private

#endif // !XMPP_WITH_PLATFORM_NETWORK_CONNECTIVITY
