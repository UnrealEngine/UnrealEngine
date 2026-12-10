// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/RecursiveWordMutex.h"

/** Serializes DbgHelp calls in this process, since DbgHelp is single threaded. Held by the stack walker and by in-process minidump writes. */
extern UE::FRecursiveWordMutex GDbgHelpLock;
