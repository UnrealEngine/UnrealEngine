// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

namespace UE::ShaderAudit
{
	/**
	 * Downloads the SHKs, shader bytecode and asset info of one Zen build into the local cache, under
	 * <branch>-CL-<changelist>/<TargetType>/Metadata. Tries the staged builds first, then the packaged builds of the same CL.
	 * Files already cached with the manifest size are not downloaded again.
	 * BuildGroup is e.g. ++Project+Release-1.0-CL-12345. TargetType is a cook platform up to its first '_', e.g. XSXClient.
	 * Game thread only. OnDone runs exactly once on the game thread, from a ticker and never inside this call, with the cached
	 * SHK paths of each shader format, exactly the SHKs the build's manifest lists, or with an error.
	 * Load those paths as they are: other files in the cache folder may come from another build.
	 */
	SHADERAUDITCORE_API void DownloadZenBuild(
		const FString& BuildGroup,
		const FString& TargetType,
		TUniqueFunction<void(bool bSucceeded, TArray<TArray<FString>>&& SHKPathsPerFormat, FString&& Error)>&& OnDone);
}
