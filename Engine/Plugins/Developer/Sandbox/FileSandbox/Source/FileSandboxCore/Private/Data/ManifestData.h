// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AbsoluteFilePathArray.h"
#include "ManifestData.generated.h"

/** Internal bookkeeping data for the sandbox logic. */
USTRUCT()
struct FFileSandboxCore_ManifestData
{
	GENERATED_BODY()
	
	/** Absolute non-sandbox paths to files deleted in sandbox. */
	UPROPERTY()
	FFileSandboxCore_AbsoluteFilePathArray DeletedFiles;

	/** Absolute non-sandbox paths to files modified in sandbox. */
	UPROPERTY()
	FFileSandboxCore_AbsoluteFilePathArray ModifiedFiles;

	/** Absolute non-sandbox paths to files added in sandbox. */
	UPROPERTY()
	FFileSandboxCore_AbsoluteFilePathArray AddedFiles;

	void Empty()
	{
		DeletedFiles.Empty();
		ModifiedFiles.Empty();
		AddedFiles.Empty();
	}
};