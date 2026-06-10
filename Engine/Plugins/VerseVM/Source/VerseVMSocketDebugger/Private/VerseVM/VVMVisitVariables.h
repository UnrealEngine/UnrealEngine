// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMClient.h"

#include "Dom/JsonValue.h"

#include "VerseVM/VVMCell.h"

namespace Verse::SocketDebugger
{
TArray<TSharedPtr<FJsonValue>> VisitVariables(FClient&, FRunningContext, VCell&);
TArray<TSharedPtr<FJsonValue>> VisitVariables(FClient&, FRunningContext, UObject*);
} // namespace Verse::SocketDebugger

#endif
