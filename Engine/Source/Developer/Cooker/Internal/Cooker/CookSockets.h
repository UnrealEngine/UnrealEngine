// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "HAL/Platform.h"
#include "IPAddress.h"
#include "Templates/SharedPointer.h"

#define UE_API COOKER_API

class FSocket;

namespace UE::Cook::Sockets
{

inline constexpr int32 COOKCOORDINATOR_DEFAULT_REQUEST_CONNECTION_PORT = 41897;

/** Destruct Socket as gracefully as possible. Sets Socket to nullptr. Early exits if Socket is already null. */
UE_API void CloseSocket(FSocket*& Socket);

/**
 * Create a socket to listen for incoming connections on the given port.
 * 
 * @param InOutPort: On input, the desired listening port.
 *     On output, the selected port if desired listening port was 0, otherwise unchanged.
 * @param OutAddr: The address being listened to at the OS socket level, e.g. 127.0.0.1:<port>.
 * @param OutConnectAuthority: The URI authority other processes should connect to, e.g. 192.168.1.10:<port>.
 * @param SocketDebugName: String used in logs sent for the socket.
 * @param OutErrorReason: Reason why creation failed if return value is nullptr.
 * 
 * @return Valid socket or nullptr on failure.
 */
UE_API FSocket* CreateListenSocket(int32& InOutPort, TSharedPtr<FInternetAddr>& OutAddr, FString& OutConnectAuthority,
	const TCHAR* SocketDebugName, FString& OutErrorReason);

/** Create a socket to create to a Host using an InternetAddr created from e.g. OutConnectURI from CreateListenSocket. */
UE_API FSocket* ConnectToHost(FInternetAddr& Host, const TCHAR* SocketDebugName);

/** Convert "<addr>:<port>"" into InternetAddr, e.g. "192.168.1.10:48000" or "2001:0db8:85a3:0000:0000:8a2e:0370:7334:48000" */
UE_API TSharedPtr<FInternetAddr> GetAddressFromStringWithPort(FStringView Text);

}

#undef UE_API
