// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ShaderLibraryInstance.h: 
=============================================================================*/

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "RHIFwd.h"
#include "RHIShaderPlatform.h"
#include "Serialization/Archive.h"
#include "Shader.h"
#include "ShaderLibrary/ShaderMapResourceSharedCode.h"

#include <atomic>

namespace UE::ShaderLibrary::Private
{
	/** Close side of GShaderWorkGate, called by FShaderLibraryInstance::ReleaseOrMoveShaderMapResources. Game thread only, never nested, in this order.
	 *  BeginShaderWorkMove refuses Optional work; WaitShaderWorkDrained waits for admitted work to finish, then sets Moving; EndShaderWorkMove clears both. */
	void BeginShaderWorkMove();
	void WaitShaderWorkDrained();
	void EndShaderWorkMove();
	bool ShouldGateShaderWorkClose();
	bool IsShaderWorkMoving();

	/** Counts a legacy archive preload task in GShaderWorkGate, so WaitShaderWorkDrained waits for it. Release exactly once, after the task's last archive access. */
	void AddShaderWorkPreloadTask();
	void ReleaseShaderWorkPreloadTask();
}

class FShaderLibraryInstance
{
public:
	/** Outcome of a preload request. At most one of the two members is set. */
	struct FPreloadShaderResult
	{
		/** Set when this instance already had the RHI shader. Holding it keeps ReleaseShader from dropping the
		    cached entry, so creating the shader afterwards cannot fall back to a blocking read. */
		TRefCountPtr<FRHIShader> ExistingShader;
		/** True when the backend accepted the request, so the caller owes it a matching ReleasePreloadedShader. */
		bool bAcquiredPreloadReference = false;
	};

	class FUseGuard
	{
	public:
		FUseGuard() = default;
		~FUseGuard();
		FUseGuard(FUseGuard&& Other);
		FUseGuard& operator=(FUseGuard&& Other);
		FUseGuard(const FUseGuard&) = delete;
		FUseGuard& operator=(const FUseGuard&) = delete;

		FShaderLibraryInstance* Get() const { return Instance; }
		FShaderLibraryInstance* operator->() const { return Instance; }
		explicit operator bool() const { return Instance != nullptr; }

	private:
		friend class FShaderLibraryInstance;
		explicit FUseGuard(FShaderLibraryInstance* InInstance) : Instance(InInstance) {}
		FShaderLibraryInstance* Instance = nullptr;
	};

	static FShaderLibraryInstance* Create(EShaderPlatform InShaderPlatform, const FString& ShaderCodeDir, FString const& InLibraryName, int32 InChunkId, bool bInRequireResolvedShaderMaps = false);

	~FShaderLibraryInstance();

	/** Moves still-referenced shadermap resources to another library instance or releases them. Game thread only. Safe to call more than once. */
	void ReleaseOrMoveShaderMapResources();

	FORCEINLINE EShaderPlatform GetPlatform() const { return Library->GetPlatform(); }
	FORCEINLINE const int32 GetNumResources() const { return Resources.Num(); }
	FORCEINLINE const int32 GetNumShaders() const { return Library->GetNumShaders(); }

	uint32 GetSizeBytes();

	uint32 GetShaderMapsSizeBytes();

	int32 GetNumShadersForShaderMap(int32 ShaderMapIndex) const;

	bool PreloadShader(int32 ShaderIndex, FArchive* Ar);

	FPreloadShaderResult PreloadShader(int32 ShaderIndex, FGraphEventArray& OutCompletionEvents);

	void ReleasePreloadedShader(int32 ShaderIndex);

	TRefCountPtr<FShaderMapResource_SharedCode> GetResource(int32 ShaderMapIndex);

	/** Whether this instance owns a resource for the shadermap. Takes no reference, so it can't trigger a release. */
	bool HasResource(int32 ShaderMapIndex);

	TRefCountPtr<FShaderMapResource_SharedCode> AddResource(int32 ShaderMapIndex, FArchive* Ar);

	/** Tries to insert the specified shadermap resource into this library instance. */
	bool TryInsertResource(FShaderMapResource_SharedCode* Resource);

	/**
	 * Unregisters the resource and answers whether the caller may proceed with releasing it: false when a
	 * concurrent lookup resurrected it or a racing release was already approved, true otherwise (including
	 * for resources this library no longer tracks - suppressing their release would leak them).
	 */
	bool TryRemoveResource(FShaderMapResource_SharedCode* Resource, bool bForceRemoval = false);

