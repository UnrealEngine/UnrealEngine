// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"

/** Describes the Wine runtime running this process and the host operating system underneath it. */
struct FWineHostInfo
{
	/** Version reported by Wine, e.g. "9.0". Proton builds report the version of the Wine they're based on. */
	FString WineVersion;

	/** Release of the Proton build running this process, e.g. "proton-9.0-4" or "GE-Proton10-12". Empty when it can't be determined, including when Wine isn't a Proton build. */
	FString ProtonVersion;

	/** Host kernel name reported by Wine, e.g. "Linux" or "Darwin" */
	FString KernelName;

	/** Host kernel release reported by Wine, e.g. "6.17.2-arch1-1" */
	FString KernelRelease;

	/**
	 * Fields of the host's os-release(5). Each is empty when the host doesn't set it, when no host os-release
	 * could be read, or when Wine runs in a recognized container that doesn't expose the host's os-release.
	 * Inside a container that isn't recognized, they may describe that container instead of the host.
	 */
	FString DistroId;
	FString DistroIdLike;
	FString DistroVersionId;
	FString DistroBuildId;
	FString DistroVariantId;
	FString DistroPrettyName;
};
