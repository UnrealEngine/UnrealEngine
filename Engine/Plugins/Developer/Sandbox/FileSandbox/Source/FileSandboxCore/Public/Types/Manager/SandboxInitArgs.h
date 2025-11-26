// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PlatformFileManager.h"
#include "Types/SandboxInitFlags.h"

namespace UE::FileSandboxCore
{
/** Arguments for creating a sandbox. */
struct FSandboxInitArgs
{
	/**
	 * System for saving out the sandboxed files.
	 * In theory, you could use this to save out the sandboxed files outside of the filesystem, e.g. to the cloud.
	 */
	IPlatformFile* OverridePlatformFile = nullptr;
	
	/** Additional feature flags for the sandbox. */
	ESandboxInitFlags Flags = ESandboxInitFlags::Default;

	/** @return The platform file to use. */
	IPlatformFile& GetPlatformFile() const { return OverridePlatformFile ? *OverridePlatformFile : FPlatformFileManager::Get().GetPlatformFile(); }
};
}
