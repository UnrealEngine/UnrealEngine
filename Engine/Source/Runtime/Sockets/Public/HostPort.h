// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

namespace UE::Net
{
	/** A host name or address with a port, as written "host:7777" or "[2001:db8::1]:7777". */
	struct FHostPort
	{
		FString Host;
		// int32 like FURL::Port and FInternetAddr::SetPort, which owns the range: a platform's address may pack more than a port into it.
		int32 Port = 0;

		/** "host:port", with an IPv6 literal bracketed; ParseHostPort reads it back. */
		[[nodiscard]] SOCKETS_API FString ToString() const;
	};

	/** Entries of a host list beyond this are dropped: each one is a socket and a probe for whoever connects. */
	inline constexpr int32 MaxHostListEntries = 16;

	/**
	 * Splits "host", "host:port", "[v6]:port" or ":port" into host and port. A bracketed IPv6 literal may carry a zone identifier
	 * ("[fe80::1%eth0]:7777", RFC 4007), kept in the host; an unbracketed one has several colons and no port. The port is DefaultPort when the
	 * text has none, or has one that is not digits fitting an int32. The host is empty for a port alone. Unset for empty text,
	 * for an opening bracket without its close, and for anything but a port after a bracketed host.
	 */
	[[nodiscard]] SOCKETS_API TOptional<FHostPort> ParseHostPort(FStringView Text, int32 DefaultPort);

	/** A comma-separated list of what ParseHostPort takes, trimmed, empty entries skipped, at most MaxHostListEntries. */
	[[nodiscard]] SOCKETS_API TArray<FHostPort> ParseHostList(FStringView Text, int32 DefaultPort);
}
