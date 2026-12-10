// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

#include "DerivedDataCacheKey.h"
#include "DerivedDataCachePolicy.h"

// This mechanism detects when the engine was built with local edits to code which can potentially 
// affect cached shader data. When enabled, shader cache (DDC) traffic is redirected into machine-local 
// sandboxed buckets and restricted to local cache stores only, so data can never reach shared caches.
// This is a safety mechanism to prevent pollution of shared caches when a dev is iterating on shader
// code (since manual version bumps are required to manipulate DDC keys which is error-prone).
//
// Modules containing such code opt into the "ShaderCacheCode" group via one or more
// [FileSetWatch("ShaderCacheCode", ...)] attributes in their *.Build.cs.
// All related functions are no-ops if no such code changes are detected.
namespace UE::Shaders::Internal
{

/** FileSetWatch group that shader-output-affecting modules register in their *.Build.cs. */
inline constexpr const TCHAR* ShaderCacheCodeGroup = TEXT("ShaderCacheCode");

/** Whether shader cache sandboxing is active in this build. Fixed for the process lifetime. */
RENDERCORE_API bool IsCacheSandboxingActive();

/** Sanitized local machine name used as the bucket suffix. Empty when sandboxing is inactive. */
RENDERCORE_API FAnsiStringView GetCacheBucketSuffix();

/**
 * Restricts a cache policy to local stores (drops the remote query/store bits) when sandboxing is
 * active, so the put or get never reaches shared or remote backends. Returns Policy unchanged otherwise.
 */
RENDERCORE_API UE::DerivedData::ECachePolicy ApplyCachePolicy(UE::DerivedData::ECachePolicy Policy);

/**
 * Builds the cache bucket for shader data: BaseName when clean, or BaseName with the sanitized
 * machine-name suffix appended when sandboxing is active. The suffix is truncated as needed to keep the
 * name within FCacheBucket's length limit.
 */
RENDERCORE_API UE::DerivedData::FCacheBucket MakeCacheBucket(FUtf8StringView BaseName, FStringView DisplayName = FStringView());

} // namespace UE::Shaders::Internal

#endif // WITH_EDITOR
