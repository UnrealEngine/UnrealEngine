// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VVMSocket.h"

#include "Dom/JsonValue.h"

namespace Verse::SocketDebugger
{
TOptional<uint32> RecvUint32BE(ISocket&);

bool SendUint32BE(ISocket&, uint32);

TUniquePtr<char[]> RecvCharArray(ISocket&, uint32);

// Callers must keep other sends from interleaving with this one.
bool SendString(ISocket&, const FString&);

// Unset if the connection failed or the message is too large to accept, after which nothing more can be read.  Null
// if the message isn't JSON.
TOptional<TSharedPtr<FJsonValue>> RecvJsonValue(ISocket&);

// Callers must keep other sends from interleaving with this one.
bool SendJsonObject(ISocket&, const TSharedRef<FJsonObject>&);
} // namespace Verse::SocketDebugger
