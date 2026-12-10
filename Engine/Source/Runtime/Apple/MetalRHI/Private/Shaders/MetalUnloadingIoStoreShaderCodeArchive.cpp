// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalUnloadingIoStoreShaderCodeArchive.cpp: Idle time release of the per-shader Metal objects of a shader library.
=============================================================================*/

#include "Shaders/MetalUnloadingIoStoreShaderCodeArchive.h"
#include "MetalShaderTypes.h"
#include "Shaders/MetalCompiledShaderCache.h"
#include "Async/EventCount.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreDelegatesInternal.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderingThread.h"
#include "Tasks/Task.h"
#if !UE_BUILD_SHIPPING
#include "ProfilingDebugging/CsvProfiler.h"
#include "Stats/Stats.h"
#endif

#if !UE_BUILD_SHIPPING
CSV_DEFINE_CATEGORY(MetalShaderUnload, true);

DECLARE_CYCLE_STAT(TEXT("Shader unload pass"), STAT_MetalShaderUnloadPass, STATGROUP_MetalRHI);
DECLARE_CYCLE_STAT(TEXT("Shader library reload"), STAT_MetalShaderLibraryReload, STATGROUP_MetalRHI);
#endif

static int32 GMetalIdleShaderUnloadEnable = 0;
static FAutoConsoleVariableRef CVarMetalIdleShaderUnloadEnable(
	TEXT("rhi.Metal.IdleShaderUnload.Enable"),
	GMetalIdleShaderUnloadEnable,
	TEXT("Release the MTLLibrary & MTLFunctions of shaders that have gone unused and rebuild them on demand."),
	ECVF_ReadOnly);

// Both only read by the render thread tick, which is the thread the console manager applies their changes on.
static float GMetalIdleShaderUnloadIntervalSeconds = 30.0f;
static FAutoConsoleVariableRef CVarMetalIdleShaderUnloadIntervalSeconds(
	TEXT("rhi.Metal.IdleShaderUnload.IntervalSeconds"),
	GMetalIdleShaderUnloadIntervalSeconds,
	TEXT("Seconds between two unload passes."),
	ECVF_RenderThreadSafe);

static float GMetalIdleShaderUnloadMinUnusedSeconds = 30.0f;
static FAutoConsoleVariableRef CVarMetalIdleShaderUnloadMinUnusedSeconds(
	TEXT("rhi.Metal.IdleShaderUnload.MinUnusedSeconds"),
	GMetalIdleShaderUnloadMinUnusedSeconds,
	TEXT("Seconds a shader must have gone unused before it is unloaded."),
	ECVF_RenderThreadSafe);


//------------------------------------------------------------------------------

#pragma mark - Metal Shader Unloader


/** Set when the unloader is published at RHI creation, never cleared. */
static std::atomic<bool> GUnloaderActive{false};

// Relaxed: the flag only ever goes false -> true, and it does so on the game thread before the render thread is
// started and before any shader library is opened.
bool MetalShaderUnload::IsActive()
{
	return GUnloaderActive.load(std::memory_order_relaxed);
}

/**
 * The reloads in flight through an archive. Shared with every one of them rather than owned by the archive: a
 * detach returns as soon as the count hits zero and destroys the archive while the last reload is still in Notify().
 */
struct FMetalReloadsInFlight
{
	/** Relaxed: taken under the shader's lock the detach takes for writing before it reads the count. */
	void Add() { Count.fetch_add(1, std::memory_order_relaxed); }

	/** Releasing hand-off to the detach's acquire load; past it only the event is touched, kept alive by the caller. */
	void Release()
	{
		if (Count.fetch_sub(1, std::memory_order_release) == 1)
		{
			Event.Notify();
		}
	}

	std::atomic<int32> Count{0};

	/** Notified when the last reload in flight completes. */
	UE::FEventCount Event;
};

namespace
{
	/**
	 * A shader tracked by the unloader. Every field is only ever touched by the single unload pass in flight,
	 * under the registry read lock, or by a writer under the registry write lock - the two exclude each other.
	 */
	struct FRegisteredShader
	{
		/** Weak so that a shader the engine stopped using can still die; expired entries are pruned by the unload pass. */
		TWeakPtr<FMetalShaderObjects> Objects;

#if !UE_BUILD_SHIPPING
		/** What the last pass saw. A reload doesn't touch the registry, so the pass reconciles the counters from it. */
		bool bLoaded = true;
		uint32 CodeSize = 0;
#endif
	};

	/** The Metal objects of one unloaded shader, moved out so that a pass can destroy them outside the registry lock. */
	struct FReleasedShaderObjects
	{
		MTLLibraryPtr Library;
		TMap<uint64, MTLFunctionPtr> Functions;
	};

	/** Returns the Metal shader data for the frequencies the unloader handles, null for every other one. */
	FMetalShaderData* GetMetalShaderData(FRHIShader* Shader)
	{
		switch (Shader->GetFrequency())
		{
		case SF_Vertex:  return static_cast<FMetalVertexShader*>(Shader);
		case SF_Pixel:   return static_cast<FMetalPixelShader*>(Shader);
		case SF_Compute: return static_cast<FMetalComputeShader*>(Shader);
		default:         return nullptr;
		}
	}

