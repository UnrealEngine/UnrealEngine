// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PlatformFileManager.h"
#include "Misc/NotNull.h"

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

	/** @return The platform file to use. */
	IPlatformFile& GetPlatformFile() const { return OverridePlatformFile ? *OverridePlatformFile : FPlatformFileManager::Get().GetPlatformFile(); }
};
}
