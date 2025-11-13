// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::FileSandboxCore
{
enum class ELoadSandboxLoadErrorReason : uint8
{
	/** The directory does not contain any sandbox */
	InvalidDirectory,
	/** The name does not map to any directory. */
	InvalidName,
	
	/** Some generic IO error occured (e.g. could not write manifest file, etc.) */
	IOError,

	/** Dummy error code for initializing to a deterministic value. */
	Unspecified
};

/** Explains why a new sandbox could not be loaded. */ 
struct FLoadSandboxError
{
	ELoadSandboxLoadErrorReason Reason = ELoadSandboxLoadErrorReason::Unspecified;
};
}