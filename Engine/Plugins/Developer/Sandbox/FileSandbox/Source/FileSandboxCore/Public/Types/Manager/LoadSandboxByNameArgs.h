// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SandboxInitArgs.h"
#include "Utils/SandboxDirectoryUtils.h"

namespace UE::FileSandboxCore
{
/** Args for loading a pre-existing sandbox. */
struct FLoadSandboxByNameArgs
{
	/** The name of the sandbox you want to load. */
	FString Name;

	/** The directory in which to search for the sandbox. */
	FString BaseDirectory = GetBaseSandboxDirectory();
	
	/** Base arguments for instantiating the sandbox environment. */
	FSandboxInitArgs BaseArgs;

	explicit FLoadSandboxByNameArgs(FString InName) : Name(MoveTemp(InName))
	{
		check(!Name.IsEmpty());
	}
};
}
