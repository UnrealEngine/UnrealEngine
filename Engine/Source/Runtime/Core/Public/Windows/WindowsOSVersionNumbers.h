// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"

/**
 * Numeric Windows version components. The version, build, and product type come from the OS version API.
 * The update build revision and display version have no API, so they are read from the registry.
 */
struct FWindowsOSVersionNumbers
{
	/** Major version. Windows 10 and Windows 11 both report 10 and are told apart by BuildNumber */
	uint32 MajorVersion = 0;

	uint32 MinorVersion = 0;

	/** Feature-update build, e.g. 22631. The discriminator for Windows 11 (>= 22000) and Server 2022 (>= 20348) */
	uint32 BuildNumber = 0;

	/** The fourth number winver shows (the monthly patch level). 0 when the registry value is absent */
	uint32 UpdateBuildRevision = 0;

	/** OSVERSIONINFOEX::wProductType, used to distinguish a client OS from a server OS */
	uint8 ProductType = 0;

	/** Registry DisplayVersion, e.g. "22H2". Empty on releases older than the 20H1 scheme, which use ReleaseId */
	FString DisplayVersion;

	/** Registry ReleaseId, e.g. "1909". Empty once DisplayVersion is present */
	FString ReleaseId;

	/** OSVERSIONINFOEX::szCSDVersion, the service pack string. Empty on modern Windows */
	FString ServicePack;
};
