// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AppleMallocZoneOverride.h"

#if APPLE_SUPPORT_MALLOC_ZONE_PROXY

#include "Apple/PreAppleSystemHeaders.h"
#include <malloc/malloc.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include "Apple/PostAppleSystemHeaders.h"

#include "Apple/AppleLLM.h"
#include "CoreGlobals.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformStackWalk.h"
#include "Logging/LogMacros.h"

// Transparent proxy for the default malloc zone, forwarding to it and never allocating, locking or calling engine
// code. malloc_zone_t is only the header of libmalloc's real zone structures, so ours is built from zero and no
// original implementation is ever called with our zone pointer.
namespace AppleMZO
{
	static constexpr uint32 CaptureDepth = 16;

	static malloc_zone_t* GOriginalZone = nullptr;
	static malloc_zone_t GProxyZone = {};
	static malloc_introspection_t GProxyIntrospect = {};

	// Executable __TEXT range, cached at install time so the hot path classifies frames with integer compares only.
	static uintptr_t GExecutableStart = 0;
	static uintptr_t GExecutableEnd = 0;

	static pthread_key_t GCaptureKey = 0;

	static void CacheExecutableRange()
	{
		for (uint32 Index = 0; Index < _dyld_image_count(); ++Index)
		{
			const struct mach_header_64* Header = (const struct mach_header_64*)_dyld_get_image_header(Index);
			if (Header == nullptr || Header->filetype != MH_EXECUTE)
			{
				continue;
			}

			unsigned long SegmentSize = 0;
			const uint8* Segment = getsegmentdata(Header, "__TEXT", &SegmentSize);
			if (Segment != nullptr && SegmentSize > 0)
			{
				GExecutableStart = (uintptr_t)Segment;
				GExecutableEnd = GExecutableStart + SegmentSize;
			}
			return;
		}
	}

	static bool IsExecutableAddress(uint64 Address)
	{
		// A zero range classifies everything as OS rather than guessing.
		return Address >= GExecutableStart && Address < GExecutableEnd;
	}

	// The chain is app code -> libsystem_malloc -> our hook, so after skipping our own leading frames any remaining
	// executable frame means Unreal requested the memory. An OS callback into engine code therefore counts as Unreal.
	static bool IsUnrealAllocation(const uint64* Frames, uint32 FrameCount)
	{
		uint32 Index = 0;
		while (Index < FrameCount && IsExecutableAddress(Frames[Index]))
		{
			++Index;
		}

		for (; Index < FrameCount; ++Index)
		{
			if (IsExecutableAddress(Frames[Index]))
			{
				return true;
			}
		}

		return false;
	}