	/** Drops every compiled shader cache entry a shader ever added. The caller holds the shader's lock. */
	void EvictCompiledShaderCacheEntries(const FMetalShaderObjects& Objects)
	{
		for (const FMetalCompiledShaderKey& Key : Objects.CompiledShaderCacheKeys)
		{
			GetMetalCompiledShaderCache().Remove(Key);
		}
	}

	/**
	 * Rebuilds the MTLLibrary of a shader from the code its creation was handed, null when that code isn't offline
	 * compiled. The header is parsed into throwaway objects: only the code's offset & size are wanted here, the
	 * shader's own bindings & resource table must not be touched.
	 */
	MTLLibraryPtr BuildLibraryFromShaderDesc(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc)
	{
		FShaderCodeReader ShaderCode(CreateShaderDesc.Code);
		FMemoryReaderView Ar(CreateShaderDesc.Code, true);
		Ar.SetLimitSize(ShaderCode.GetActualShaderCodeSize());

		uint8 OfflineCompiledFlag;
		Ar << OfflineCompiledFlag;
		if (OfflineCompiledFlag == 0)
		{
			return MTLLibraryPtr();
		}

		FMetalCodeHeader Header;
		FShaderResourceTable ShaderResourceTable;
		Header.Serialize(Ar, ShaderResourceTable);

		const int32 CodeOffset = Ar.Tell();
		const uint32 BufferSize = ShaderCode.GetActualShaderCodeSize() - CodeOffset;
		const ANSICHAR* SourceCode = (ANSICHAR*)CreateShaderDesc.Code.GetData() + CodeOffset;

		// The seed Init derived from the same archive, so that the rebuilt library is keyed exactly like the original.
		return MetalBuildShaderLibrary(Device, CreateShaderDesc, SourceCode, BufferSize, reinterpret_cast<uint64>(CreateShaderDesc.Library));
	}

	/**
	 * Tracks the shaders created by the unloading archives, releases the Metal objects of the ones that went
	 * unused and rebuilds them on demand.
	 *
	 * Threading: never more than one unload pass in flight, which is what serialises everything only a pass
	 * touches - ScanCursor, ReloadsAtLastPass and the fields of the entries it visits - so the registry write
	 * lock is all a writer needs to exclude it. NextPassTime is the other way around: only the tick touches it.
	 *
	 * Locking: the registry lock is always taken before a shader's Objects->Lock, never the other way around. A
	 * reload takes no registry lock at all, which is what lets it run while a pass is walking the registry.
	 */
	class FMetalShaderUnloader
	{
	public:
		/** The unloader. Created by FMetalUnloadingIoStoreShaderCodeArchive::Initialize(), before any shader can reach it. */
		static FMetalShaderUnloader& Get();

		static void TickRenderThread();

		/** Stops the unload passes and waits for the one in flight, before anything they use is torn down. */
		static void ShutdownAtExit();

		void Register(FRHIShader* Shader, FMetalUnloadingIoStoreShaderCodeArchive& Archive, int32 ShaderIndex);

		/** Stops the passes from unloading an archive's shaders and the registration of any further one. */
		void MarkArchiveClosed(FMetalUnloadingIoStoreShaderCodeArchive& Archive);

		/** Collects the shaders of an archive whose library a pass released, so that the archive can rebuild them. */
		void GatherUnloadedShaders(FMetalUnloadingIoStoreShaderCodeArchive& Archive, TArray<TSharedRef<FMetalShaderObjects>>& OutObjects);

		/** Drops an archive from the shaders it created and from the registry. */
		void UnregisterArchive(FMetalUnloadingIoStoreShaderCodeArchive& Archive);

		MTLLibraryPtr ReloadLibrary(FMetalDevice& Device, const TSharedRef<FMetalShaderObjects>& Objects);

	private:
		void Tick();
		bool LaunchUnloadPass(double Now, double MinUnusedSeconds);
		void RunUnloadPass(double Now, double MinUnusedSeconds);
		bool UnloadShader(FRegisteredShader& Entry, FMetalShaderObjects& Objects, double Now, double MinUnusedSeconds, TArray<FReleasedShaderObjects>& OutReleased);
		void PruneExpiredEntries();
		void Shutdown();

		/** Takes an entry that is about to be dropped from the registry out of the stats. */
		void RemoveEntryStats(const FRegisteredShader& Entry)
		{
#if !UE_BUILD_SHIPPING
			if (Entry.bLoaded)
			{
				NumLoaded.fetch_sub(1, std::memory_order_relaxed);
				LoadedCodeBytes.fetch_sub(Entry.CodeSize, std::memory_order_relaxed);
			}
			NumRegistered.fetch_sub(1, std::memory_order_relaxed);
#endif
		}

		/** Entries a pass visits per read lock hold, so that a writer never waits for more than one batch of them. */
		static constexpr int32 PassBatchSize = 64;

		FRWLock RegistryLock;
		TArray<FRegisteredShader> Entries;

		/** Round-robin cursor into Entries. Only ever advanced by the pass in flight, which read locks the registry. */
		int32 ScanCursor = 0;

