// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

namespace UE::ShaderAudit
{
	/**
	 * Downloads the SHKs, shader bytecode and asset info of one Zen build into the local cache, under
	 * <branch>-CL-<changelist>/<TargetType>/Metadata. Tries the staged builds first, then the packaged builds of the same CL.
	 * Files already cached with the manifest size are not downloaded again. Only manifest files ending with one of Extensions are
	 * downloaded, e.g. {TEXT(".shk"), TEXT(".assetinfo.json")}. OnDone's SHK paths assume ".shk" is in the list.
	 * BuildGroup is e.g. ++Project+Release-1.0-CL-12345. TargetType is a cook platform up to its first '_', e.g. WindowsClient.
	 * Game thread only. OnDone runs exactly once on the game thread, from a ticker and never inside this call, with the cached
	 * SHK paths of each shader format, exactly the SHKs the build's manifest lists, or with an error.
	 * Load those paths as they are: other files in the cache folder may come from another build.
	 */
	SHADERAUDITCORE_API void DownloadZenBuild(
		const FString& BuildGroup,
		const FString& TargetType,
		TConstArrayView<FStringView> Extensions,
		TUniqueFunction<void(bool bSucceeded, TArray<TArray<FString>>&& SHKPathsPerFormat, FString&& Error)>&& OnDone);
}