	static void TrackAllocation(void* Ptr, size_t Size)
	{
		// A pthread key, not thread_local: a Darwin TLV allocates on first access per thread, and that malloc would
		// come back through our own zone and recurse into this guard. With -LLMInstruments the LLM call below can
		// allocate through us as well, so it has to stay inside the guarded region.
		if (pthread_getspecific(GCaptureKey) != nullptr)
		{
			return;
		}

		pthread_setspecific(GCaptureKey, (void*)1);

		uint64 Frames[CaptureDepth];
		const uint32 FrameCount = FPlatformStackWalk::CaptureStackBackTrace(Frames, CaptureDepth);
		if (IsUnrealAllocation(Frames, FrameCount))
		{
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Default, Ptr, Size, (ELLMTag)ELLMTagApple::MallocZoneUE, ELLMAllocType::System));
		}
		else
		{
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Default, Ptr, Size, (ELLMTag)ELLMTagApple::MallocZoneOS, ELLMAllocType::System));
		}

		pthread_setspecific(GCaptureKey, nullptr);
	}

	static void TrackFree(void* Ptr)
	{
		// Same guard as the alloc path, LLM's own bookkeeping can allocate back through us.
		if (pthread_getspecific(GCaptureKey) != nullptr)
		{
			return;
		}

		pthread_setspecific(GCaptureKey, (void*)1);
		LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Default, Ptr, ELLMAllocType::System));
		pthread_setspecific(GCaptureKey, nullptr);
	}

	static size_t ProxyZoneSize(malloc_zone_t* Zone, const void* Ptr)
	{
		return GOriginalZone->size(GOriginalZone, Ptr);
	}

	static void* ProxyZoneMalloc(malloc_zone_t* Zone, size_t Size)
	{
		void* Ptr = GOriginalZone->malloc(GOriginalZone, Size);
		if (Ptr != nullptr)
		{
			TrackAllocation(Ptr, Size);
		}
		return Ptr;
	}

	static void* ProxyZoneCalloc(malloc_zone_t* Zone, size_t NumItems, size_t Size)
	{
		void* Ptr = GOriginalZone->calloc(GOriginalZone, NumItems, Size);
		if (Ptr != nullptr)
		{
			TrackAllocation(Ptr, NumItems * Size);
		}
		return Ptr;
	}

	static void* ProxyZoneValloc(malloc_zone_t* Zone, size_t Size)
	{
		void* Ptr = GOriginalZone->valloc(GOriginalZone, Size);
		if (Ptr != nullptr)
		{
			TrackAllocation(Ptr, Size);
		}
		return Ptr;
	}

	static void* ProxyZoneRealloc(malloc_zone_t* Zone, void* Ptr, size_t Size)
	{
		// On failure the old block stays live but untracked, better than re-registering it with a guessed size.
		TrackFree(Ptr);
		void* NewPtr = GOriginalZone->realloc(GOriginalZone, Ptr, Size);
		if (NewPtr != nullptr)
		{
			TrackAllocation(NewPtr, Size);
		}
		return NewPtr;
	}

	static void ProxyZoneFree(malloc_zone_t* Zone, void* Ptr)
	{
		TrackFree(Ptr);
		GOriginalZone->free(GOriginalZone, Ptr);
	}

	static void ProxyZoneFreeDefiniteSize(malloc_zone_t* Zone, void* Ptr, size_t Size)
	{
		TrackFree(Ptr);
		GOriginalZone->free_definite_size(GOriginalZone, Ptr, Size);
	}

	static void* ProxyZoneMemalign(malloc_zone_t* Zone, size_t Alignment, size_t Size)
	{
		void* Ptr = GOriginalZone->memalign(GOriginalZone, Alignment, Size);
		if (Ptr != nullptr)
		{
			TrackAllocation(Ptr, Size);
		}
		return Ptr;
	}

	static unsigned ProxyZoneBatchMalloc(malloc_zone_t* Zone, size_t Size, void** Results, unsigned NumRequested)
	{
		const unsigned NumAllocated = GOriginalZone->batch_malloc(GOriginalZone, Size, Results, NumRequested);
		for (unsigned Index = 0; Index < NumAllocated; ++Index)
		{
			TrackAllocation(Results[Index], Size);
		}
		return NumAllocated;
	}

	static void ProxyZoneBatchFree(malloc_zone_t* Zone, void** ToBeFreed, unsigned NumToBeFreed)
	{
		// Tracked first, batch_free may overwrite ToBeFreed.
		for (unsigned Index = 0; Index < NumToBeFreed; ++Index)
		{
			TrackFree(ToBeFreed[Index]);
		}
		GOriginalZone->batch_free(GOriginalZone, ToBeFreed, NumToBeFreed);
	}

	static void ProxyZoneDestroy(malloc_zone_t* Zone)
	{
		// Inert, forwarding would let malloc_destroy_zone destroy the real default zone.
	}

	static kern_return_t ProxyIntrospectEnumerator(task_t Task, void* Context, unsigned TypeMask, vm_address_t ZoneAddress, memory_reader_t Reader, vm_range_recorder_t Recorder)
	{
		// Substitute the zone address: the original enumerator reads the zone struct at that address and interprets it
		// as its own concrete type, so it must be given the original zone, never ours.
		return GOriginalZone->introspect->enumerator(Task, Context, TypeMask, (vm_address_t)GOriginalZone, Reader, Recorder);
	}

	static size_t ProxyIntrospectGoodSize(malloc_zone_t* Zone, size_t Size)
	{
		return GOriginalZone->introspect->good_size(GOriginalZone, Size);
	}

	static boolean_t ProxyIntrospectCheck(malloc_zone_t* Zone)
	{
		// check is a UE macro, the member cannot be called directly.
		const auto CheckFn = GOriginalZone->introspect->check;
		return CheckFn(GOriginalZone);
	}

	static void ProxyIntrospectPrint(malloc_zone_t* Zone, boolean_t Verbose)
	{
		GOriginalZone->introspect->print(GOriginalZone, Verbose);
	}

	static void ProxyIntrospectLog(malloc_zone_t* Zone, void* Address)
	{
		GOriginalZone->introspect->log(GOriginalZone, Address);
	}

	static void ProxyIntrospectForceLock(malloc_zone_t* Zone)
	{
		GOriginalZone->introspect->force_lock(GOriginalZone);
	}

	static void ProxyIntrospectForceUnlock(malloc_zone_t* Zone)
	{
		GOriginalZone->introspect->force_unlock(GOriginalZone);
	}

	static void ProxyIntrospectStatistics(malloc_zone_t* Zone, malloc_statistics_t* Stats)
	{
		GOriginalZone->introspect->statistics(GOriginalZone, Stats);
	}

	static boolean_t ProxyIntrospectZoneLocked(malloc_zone_t* Zone)
	{
		return GOriginalZone->introspect->zone_locked(GOriginalZone);
	}

	static malloc_zone_t* GetDefaultMallocZone()
	{
		// The first zone returned is the real default one.
		malloc_zone_t** Zones = nullptr;
		unsigned Count = 0;
		if (malloc_get_all_zones(0, nullptr, (vm_address_t**)&Zones, &Count) == KERN_SUCCESS && Count > 0)
		{
			return Zones[0];
		}

		return malloc_default_zone();
	}

	void InstallMallocZoneProxy()
	{
		if (GOriginalZone != nullptr)
		{
			return;
		}

		// Ansi is the only allocator rejected: FMallocAnsi reports the same ::malloc pointers on the Default tracker we
		// use, so tracking them again would corrupt LLM state permanently.
		if (FPlatformMemory::AllocatorToUse == FPlatformMemory::EMemoryAllocatorToUse::Ansi)
		{
			UE_LOGF(LogMemory, Warning, "Malloc zone proxy not installed: allocator %d already reports its allocations on the Default tracker.", (int32)FPlatformMemory::AllocatorToUse);
			return;
		}

		malloc_zone_t* OriginalZone = GetDefaultMallocZone();
		if (OriginalZone == nullptr)
		{
			return;
		}

		// Force the purgeable zone to exist before ours is registered, it avoids strange bugs when it is created later.
		malloc_zone_t* PurgeableZone = malloc_default_purgeable_zone();

		CacheExecutableRange();

		// Without the capture guard's key the proxy could not report to LLM, so it is not installed.
		if (pthread_key_create(&GCaptureKey, nullptr) != 0)
		{
			UE_LOGF(LogMemory, Warning, "Malloc zone proxy not installed: pthread_key_create failed.");
			return;
		}

		GOriginalZone = OriginalZone;

		GProxyZone.zone_name = "UnrealProxy";

		// The declared version is the contract for which fields libmalloc may call, 6 is the highest we fully
		// implement, and we never claim more than the original supports.
		GProxyZone.version = GOriginalZone->version < 6 ? GOriginalZone->version : 6;

		// libmalloc uses size for the malloc_zone_from_ptr ownership lookup, which is what routes free back through us.
		if (GOriginalZone->size != nullptr)
		{
			GProxyZone.size = &ProxyZoneSize;
		}
		if (GOriginalZone->malloc != nullptr)
		{
			GProxyZone.malloc = &ProxyZoneMalloc;
		}
		if (GOriginalZone->calloc != nullptr)
		{
			GProxyZone.calloc = &ProxyZoneCalloc;
		}
		if (GOriginalZone->valloc != nullptr)
		{
			GProxyZone.valloc = &ProxyZoneValloc;
		}
		if (GOriginalZone->realloc != nullptr)
		{
			GProxyZone.realloc = &ProxyZoneRealloc;
		}
		if (GOriginalZone->free != nullptr)
		{
			GProxyZone.free = &ProxyZoneFree;
		}
		GProxyZone.destroy = &ProxyZoneDestroy;
		if (GOriginalZone->version >= 6 && GOriginalZone->free_definite_size != nullptr)
		{
			GProxyZone.free_definite_size = &ProxyZoneFreeDefiniteSize;
		}
		if (GOriginalZone->version >= 5 && GOriginalZone->memalign != nullptr)
		{
			GProxyZone.memalign = &ProxyZoneMemalign;
		}
		if (GOriginalZone->batch_malloc != nullptr)
		{
			GProxyZone.batch_malloc = &ProxyZoneBatchMalloc;
		}
		if (GOriginalZone->batch_free != nullptr)
		{
			GProxyZone.batch_free = &ProxyZoneBatchFree;
		}

		if (GOriginalZone->introspect != nullptr)
		{
			if (GOriginalZone->introspect->enumerator != nullptr)
			{
				GProxyIntrospect.enumerator = &ProxyIntrospectEnumerator;
			}
			if (GOriginalZone->introspect->good_size != nullptr)
			{
				GProxyIntrospect.good_size = &ProxyIntrospectGoodSize;
			}
			if (GOriginalZone->introspect->check != nullptr)
			{
				GProxyIntrospect.check = &ProxyIntrospectCheck;
			}
			if (GOriginalZone->introspect->print != nullptr)
			{
				GProxyIntrospect.print = &ProxyIntrospectPrint;
			}
			if (GOriginalZone->introspect->log != nullptr)
			{
				GProxyIntrospect.log = &ProxyIntrospectLog;
			}
			if (GOriginalZone->introspect->force_lock != nullptr)
			{
				GProxyIntrospect.force_lock = &ProxyIntrospectForceLock;
			}
			if (GOriginalZone->introspect->force_unlock != nullptr)
			{
				GProxyIntrospect.force_unlock = &ProxyIntrospectForceUnlock;
			}
			if (GOriginalZone->introspect->statistics != nullptr)
			{
				GProxyIntrospect.statistics = &ProxyIntrospectStatistics;
			}
			if (GOriginalZone->introspect->zone_locked != nullptr)
			{
				GProxyIntrospect.zone_locked = &ProxyIntrospectZoneLocked;
			}
		}

		GProxyZone.introspect = &GProxyIntrospect;

		malloc_zone_register(&GProxyZone);

		// Makes ours the default while the original keeps serving the pointers it already handed out.
		malloc_zone_t* DefaultZone = GetDefaultMallocZone();
		if (DefaultZone != &GProxyZone)
		{
			malloc_zone_unregister(DefaultZone);
			malloc_zone_register(DefaultZone);
		}

		// Unregister and re-register the purgeable zone to avoid bugs if it occurs earlier than the default zone.
		if (PurgeableZone != nullptr)
		{
			malloc_zone_unregister(PurgeableZone);
			malloc_zone_register(PurgeableZone);
		}
	}

	bool IsReportingToLLM()
	{
		return GOriginalZone != nullptr;
	}
}

#endif // APPLE_SUPPORT_MALLOC_ZONE_PROXY

