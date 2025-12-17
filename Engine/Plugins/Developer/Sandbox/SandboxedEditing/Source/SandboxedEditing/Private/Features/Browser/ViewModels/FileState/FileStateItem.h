// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Types/SandboxFileChange.h"

namespace UE::SandboxedEditing
{
/** Represents an item displayed in IFileStateViewModel. */
struct FFileStateItem
{
	/** Path to the non-sandboxed file. */
	FString NonSandboxFile;
	
	/** The operation performed on the file. */
	FileSandboxCore::ESandboxFileChange Action;

	explicit FFileStateItem(FString InNonSandboxFile, FileSandboxCore::ESandboxFileChange InAction)
		: NonSandboxFile(MoveTemp(InNonSandboxFile))
		, Action(InAction)
	{}
};
}
