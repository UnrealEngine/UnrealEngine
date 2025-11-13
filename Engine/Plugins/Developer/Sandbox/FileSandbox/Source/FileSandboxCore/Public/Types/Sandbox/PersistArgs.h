// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

class FString;

namespace UE::FileSandboxCore
{
/** Input arguments for persisting a sandbox. */
struct FPersistArgs
{
	/** List of files names from the original filesystem, e.g. "D:/MyProject/Content/Levels/MyLevel.umap" */
	TConstArrayView<FString> Files;
	
	/** Whether to force the file writable when no source control provider is active. */
	bool bShouldMakeWritableIfNoSourceControl = false;
};
}
