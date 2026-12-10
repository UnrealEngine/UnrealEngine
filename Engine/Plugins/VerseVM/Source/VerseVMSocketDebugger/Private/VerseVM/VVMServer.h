// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SocketSubsystem.h"
#include "Sockets.h"

namespace Verse::SocketDebugger::Server
{
TSharedRef<FInternetAddr> GetLocalAddress(ISocketSubsystem&, int32 Port);

TSharedPtr<FInternetAddr> GetAddress(ISocketSubsystem&, const FString& Host, int32 Port);

FUniqueSocket Listen(ISocketSubsystem&, const FInternetAddr&);

FUniqueSocket Accept(ISocketSubsystem&, ::FSocket&);

FUniqueSocket Accept(::FSocket&);
} // namespace Verse::SocketDebugger::Server