		/** When the next pass is due. Only ever read & written by the render thread tick. */
		double NextPassTime = 0.0;

		/** Guards everything the launch of a pass decides on. Never taken with the registry lock held. */
		FCriticalSection PassLock;

		/** The pass that was launched last; an invalid handle counts as completed. Never two in flight. */
		UE::Tasks::FTask PassTask;

		/** Set by the exit hook, after which no further pass is ever launched. A plain bool: only touched under PassLock. */
		bool bShutdown = false;

#if !UE_BUILD_SHIPPING
		uint32 ReloadsAtLastPass = 0;

		std::atomic<int32> NumRegistered{0};
		std::atomic<int32> NumLoaded{0};
		std::atomic<int64> LoadedCodeBytes{0};
		std::atomic<uint32> NumReloads{0};
		std::atomic<int32> UnloadsThisFrame{0};
		std::atomic<int32> ReloadsThisFrame{0};
		std::atomic<int64> ReloadMicrosecondsThisFrame{0};
#endif
	};

	FMetalShaderUnloader& FMetalShaderUnloader::Get()
	{
		// Deliberately never destroyed: a process that ends without broadcasting OnPreExit leaves a pass running,
		// and static destruction would pull the registry and its locks out from under it.
		static FMetalShaderUnloader& Singleton = *new FMetalShaderUnloader();
		return Singleton;
	}

	void FMetalShaderUnloader::Register(FRHIShader* Shader, FMetalUnloadingIoStoreShaderCodeArchive& Archive, int32 ShaderIndex)
	{
		FMetalShaderData* ShaderData = GetMetalShaderData(Shader);
		if (!ShaderData)
		{
			return;
		}

		// Nothing a released library could be rebuilt from, so this one must never be unloaded.
		if (!ShaderData->bOfflineCompiled)
		{
			return;
		}

		const TSharedRef<FMetalShaderObjects>& Objects = ShaderData->Objects;

		FWriteScopeLock WriteLock(RegistryLock);

		// Closed or detached while this shader was being created: leave it untracked. Tested under the write
		// lock the detach clears its shaders under.
		if (Archive.IsClosed())
		{
			return;
		}

		FRegisteredShader Entry;
		Entry.Objects = Objects;

		{
			FWriteScopeLock ObjectsWriteLock(Objects->Lock);

			// A shader that failed to compile has nothing to unload either.
			if (!Objects->Library)
			{
				return;
			}

			Objects->UnloaderArchive = &Archive;
			Objects->ShaderIndex = ShaderIndex;
			Objects->LastUsedTime.store(FPlatformTime::Seconds(), std::memory_order_relaxed);
		}

#if !UE_BUILD_SHIPPING
		Entry.CodeSize = Archive.GetShaderSizeBytes(ShaderIndex);
		NumLoaded.fetch_add(1, std::memory_order_relaxed);
		LoadedCodeBytes.fetch_add(Entry.CodeSize, std::memory_order_relaxed);
		NumRegistered.fetch_add(1, std::memory_order_relaxed);
#endif

		Entries.Add(MoveTemp(Entry));
	}

	void FMetalShaderUnloader::MarkArchiveClosed(FMetalUnloadingIoStoreShaderCodeArchive& Archive)
	{
		// Under the write lock: a pass decides under the read lock, so once this returns none of them can still
		// be about to release one of this archive's libraries.
		FWriteScopeLock WriteLock(RegistryLock);

		Archive.MarkClosed();
	}

	void FMetalShaderUnloader::GatherUnloadedShaders(FMetalUnloadingIoStoreShaderCodeArchive& Archive, TArray<TSharedRef<FMetalShaderObjects>>& OutObjects)
	{
		FReadScopeLock ReadLock(RegistryLock);

		for (const FRegisteredShader& Entry : Entries)
		{
			const TSharedPtr<FMetalShaderObjects> Objects = Entry.Objects.Pin();
			if (!Objects)
			{
				continue;
			}

			FReadScopeLock ObjectsReadLock(Objects->Lock);
			if (Objects->UnloaderArchive == &Archive && !Objects->Library)
			{
				OutObjects.Add(Objects.ToSharedRef());
			}
		}
	}

	void FMetalShaderUnloader::UnregisterArchive(FMetalUnloadingIoStoreShaderCodeArchive& Archive)
	{
		FWriteScopeLock WriteLock(RegistryLock);

		// An archive that is only torn down never went through the close; from here on it registers nothing.
		Archive.MarkClosed();

		Entries.RemoveAll([this, &Archive](const FRegisteredShader& Entry)
		{
			const TSharedPtr<FMetalShaderObjects> Objects = Entry.Objects.Pin();
			if (!Objects)
			{
				// The shader is gone and its objects released themselves; dropped by the next prune.
				return false;
			}

			{
				FWriteScopeLock ObjectsWriteLock(Objects->Lock);
				if (Objects->UnloaderArchive != &Archive)
				{
					return false;
				}

				// A reload that already read the pointer is waited out by the archive right after this returns,
				// so the archive stays alive for as long as one can still be using it.
				Objects->UnloaderArchive = nullptr;
				Objects->ShaderIndex = INDEX_NONE;
			}

			RemoveEntryStats(Entry);
			return true;
		});

		ScanCursor = 0;
	}