	TRefCountPtr<FRHIShader> GetOrCreateShader(int32 ShaderIndex, bool bRequired = true);

	void ReleaseShader(int32 ShaderIndex);

	/** Checks the shaders that ReleaseShader left cached for another user in the next shader bucket, and drops the ones only this instance still references. Returns how many were dropped. */
	int32 ReleaseUnreferencedShaders();

	/** Whether any instance has shaders for ReleaseUnreferencedShaders to check, so idle frames can skip every instance. */
	static bool HasAnyShaderReleaseCandidates();

	/** Number of ReleaseUnreferencedShaders calls that check every candidate once. */
	static int32 GetNumShaderBuckets()
	{
		return NumShaderLocks;
	}

	void ResolvePackageShaderMap(int32 ShaderMapIndex, FCoreDelegates::FIoChunkIdResolvedFunc IoChunkIdResolvedFunc) const;

	TRefCountPtr<FShaderMapResource_SharedCode> PreloadPackageShaderMap(int32 ShaderMapIndex, FCoreDelegates::FAttachShaderReadRequestFunc AttachShaderReadRequestFunc);

	bool HasContentFrom(const FString& ShaderCodeDir, FString const& InLibraryName) const;

	/** Returns chunk id for this instance, if it is a part of a chunked named library. INDEX_NONE is returned for a monolithic lib. */
	int32 GetChunkId() const { return ChunkId; }

	/** Returns whether the specified shadermap in this library instance is considered resolved. Always true for shader libraries that represent non-IAD containers. */
	bool IsShaderMapResourceResolved(int32 ShaderMapIndex, bool bLogUnresolved = true) const;
	/** Whether shadermaps must be resolved before their resources load, i.e. the library comes from a container whose chunks can be missing. */
	bool RequiresResolvedShaderMaps() const { return bRequireResolvedShaderMaps; }
	bool TryAcquireShaderMapChunkPins(int32 ShaderMapIndex, FIoChunkPinsHandle& OutPins) const;

	/** Returns true if any FShaderMapResource owned by this instance has at least one FRHIShader created. */
	bool HasAnyShaderRHICreated() const;
	bool CanTeardown() const;
	int32 GetNumActiveUses() const { return ActiveUses.load(std::memory_order_relaxed); }

	/** Call only under the owning library's ComponentsMutex, so teardown cannot race the acquire. */
	FUseGuard AcquireUse();

public:
	FRHIShaderLibraryRef Library;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FShaderPreloadOwnershipTest;
#endif

	void ReleaseUse();

	static const int32 NumShaderLocks = 32;

	FShaderLibraryInstance();

	static bool OnExternalReadCallback(const FGraphEventArray& Events, double RemainingTime);

	/** Number of shaders can be pretty large (several hundred thousands). Do not allocate memory for them upfront, but instead store them in a map.
		There's number of maps to reduce the lock contention. */
	TMap<int32, TRefCountPtr<FRHIShader>> RHIShaders[NumShaderLocks];

	/** Cached shaders that ReleaseShader found still referenced by another user, such as a pipeline state. Guarded by ShaderLocks. */
	TSet<int32> ShaderReleaseCandidates[NumShaderLocks];

	/** Total entries in ShaderReleaseCandidates, so instances without candidates skip the bucket lock. */
	std::atomic<int32> NumShaderReleaseCandidates{ 0 };

	/** Updates this instance's candidate count and the total across instances. */
	void AddShaderReleaseCandidates(int32 Delta);

	/** Bucket the next ReleaseUnreferencedShaders call checks. */
	int32 NextUnreferencedShaderBucket = 0;

	TArray<FShaderMapResource_SharedCode*> Resources;

	/** Locks that guard access to particular shader buckets. */
	FRWLock ShaderLocks[NumShaderLocks];
	FRWLock ResourceLock;

	std::atomic_int32_t ActiveUses = 0;

	/** Folder the library was created from (doesn't matter for IoStore-based libraries) */
	FString ShaderCodeDirectory;

	/** Chunk ID of this library, if any (INDEX_NONE if it is monolithic) */
	int32 ChunkId = INDEX_NONE;

	/** Specifies whether shadermaps must be fully resolved and ready to use when loading shadermap resources.
	    By default, resources can be loaded even when their shadermaps have not be resolved yet. */
	bool bRequireResolvedShaderMaps = false;
};
