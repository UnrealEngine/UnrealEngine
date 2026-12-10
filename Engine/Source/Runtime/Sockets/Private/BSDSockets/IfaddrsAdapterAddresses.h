// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BSDSockets/IPAddressBSD.h"
#include "BSDSockets/SocketSubsystemBSD.h"
#include "SocketSubsystem.h"

#if PLATFORM_UNIX || PLATFORM_MAC

#include <ifaddrs.h>
#include <net/if.h>

/**
 * Appends the up, non-loopback adapter addresses that getifaddrs lists, IPv6 ones while IPv6 is enabled, with their interface index as the
 * scope id. Implements GetLocalAdapterAddresses on Unix and Mac.
 */
inline bool GetIfaddrsAdapterAddresses(FSocketSubsystemBSD* SocketSubsystem, TArray<TSharedPtr<FInternetAddr>>& OutAddresses)
{
	ifaddrs* Interfaces = nullptr;
	const int InterfaceQueryRet = getifaddrs(&Interfaces);
	UE_LOGF(LogSockets, Verbose, "Querying net interfaces returned: %d", InterfaceQueryRet);
	if (InterfaceQueryRet != 0)
	{
		UE_LOGF(LogSockets, Warning, "getifaddrs returned result %d", InterfaceQueryRet);
		return false;
	}
	const bool bWantIPv6 = ISocketSubsystem::IsIPv6Enabled();
	for (const ifaddrs* Travel = Interfaces; Travel != nullptr; Travel = Travel->ifa_next)
	{
		if (Travel->ifa_addr == nullptr)
		{
			continue;
		}
		const uint16 AddrFamily = Travel->ifa_addr->sa_family;
		if ((Travel->ifa_flags & IFF_UP) != 0 && (Travel->ifa_flags & IFF_LOOPBACK) == 0 &&
			(AddrFamily == AF_INET || (AddrFamily == AF_INET6 && bWantIPv6)))
		{
			TSharedRef<FInternetAddrBSD> NewAddress = MakeShared<FInternetAddrBSD>(SocketSubsystem);
			NewAddress->SetIp(*((const sockaddr_storage*)Travel->ifa_addr));
			const uint32 AddressInterface = if_nametoindex(Travel->ifa_name);
			NewAddress->SetScopeId(AddressInterface);
			OutAddresses.Add(NewAddress);
			UE_LOGF(LogSockets, Verbose, "Added address %ls on interface %u", *(NewAddress->ToString(false)), AddressInterface);
		}
	}
	freeifaddrs(Interfaces);
	return OutAddresses.Num() > 0;
}

#endif // PLATFORM_UNIX || PLATFORM_MAC
