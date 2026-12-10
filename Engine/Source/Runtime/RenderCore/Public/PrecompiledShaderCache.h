// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "RHIShaderPlatform.h"
#include "Templates/Function.h"

/**
 * Precompiled shader caches delivered per shader library: driver caches the RHI hands to the driver when it creates
 * objects from the library's shaders.
 *
 * A provider (typically the project's cache downloader) answers "is there a cache for this library, and where is it
 * on disk".
 * The RHI asks when a shader library opens and turns the file into its own driver object; the provider never opens
 * the file. Blob in, path out, so the same provider can serve every RHI that supports such caches.
 */

/** Identifies the cache of one shader library. */
struct FPrecompiledShaderCacheKey
{
	/** Shader library name as opened at runtime (e.g. MyGame_Chunk30). */
	FString LibraryName;

	/** Shader platform of the library. */
	EShaderPlatform Platform = SP_NumPlatforms;
};

enum class EPrecompiledShaderCacheStatus : uint8
{
	/** The cache is installed at Path. */
	Ready,
	/** No cache is published for this library: its shaders use the default cache. */
	NotPublished,
	/** A cache exists but none matches this device, platform or content. */
	Incompatible,
	/** Caches are disabled (config, kill switch, unsupported device). */
	Disabled,
	/** Download or install failed. */
	Failed,
};

RENDERCORE_API const TCHAR* LexToString(EPrecompiledShaderCacheStatus Status);

struct FPrecompiledShaderCacheResult
{
	EPrecompiledShaderCacheStatus Status = EPrecompiledShaderCacheStatus::Failed;

	/** Absolute path of the installed cache when Status is Ready. Stays valid (not deleted or replaced) until the
	 *  process exits. */
	FString Path;

	/** Identity of the installed cache when Status is Ready (e.g. a content hash), for logs and stats. */
	FString ArtifactId;
};

using FOnPrecompiledShaderCacheResult = TUniqueFunction<void(const FPrecompiledShaderCacheResult& Result)>;

class IPrecompiledShaderCacheProvider
{
public:
	virtual ~IPrecompiledShaderCacheProvider() = default;

	/**
	 * Requests the cache of a library. Callable from any thread and never blocks (no file, network or driver work).
	 * OnResult is called once with a terminal result, before this function returns (cache already installed) or
	 * later on any thread, unless the provider shuts down first: it is then destroyed without a call. RHIs ignore
	 * results that arrive after their shutdown.
	 */
	virtual void RequestPrecompiledShaderCache(const FPrecompiledShaderCacheKey& Key, FOnPrecompiledShaderCacheResult&& OnResult) = 0;

	/**
	 * The RHI creates an object from one of the library's shaders while it has no cache open for the library: no
	 * answer yet, or none usable. A provider can hold back the download of a cache until its library is used. Called
	 * at most once per key, from any thread; must not block.
	 */
	virtual void OnPrecompiledShaderCacheUsed(const FPrecompiledShaderCacheKey& Key) {}

	/**
	 * The RHI could not open the cache it was given as Ready (missing, or rejected by the driver), so the library
	 * uses the default cache this session. The provider should not serve that cache again; its file must still stay
	 * in place until the process exits. Called at most once per key, from any thread; must not block.
	 */
	virtual void OnPrecompiledShaderCacheRejected(const FPrecompiledShaderCacheKey& Key, const FString& ArtifactId) {}
};

namespace UE::PrecompiledShaderCache
{
	/**
	 * Sets the provider, null to clear it. The provider must stay valid until the RHI shut down (RHIExit): a library
	 * that opens until then can still call it. Set it before the RHI is created so that every library sees it.
	 */
	RENDERCORE_API void SetProvider(IPrecompiledShaderCacheProvider* InProvider);

	/** Returns the provider, null when there is none. Thread safe. */
	RENDERCORE_API IPrecompiledShaderCacheProvider* GetProvider();
}
