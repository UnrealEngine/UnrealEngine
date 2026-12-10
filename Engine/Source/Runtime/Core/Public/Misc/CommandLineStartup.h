// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#define UE_API CORE_API

// What a process does to its command line at startup, in the order it does it.
namespace UE::CommandLine
{

// Appends the UE-CmdLineArgs environment variable to the command line of the process. Only in builds with editor only
// data that are not shipping builds.
UE_API void AppendEnvironment();

// Replaces the aliases of the project's CommandLineAliases ini and the -CmdLineFile= arguments in the command line of
// the process with what they stand for, until none are left. Reads the project directory, so the project is set first.
// Does nothing in shipping builds.
UE_API void ExpandAliasesAndFiles();

// Finds the project in a command line: -project=, or a first token that is a project file or a game name.
UE_API bool ParseProject(const TCHAR* CommandLine, FString& OutProjectFilePath, FString& OutProjectName);

// Splits a command line into its tokens. A quoted token keeps its quotes when bRetainQuotes is set, so the tokens can
// be joined into a command line again.
UE_API TArray<FString> Tokenize(const TCHAR* CommandLine, bool bRetainQuotes);

} // namespace UE::CommandLine

#undef UE_API