	void FMetalShaderUnloader::PruneExpiredEntries()
	{
		FWriteScopeLock WriteLock(RegistryLock);

		Entries.RemoveAll([this](const FRegisteredShader& Entry)
		{
			if (Entry.Objects.IsValid())
			{
				return false;
			}

			RemoveEntryStats(Entry);
			return true;
		});

		ScanCursor = 0;
	}

	void FMetalShaderUnloader::Shutdown()
	{
		UE::Tasks::FTask TaskToWait;
		{
			FScopeLock PassScopeLock(&PassLock);
			bShutdown = true;
			TaskToWait = PassTask;
		}

		// Outside the lock: a tick deciding whether to launch only has to find the flag set, not to wait.
		TaskToWait.Wait();
	}

	MTLLibraryPtr FMetalShaderUnloader::ReloadLibrary(FMetalDevice& Device, const TSharedRef<FMetalShaderObjects>& Objects)
	{
		FMetalUnloadingIoStoreShaderCodeArchive* Archive = nullptr;
		int32 ShaderIndex = INDEX_NONE;

		// This reload's own reference to the archive's book-keeping, which outlives the archive itself.
		TSharedPtr<FMetalReloadsInFlight> ReloadsInFlight;

		{
			FReadScopeLock ObjectsReadLock(Objects->Lock);
			if (Objects->Library)
			{
				// Rebuilt by another thread since the caller looked, or never unloaded to begin with.
				return Objects->Library;
			}

			{
				// The archive released these objects for good when it closed or tore down - nothing may rebuild them.
				FScopeLock ReleasedScopeLock(&Objects->ReleasedLock);
				if (Objects->bReleased)
				{
					return MTLLibraryPtr();
				}
			}

			if (!Objects->UnloaderArchive)
			{
				// Not tracked, or its archive detached, so nothing can rebuild this anymore: hand out whatever
				// the shader has, exactly like an unregistered shader does. Null when a detach skipped the
				// rebuild, which is the state Release() leaves that archive's shaders in moments later anyway.
				return Objects->Library;
			}

			// Taken under the lock the detach clears the pointer under, so the archive's wait cannot return while
			// this reload still holds it. The book-keeping is copied under the same hold: the rebuild owns its own
			// reference from here on, since the archive itself can be gone by the time the count is released.
			Archive = Objects->UnloaderArchive;
			ShaderIndex = Objects->ShaderIndex;
			ReloadsInFlight = Archive->GetReloadsInFlight();
			ReloadsInFlight->Add();
		}
		ON_SCOPE_EXIT
		{
			// Through this reload's own reference, and nothing of the archive is touched from here on: the detach
			// this release lets through can have destroyed it before Notify() has even returned.
			ReloadsInFlight->Release();
		};

#if !UE_BUILD_SHIPPING
		SCOPE_CYCLE_COUNTER(STAT_MetalShaderLibraryReload);
		const double StartTime = FPlatformTime::Seconds();

		// Declared after the guard above, so it still runs before it: the release stays the last thing a reload does.
		ON_SCOPE_EXIT
		{
			const double ReloadSeconds = FPlatformTime::Seconds() - StartTime;
			ReloadsThisFrame.fetch_add(1, std::memory_order_relaxed);
			ReloadMicrosecondsThisFrame.fetch_add((int64)(ReloadSeconds * 1000000.0), std::memory_order_relaxed);
			NumReloads.fetch_add(1, std::memory_order_relaxed);
		};
#endif

		MTLLibraryPtr NewLibrary;
		{
			// The rebuild runs on whichever thread needed the shader, which has no pool of its own on a worker.
			MTL_SCOPED_AUTORELEASE_POOL;
			NewLibrary = Archive->RebuildShaderLibrary(Device, ShaderIndex);
		}

		UE_CLOGF(!NewLibrary, LogMetal, Fatal, "Shader unloader: failed to rebuild the library of shader %d of '%ls'.",
			ShaderIndex, *Archive->GetName());

		MTLLibraryPtr Library;
		{
			FWriteScopeLock ObjectsWriteLock(Objects->Lock);

			// Published only if the shader is still waiting for one: two threads finding the same released library
			// both rebuild it and the loser's copy is dropped. One released while it was building gets none back.
			FScopeLock ReleasedScopeLock(&Objects->ReleasedLock);
			if (!Objects->Library && !Objects->bReleased)
			{
				Objects->Library = NewLibrary;
			}
			Library = Objects->Library;

			// Stamped under the same lock as the library, so that an unload pass can't read one without the other.
			Objects->LastUsedTime.store(FPlatformTime::Seconds(), std::memory_order_relaxed);
		}

		return Library;
	}

	void FMetalShaderUnloader::TickRenderThread()
	{
		Get().Tick();
	}

	void FMetalShaderUnloader::ShutdownAtExit()
	{
		Get().Shutdown();
	}

