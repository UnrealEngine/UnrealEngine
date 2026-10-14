// Copyright Epic Games, Inc. All Rights Reserved.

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
