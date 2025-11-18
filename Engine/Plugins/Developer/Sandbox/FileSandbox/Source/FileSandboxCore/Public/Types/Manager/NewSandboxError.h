// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::FileSandboxCore
{
enum class ENewSandboxErrorReason : uint8
{
	/** The specified directory cannot be used as root directory. */
	UnsuitablePath,

	/** Some generic IO error occured (e.g. could not write manifest file, etc.) */
	IOError,

	/** Dummy error code for initializing to a deterministic value. */
	Unspecified
};

/** Explains why a new sandbox could not be created. */ 
struct FNewSandboxError
{
	ENewSandboxErrorReason Reason = ENewSandboxErrorReason::Unspecified;
};
}