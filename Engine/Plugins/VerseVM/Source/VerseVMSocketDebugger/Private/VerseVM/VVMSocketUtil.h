// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VVMSocket.h"

#include "Dom/JsonValue.h"

namespace Verse::SocketDebugger
{
TOptional<uint32> RecvUint32BE(ISocket&);

bool SendUint32BE(ISocket&, uint32);

TUniquePtr<char[]> RecvCharArray(ISocket&, uint32);

TOptional<FString> RecvString(ISocket&);

// Callers must keep other sends from interleaving with this one.
bool SendString(ISocket&, const FString&);

// Unset if the connection failed or the message is too large to accept, after which nothing more can be read.  Null
// if the message isn't JSON.
TOptional<TSharedPtr<FJsonValue>> RecvJsonValue(ISocket&);

// Callers must keep other sends from interleaving with this one.
bool SendJsonObject(ISocket&, const TSharedRef<FJsonObject>&);
} // namespace Verse::SocketDebugger