	void FMetalShaderUnloader::Tick()
	{
#if !UE_BUILD_SHIPPING
		CSV_CUSTOM_STAT(MetalShaderUnload, RegisteredShaders, NumRegistered.load(std::memory_order_relaxed), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(MetalShaderUnload, LoadedShaders, NumLoaded.load(std::memory_order_relaxed), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(MetalShaderUnload, UnloadedShaders, NumRegistered.load(std::memory_order_relaxed) - NumLoaded.load(std::memory_order_relaxed), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(MetalShaderUnload, ResidentCodeKB, (int32)(LoadedCodeBytes.load(std::memory_order_relaxed) / 1024), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(MetalShaderUnload, UnloadsThisFrame, UnloadsThisFrame.exchange(0, std::memory_order_relaxed), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(MetalShaderUnload, ReloadsThisFrame, ReloadsThisFrame.exchange(0, std::memory_order_relaxed), ECsvCustomStatOp::Accumulate);
		CSV_CUSTOM_STAT(MetalShaderUnload, ReloadTimeMs, (float)(ReloadMicrosecondsThisFrame.exchange(0, std::memory_order_relaxed) / 1000.0), ECsvCustomStatOp::Accumulate);
#endif

		const double Now = FPlatformTime::Seconds();
		if (Now < NextPassTime)
		{
			return;
		}

		// Read here rather than by the pass, which runs on a worker: only this thread may read the setting.
		const double MinUnusedSeconds = FMath::Max(GMetalIdleShaderUnloadMinUnusedSeconds, 0.0f);

		// Left to the next tick while a pass is still running, so that two of them never overlap.
		if (LaunchUnloadPass(Now, MinUnusedSeconds))
		{
			NextPassTime = Now + FMath::Max(GMetalIdleShaderUnloadIntervalSeconds, 0.0f);
		}
	}

	bool FMetalShaderUnloader::LaunchUnloadPass(double Now, double MinUnusedSeconds)
	{
		FScopeLock PassScopeLock(&PassLock);

		// Nothing may be launched once the shutdown has waited: the task would outlive the archives, the Metal
		// device and the task system itself.
		if (bShutdown || !PassTask.IsCompleted())
		{
			return false;
		}

		// On a worker: a pass costs milliseconds, and everything it touches is its own or taken under a lock.
		PassTask = UE::Tasks::Launch(TEXT("MetalShaderUnloadPass"), [this, Now, MinUnusedSeconds]() { RunUnloadPass(Now, MinUnusedSeconds); },
			UE::Tasks::ETaskPriority::BackgroundLow);

		return true;
	}

	void FMetalShaderUnloader::RunUnloadPass(double Now, double MinUnusedSeconds)
	{
		// The MTLLibrary & MTLFunction objects are released on a worker thread, which has no pool of its own.
		MTL_SCOPED_AUTORELEASE_POOL;

#if !UE_BUILD_SHIPPING
		SCOPE_CYCLE_COUNTER(STAT_MetalShaderUnloadPass);
#endif

		int32 NumUnloaded = 0;
		bool bHasExpiredEntries = false;

		// One round of the registry as it was at the start; the shaders registered while the pass runs are left
		// to the next one, exactly like the ones the cursor hasn't reached yet.
		int32 NumToVisit = 0;
		{
			FReadScopeLock ReadLock(RegistryLock);
			NumToVisit = Entries.Num();
		}

		while (NumToVisit > 0)
		{
			// Destroyed below, once the batch's read lock is dropped: releasing a MTLLibrary is not cheap and the
			// writers - Register from the render thread and the high priority PSO tasks - wait for the write lock.
			TArray<FReleasedShaderObjects> Released;

			int32 BatchNum = 0;
			{
				// Only held for one batch, so that the writers - Register, the close, the detach, the prune - never
				// wait for a whole round. Every decision about a shader is still taken and acted on under a single
				// hold, which keeps the entries in place and makes MarkArchiveClosed and UnregisterArchive final.
				FReadScopeLock ReadLock(RegistryLock);

				const int32 Num = Entries.Num();
				if (Num == 0)
				{
					break;
				}

				BatchNum = FMath::Min(NumToVisit, PassBatchSize);
				for (int32 Visited = 0; Visited < BatchNum; ++Visited)
				{
					// A writer that dropped entries between two batches reset the cursor, into a shorter array now.
					if (ScanCursor >= Num)
					{
						ScanCursor = 0;
					}
					FRegisteredShader& Entry = Entries[ScanCursor++];

					const TSharedPtr<FMetalShaderObjects> Objects = Entry.Objects.Pin();
					if (!Objects)
					{
						// The shader died and its objects released themselves; dropped from the registry below.
						bHasExpiredEntries = true;
						continue;
					}

					if (UnloadShader(Entry, *Objects, Now, MinUnusedSeconds, Released))
					{
						++NumUnloaded;
					}
				}
			}

			NumToVisit -= BatchNum;
		}

		if (bHasExpiredEntries)
		{
			PruneExpiredEntries();
		}

#if !UE_BUILD_SHIPPING
		if (NumUnloaded > 0)
		{
			const uint32 TotalReloads = NumReloads.load(std::memory_order_relaxed);
			UE_LOGF(LogMetal, Log, "Shader unloader: released %d shader libraries, %d of %d shaders still loaded (%.2f MB of shader code), %u reloads since the last pass.",
				NumUnloaded, NumLoaded.load(std::memory_order_relaxed), NumRegistered.load(std::memory_order_relaxed),
				LoadedCodeBytes.load(std::memory_order_relaxed) / (1024.0 * 1024.0), TotalReloads - ReloadsAtLastPass);
			ReloadsAtLastPass = TotalReloads;
		}
#endif
	}

	bool FMetalShaderUnloader::UnloadShader(FRegisteredShader& Entry, FMetalShaderObjects& Objects, double Now, double MinUnusedSeconds, TArray<FReleasedShaderObjects>& OutReleased)
	{
		FMetalUnloadingIoStoreShaderCodeArchive* Archive = nullptr;
		int32 ShaderIndex = INDEX_NONE;

		{
			// Read-only: a write lock held across the pin below would make the render thread & the PSO tasks wait
			// on this background pass for the on-demand store's lock that acquiring pins takes.
			FReadScopeLock ObjectsReadLock(Objects.Lock);

			{
				// Released for good by the archive: there is nothing left to unload, and nothing may rebuild it.
				FScopeLock ReleasedScopeLock(&Objects.ReleasedLock);
				if (Objects.bReleased)
				{
					return false;
				}
			}

			if (!Objects.Library)
			{
				// Already unloaded. A late asynchronous compilation started by Init can have added an entry holding
				// the released library back, so they are dropped again on every pass for as long as it stays so.
				// Only the global cache is touched, so iterating the keys under the read lock is enough.
				EvictCompiledShaderCacheEntries(Objects);
				return false;
			}

#if !UE_BUILD_SHIPPING
			if (!Entry.bLoaded)
			{
				// Reloaded since the last pass, which is the only place the reloads show up in the counters.
				Entry.bLoaded = true;
				NumLoaded.fetch_add(1, std::memory_order_relaxed);
				LoadedCodeBytes.fetch_add(Entry.CodeSize, std::memory_order_relaxed);
			}
#endif

			// Registered with its creation time, so this also guarantees it was created at least MinUnusedSeconds ago.
			if ((Now - Objects.LastUsedTime.load(std::memory_order_relaxed)) < MinUnusedSeconds)
			{
				return false;
			}

			// A closed archive leaves its shaders as the close left them, a detached one couldn't rebuild them.
			if (!Objects.UnloaderArchive || Objects.UnloaderArchive->IsClosed())
			{
				return false;
			}

			Archive = Objects.UnloaderArchive;
			ShaderIndex = Objects.ShaderIndex;
		}

		// The group's chunk is only kept installed by the shader maps that preloaded it - an FRHIShader holds
		// nothing - so the archive pins it, for all of its shaders at once. The archive stays alive for this
		// because the pass holds the registry read lock, which is what a detach needs the write lock for.
		if (!Archive->TryPinShaderGroup(ShaderIndex))
		{
			// The chunk is not installed anymore, so the shader has to keep the library it still has.
			return false;
		}

		// Everything decided above is decided again, now under the lock a reload puts a library back under. A pin
		// this rejects is simply kept: pins are per group and held until the archive detaches anyway.
		FWriteScopeLock ObjectsWriteLock(Objects.Lock);

		{
			FScopeLock ReleasedScopeLock(&Objects.ReleasedLock);
			if (Objects.bReleased)
			{
				return false;
			}
		}

		if (!Objects.Library
			|| Objects.UnloaderArchive != Archive
			|| Archive->IsClosed()
			|| (Now - Objects.LastUsedTime.load(std::memory_order_relaxed)) < MinUnusedSeconds)
		{
			return false;
		}

		// The keys are kept: a late asynchronous compilation can still add entries under them, which the next
		// passes and the release at the shader's death have to find again.
		EvictCompiledShaderCacheEntries(Objects);
		OutReleased.Add(FReleasedShaderObjects{ MoveTemp(Objects.Library), MoveTemp(Objects.Functions) });

#if !UE_BUILD_SHIPPING
		Entry.bLoaded = false;
		NumLoaded.fetch_sub(1, std::memory_order_relaxed);
		LoadedCodeBytes.fetch_sub(Entry.CodeSize, std::memory_order_relaxed);
		UnloadsThisFrame.fetch_add(1, std::memory_order_relaxed);
#endif

		UE_LOGF(LogMetal, Verbose, "Shader unloader: released the library of shader %d.", Objects.ShaderIndex);

		return true;
	}
}


//------------------------------------------------------------------------------

#pragma mark - Metal Unloading IoStore Shader Code Archive


bool FMetalUnloadingIoStoreShaderCodeArchive::ShouldUse()
{
	// Latched on the first call, so that every archive agrees with the decision the first one was created with.
	// Tested first so that a disabled unloader costs nothing at all, not even the support log.
	static const bool bEnabled = GMetalIdleShaderUnloadEnable != 0;

	return bEnabled && IsSupported();
}

bool FMetalUnloadingIoStoreShaderCodeArchive::IsSupported()
{
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
	// Geometry shader emulation reaches a shader's library without going through GetLibrary()
	// (GetObjectFunctionNameNS, GetCompiledFunction with an explicit function index), so it would not be rebuilt.
	return false;
#else
	// FMetalDevice::IsMetal4Device() isn't reachable from here, so this mirrors the opt-in that
	// FMetalDevice::EnumerateFeatureSupport uses and errs on the side of leaving the unloader disabled.
	static const bool bSupported = []()
	{
		const IConsoleVariable* CVarEnableMetal4 = IConsoleManager::Get().FindConsoleVariable(TEXT("rhi.Metal.EnableMetal4"));
		const bool bEnableMetal4 = CVarEnableMetal4 != nullptr && CVarEnableMetal4->GetInt() != 0;
		const bool bMetal4 = (bEnableMetal4 || FParse::Param(FCommandLine::Get(), TEXT("metal4rhi"))) && !FParse::Param(FCommandLine::Get(), TEXT("metal3rhi"));

		UE_LOGF(LogMetal, Display, "Shader unloader: %ls", bMetal4 ? TEXT("disabled, the device may run Metal 4") : TEXT("active (Metal 3)"));

		return !bMetal4;
	}();

	return bSupported;
#endif
}

void FMetalUnloadingIoStoreShaderCodeArchive::Initialize()
{
	FMetalShaderUnloader::Get();
	FCoreDelegates::OnEndFrameRT.AddStatic(&FMetalShaderUnloader::TickRenderThread);

	// Broadcast from FEngineLoop::Exit, so this stops the passes while the task system, the shader libraries
	// and the RHI are all still up.
	FCoreDelegates::OnPreExit.AddStatic(&FMetalShaderUnloader::ShutdownAtExit);

	// Published last: the unloader is fully built by the time a shader can be handed to it.
	GUnloaderActive.store(true, std::memory_order_relaxed);
}

FMetalUnloadingIoStoreShaderCodeArchive::FMetalUnloadingIoStoreShaderCodeArchive(EShaderPlatform InPlatform, const FString& InLibraryName, FIoDispatcher& InIoDispatcher)
	: FMetalIoStoreShaderCodeArchive(InPlatform, InLibraryName, InIoDispatcher)
	, ReloadsInFlight(MakeShared<FMetalReloadsInFlight>())
{
}

FMetalUnloadingIoStoreShaderCodeArchive::~FMetalUnloadingIoStoreShaderCodeArchive()
{
	// The base destructor's Teardown() call is non-virtual and misses this override: detach here too, so that no
	// shader is left pointing at an archive that is being destroyed.
	DetachFromUnloader();
}

TRefCountPtr<FRHIShader> FMetalUnloadingIoStoreShaderCodeArchive::CreateShader(int32 Index, bool bRequired)
{
	TRefCountPtr<FRHIShader> Shader = FMetalIoStoreShaderCodeArchive::CreateShader(Index, bRequired);
	if (Shader)
	{
		FMetalShaderUnloader::Get().Register(Shader.GetReference(), *this, Index);
	}
	return Shader;
}

MTLLibraryPtr FMetalUnloadingIoStoreShaderCodeArchive::RebuildShaderLibrary(FMetalDevice& Device, int32 ShaderIndex)
{
	MTLLibraryPtr Library;

	VisitCreateShaderDesc(ShaderIndex, true, [&Device, &Library](const FRHICreateShaderDesc& CreateShaderDesc)
	{
		Library = BuildLibraryFromShaderDesc(Device, CreateShaderDesc);
	});

	return Library;
}

bool FMetalUnloadingIoStoreShaderCodeArchive::TryPinShaderGroup(int32 ShaderIndex)
{
	const int32 GroupIndex = GetGroupIndexForShader(ShaderIndex);

	{
		FScopeLock PinsScopeLock(&PinnedGroupsLock);
		if (PinnedGroups.Contains(GroupIndex))
		{
			return true;
		}
	}

	// Outside the pin lock, which has to stay a leaf: acquiring pins takes the on-demand store's own lock.
	FIoChunkPinsHandle Pins;
	const FIoChunkId& ChunkId = GetShaderGroupChunkId(ShaderIndex);
	if (!FCoreInternalDelegates::TryAcquireIoChunkPins(MakeArrayView(&ChunkId, 1), Pins))
	{
		return false;
	}

	// A null handle: nothing needed pinning (resident chunk, or chunk pins disabled - stock re-creation has the
	// same exposure there). Another thread can have pinned the same group in between; the handle that loses is
	// dropped here.
	FScopeLock PinsScopeLock(&PinnedGroupsLock);
	if (!PinnedGroups.Contains(GroupIndex))
	{
		UE_LOGF(LogMetal, Verbose, "Shader unloader: pinned group %d of '%ls' with a %ls handle.",
			GroupIndex, *GetName(), Pins.IsValid() ? TEXT("valid") : TEXT("null"));

		PinnedGroups.Add(GroupIndex, MoveTemp(Pins));
	}

	return true;
}

void FMetalUnloadingIoStoreShaderCodeArchive::MarkClosed()
{
	bUnloaderClosed.store(true, std::memory_order_relaxed);
}

bool FMetalUnloadingIoStoreShaderCodeArchive::IsClosed() const
{
	return bUnloaderClosed.load(std::memory_order_relaxed);
}

TSharedRef<FMetalReloadsInFlight> FMetalUnloadingIoStoreShaderCodeArchive::GetReloadsInFlight() const
{
	return ReloadsInFlight;
}

void FMetalUnloadingIoStoreShaderCodeArchive::RebuildUnloadedShaderLibraries()
{
	TArray<TSharedRef<FMetalShaderObjects>> UnloadedShaders;
	FMetalShaderUnloader::Get().GatherUnloadedShaders(*this, UnloadedShaders);

	TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(FMetalUnloadingIoStoreShaderCodeArchive::RebuildUnloadedShaderLibraries, !UnloadedShaders.IsEmpty());

#if !UE_BUILD_SHIPPING
	const double StartTime = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		UE_LOGF(LogMetal, Log, "Shader unloader: rebuilt the libraries of %d shaders of '%ls' in %.2f ms when it closed.",
			UnloadedShaders.Num(), *GetName(), (FPlatformTime::Seconds() - StartTime) * 1000.0);
	};
#endif

	for (const TSharedRef<FMetalShaderObjects>& Objects : UnloadedShaders)
	{
		// Through the reload path, so that a thread rebuilding the same shader right now is handled.
		MetalShaderUnload::GetShaderLibrary(*Objects->Device, Objects);
	}
}

void FMetalUnloadingIoStoreShaderCodeArchive::DetachFromUnloader()
{
	// The close, the Teardown and the destructor all detach: once the first one is through there is nothing left
	// to unregister and nothing left to wait for.
	if (bDetached)
	{
		return;
	}

	FMetalShaderUnloader::Get().UnregisterArchive(*this);

	// No shader points at this archive anymore, so no new reload can reach it - wait out the ones that read the
	// pointer before it was cleared. The token is taken before the count is read again, so a release that lands
	// in between aborts the wait rather than being missed. No timeout: a rebuild always completes.
#if !UE_BUILD_SHIPPING
	const double WaitStartTime = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		const double WaitSeconds = FPlatformTime::Seconds() - WaitStartTime;
		UE_CLOGF(WaitSeconds > 0.005, LogMetal, Log, "Shader unloader: waited %.2f ms for the reloads of '%ls' to finish before detaching it.",
			WaitSeconds * 1000.0, *GetName());
	};
#endif

	while (ReloadsInFlight->Count.load(std::memory_order_acquire) > 0)
	{
		UE::FEventCountToken Token = ReloadsInFlight->Event.PrepareWait();
		if (ReloadsInFlight->Count.load(std::memory_order_acquire) > 0)
		{
			ReloadsInFlight->Event.Wait(Token);
		}
	}

	// Only now: a reload can read a shader's group right up to the moment the wait above returns. Moved out and
	// dropped outside the pin lock, which has to stay a leaf - releasing a pin takes the on-demand store's lock.
	TMap<int32, FIoChunkPinsHandle> PinsToRelease;
	{
		FScopeLock PinsScopeLock(&PinnedGroupsLock);
		PinsToRelease = MoveTemp(PinnedGroups);
	}

	// Set only now, so that a call that found the flag clear always waits the reloads out itself.
	bDetached = true;
}

void FMetalUnloadingIoStoreShaderCodeArchive::OnCloseShaderCode()
{
	// From here on no pass unloads a shader of this archive and no newly created one is tracked.
	FMetalShaderUnloader::Get().MarkArchiveClosed(*this);

	// Shaders are still created and used after the close, so hand the ones a pass released back the library a
	// plain archive would have left them with; their pins guarantee the groups can still be read. Skipped once
	// the rendering thread is gone, since FEngineLoop::Exit stops it before closing the shader libraries and
	// nothing can ask for those shaders again - a run that never had one (-onethread) rebuilds even at exit.
	if (FCoreInternalDelegates::AreIoChunkPinsEnabled() && (GIsThreadedRendering || !GUseThreadedRendering))
	{
		RebuildUnloadedShaderLibraries();
	}

	DetachFromUnloader();

	FMetalIoStoreShaderCodeArchive::OnCloseShaderCode();
}

void FMetalUnloadingIoStoreShaderCodeArchive::Teardown()
{
	DetachFromUnloader();

	FMetalIoStoreShaderCodeArchive::Teardown();
}

MTLLibraryPtr MetalShaderUnload::GetShaderLibrary(FMetalDevice& Device, const TSharedRef<FMetalShaderObjects>& Objects)
{
	MTLLibraryPtr Library;
	{
		FReadScopeLock ObjectsReadLock(Objects->Lock);
		Library = Objects->Library;
	}

	if (Library)
	{
		// Outside the lock: a pass that read it just before can still unload the library handed out here, which
		// only costs the next caller a reload. This is the hot path of every single pipeline creation.
		Objects->LastUsedTime.store(FPlatformTime::Seconds(), std::memory_order_relaxed);
		return Library;
	}

	return FMetalShaderUnloader::Get().ReloadLibrary(Device, Objects);
}
