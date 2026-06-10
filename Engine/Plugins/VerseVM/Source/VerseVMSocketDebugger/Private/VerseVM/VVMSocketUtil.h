// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Dom/JsonValue.h"

#include "Sockets.h"

namespace Verse::SocketDebugger
{
TOptional<uint32> RecvUint32BE(FSocket&);

bool SendUint32BE(FSocket&, uint32);

TUniquePtr<char[]> RecvCharArray(FSocket&, uint32);

TOptional<FString> RecvString(FSocket&);

TOptional<FString> RecvBoundedString(FSocket&, uint32);

bool SendString(FCriticalSection*, FSocket&, const FString&);

TSharedPtr<FJsonValue> RecvJsonValue(FSocket&);

bool SendJsonObject(FCriticalSection*, FSocket&, const TSharedRef<FJsonObject>&);
} // namespace Verse::SocketDebugger

#endif
