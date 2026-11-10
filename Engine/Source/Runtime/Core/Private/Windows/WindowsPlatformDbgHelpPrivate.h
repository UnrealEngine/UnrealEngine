// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/RecursiveWordMutex.h"

/** Serializes DbgHelp calls in this process, since DbgHelp is single threaded. Held by the stack walker and by in-process minidump writes. */
extern UE::FRecursiveWordMutex GDbgHelpLock;
