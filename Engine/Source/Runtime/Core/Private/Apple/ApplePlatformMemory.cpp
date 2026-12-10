// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ApplePlatformMemory.h: Apple platform memory functions common across all Apple OSes
=============================================================================*/

#include "Apple/ApplePlatformMemory.h"

#include "Apple/AppleMemoryObject.h"

#include "AppleMallocZoneOverride.h"
#include "Apple/AppleLLM.h"

#if PLATFORM_MAC
#include "Mac/MacSystemIncludes.h"
#elif PLATFORM_IOS
#include "IOS/IOSSystemIncludes.h"
#endif

#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "HAL/LowLevelMemTracker.h"
#include "Templates/AlignmentTemplates.h"

#include <stdlib.h>
#include "Misc/AssertionMacros.h"
#include "Misc/CoreStats.h"
#include "HAL/MallocAnsi.h"
#include "HAL/MallocBinned.h"
#include "HAL/MallocBinned2.h"
#include "HAL/MallocBinned3.h"
#include "HAL/MallocMimalloc.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Templates/Function.h"
#include "Async/ManualResetEvent.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Misc/MonotonicTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "CoreGlobals.h"

#include <stdlib.h>
#include <sys/param.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <atomic>
#include <pthread.h>
#include <unistd.h>
#include <objc/runtime.h>
#if PLATFORM_MAC
#include <libproc.h>
#endif
#if PLATFORM_IOS
#include "IOS/IOSPlatformMisc.h"
#include <os/proc.h>
#endif
#include <CoreFoundation/CFBase.h>
#include <mach/vm_map.h>
#include <mach/vm_purgable.h>
#include <mach/vm_region.h>
#include <mach/vm_statistics.h>
#include <mach/vm_page_size.h>
#include "HAL/LowLevelMemTracker.h"
#if MIMALLOC_ENABLED
#include "Thirdparty/IncludeMiMalloc.h"
#endif

#if PLATFORM_IOS
#include <sys/resource.h> // On iOS, iPadOS and tvOS.
extern "C" int proc_pid_rusage(int pid, int flavor, rusage_info_t *buffer)  
	__OSX_AVAILABLE_STARTING(__MAC_10_9, __IPHONE_7_0);
#endif

NS_ASSUME_NONNULL_BEGIN

// Enable to use XCode Instuments hooks to propagate UE allocs.
// It has impact on runtime performance, disabled by default. 
#define USE_APPLE_SUPPORT_INSTRUMENTED_ALLOCS (0 && APPLE_SUPPORT_INSTRUMENTED_ALLOCS)

static constexpr int32 MmapTagValueBinnedAllocFromOS			= VM_MEMORY_APPLICATION_SPECIFIC_1 + 0; // "Memory Tag 240"
static constexpr int32 MmapTagValueAllocateVirtualMemoryBlock	= VM_MEMORY_APPLICATION_SPECIFIC_1 + 1; // "Memory Tag 241"
static constexpr int32 MmapTagValueLLMAlloc						= VM_MEMORY_APPLICATION_SPECIFIC_1 + 2; // "Memory Tag 242"
static constexpr int32 MmapTagValueMimalloc						= VM_MEMORY_APPLICATION_SPECIFIC_1 + 3; // "Memory Tag 243"

// This name is used in XCode instruments
enum class MmapTag : int32
{
	BinnedAllocFromOS			= VM_MAKE_TAG(MmapTagValueBinnedAllocFromOS),
	AllocateVirtualMemoryBlock	= VM_MAKE_TAG(MmapTagValueAllocateVirtualMemoryBlock),
	LLMAlloc					= VM_MAKE_TAG(MmapTagValueLLMAlloc),
};

static void* MmapWithTag(void* __nullable Addr, const size_t Len, const int Prot, const int Flags, const MmapTag Tag, const off_t Offset)
{
	// Replace Tag with -1 to disable
	// Apple LLVM 21.0.0 (Xcode 27.0) and earlier throws an incorrect static analysis warning about Tag (passed as fd param) is negative
#if (__clang_major__ <= 21)
	UE_CLANG_SUPPRESS
#endif
	return mmap(Addr, Len, Prot, Flags, (int32)Tag, Offset);
}

static void* FApplePlatformAllocatorAllocate(CFIndex AllocSize, CFOptionFlags Hint, void* Info)
{
	void* Mem = FMemory::Malloc(AllocSize, 16);
	return Mem;
}

static void* FApplePlatformAllocatorReallocate(void* Ptr, CFIndex Newsize, CFOptionFlags Hint, void* Info)
{
	void* Mem = FMemory::Realloc(Ptr, Newsize, 16);
	return Mem;
}

static void FApplePlatformAllocatorDeallocate(void* Ptr, void* Info)
{
	return FMemory::Free(Ptr);
}

static CFIndex FApplePlatformAllocatorPreferredSize(CFIndex Size, CFOptionFlags Hint, void* Info)
{
	return FMemory::QuantizeSize(Size);
}

void FApplePlatformMemory::ConfigureDefaultCFAllocator(void)
{
	// Configure CoreFoundation's default allocator to use our allocation routines too.
	CFAllocatorContext AllocatorContext;
	AllocatorContext.version = 0;
	AllocatorContext.info = nullptr;
	AllocatorContext.retain = nullptr;
	AllocatorContext.release = nullptr;
	AllocatorContext.copyDescription = nullptr;
	AllocatorContext.allocate = &FApplePlatformAllocatorAllocate;
	AllocatorContext.reallocate = &FApplePlatformAllocatorReallocate;
	AllocatorContext.deallocate = &FApplePlatformAllocatorDeallocate;
	AllocatorContext.preferredSize = &FApplePlatformAllocatorPreferredSize;
	
	CFAllocatorRef Alloc = CFAllocatorCreate(kCFAllocatorDefault, &AllocatorContext);
	CFAllocatorSetDefault(Alloc);
}

vm_address_t FApplePlatformMemory::NanoRegionStart = 0;
vm_address_t FApplePlatformMemory::NanoRegionEnd = 0;

void FApplePlatformMemory::NanoMallocInit()
{
	/*
		iOS reserves 512MB of address space for 'nano' allocations (allocations <= 256 bytes)
		Nano malloc has buckets for sizes 16, 32, 48....256
		The number of buckets and their sizes are fixed and do not grow
		We'll walk through the buckets and ask the VM about the backing regions
		We may have to check several sizes because we can hit a case where all the buckets
		for a specific size are full - which means malloc will put that allocation into
		the MALLOC_TINY region instead.
	 
		The OS always tags the nano VM region with user_tag == VM_MEMORY_MALLOC_NANO (which is 11)
	 
		Being apple this is subject to change at any time and may be different in debug modes, etc.
		We'll fall back to the UE allocators if we can't find the nano region.
	 
		We want to detect this as early as possible, before any of the memory system is initialized.
	*/
	
	NanoRegionStart = 0;
	NanoRegionEnd = 0;
	
	size_t MallocSize = 16;
	while(true)
	{
		void* NanoMalloc = ::malloc(MallocSize);
		FMemory::Memzero(NanoMalloc, MallocSize); // This will wire the memory. Shouldn't be necessary but better safe than sorry.
	
		kern_return_t kr = KERN_SUCCESS;
		vm_address_t address = (vm_address_t)(NanoMalloc);
		vm_size_t regionSizeInBytes = 0;
		mach_port_t regionObjectOut;
		vm_region_extended_info_data_t regionInfo;
		mach_msg_type_number_t infoSize = VM_REGION_EXTENDED_INFO_COUNT;
		kr = vm_region_64(mach_task_self(), &address, &regionSizeInBytes, VM_REGION_EXTENDED_INFO, (vm_region_info_t) &regionInfo, &infoSize, &regionObjectOut);
		check(kr == KERN_SUCCESS);
		
		::free(NanoMalloc);
		
		if(regionInfo.user_tag == VM_MEMORY_MALLOC_NANO)
		{
			uint8_t* Start = (uint8_t*) address;
			uint8_t* End = Start + regionSizeInBytes;
			NanoRegionStart = address;
			NanoRegionEnd = (vm_address_t) End;
			break;
		}
		
		MallocSize += 16;
		
		if(MallocSize > 256)
		{
			// Nano region wasn't found.
			// We'll fall back to the UE allocator
			// This can happen when using various tools
			check(NanoRegionStart == 0 && NanoRegionEnd == 0);
			break;
		}
	}
	
//	if(NanoRegionStart == 0 && NanoRegionEnd == 0)
//	{
//		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("WARNING: No nano malloc region found. We will always use UE allocators\n"));
//	}
//	else
//	{
//		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Detected nanozone %p - %p\n"), (void*) NanoRegionStart, (void*) NanoRegionEnd);
//	}
}

void FApplePlatformMemory::MiMallocInit()
{
#if MIMALLOC_ENABLED
	// A tag of its own on mobile, where the resident memory census measures mimalloc's pages (it is not enabled on Mac).
	mi_option_set(mi_option_os_tag, PLATFORM_DESKTOP ? MmapTagValueBinnedAllocFromOS : MmapTagValueMimalloc);
#endif
}

void FApplePlatformMemory::Init()
{
	// Only allow this method to be called once
	{
		static bool bInitDone = false;
		if (bInitDone)
			return;
		bInitDone = true;
	}

	FGenericPlatformMemory::Init();
    
	LLM(AppleLLM::Initialise());

#if APPLE_SUPPORT_MALLOC_ZONE_PROXY
	LLM_IF_ENABLED(AppleMZO::InstallMallocZoneProxy());
#endif // APPLE_SUPPORT_MALLOC_ZONE_PROXY

	// Following Windows' lead on disabling program size. The default implementation
	// of program size (in FLLMGlobals::InitializeProgramSize) right now is 
	// FPlatformMemoryStats::TotalPhysical - FPlatformMemoryStats::AvailablePhysical.
	// Unless we are running in an environment primarily designed around one process,
	// this is incorrect as both of these numbers are system-level stats and could include
	// memory taken up by other processes. On mobile, the resident memory census attributes these pages by owner, so the
	// startup footprint would count them twice.
	LLM(FLowLevelMemTracker::Get().SetProgramSize(0));
	
	const FPlatformMemoryConstants& MemoryConstants = FPlatformMemory::GetConstants();
	UE_LOGF(LogInit, Log, "Memory total: Physical=%.1fGB (%dGB approx) Pagefile=%.1fGB Virtual=%.1fGB",
	   float(static_cast<double>(MemoryConstants.TotalPhysical)/1024.0/1024.0/1024.0),
	   MemoryConstants.TotalPhysicalGB,
	   float(static_cast<double>(MemoryConstants.TotalVirtual-MemoryConstants.TotalPhysical)/1024.0/1024.0/1024.0),
	   float(static_cast<double>(MemoryConstants.TotalVirtual)/1024.0/1024.0/1024.0) );
	
}

#ifndef UE_APPLE_USE_MIMALLOC_MIN_FREE_RAM_MB
#	define UE_APPLE_USE_MIMALLOC_MIN_FREE_RAM_MB 0
#endif

void SelectAllocatorToUse(const FPlatformMemoryStats& MemStats)
{
    // force Ansi allocator in particular cases
    if(getenv("UE4_FORCE_MALLOC_ANSI") != nullptr)
    {
		NSLog(@"UE4_FORCE_MALLOC_ANSI is set, using Ansi allocator.\n");
        FPlatformMemory::AllocatorToUse = FPlatformMemory::EMemoryAllocatorToUse::Ansi;
        return;
    }
    if (FORCE_ANSI_ALLOCATOR)
    {
		NSLog(@"FORCE_ANSI_ALLOCATOR defined, using Ansi allocator.\n");
		FPlatformMemory::AllocatorToUse = FPlatformMemory::EMemoryAllocatorToUse::Ansi;
        return;
    }
	if (!ENABLE_PGO_PROFILE && UE_APPLE_USE_MIMALLOC_MIN_FREE_RAM_MB && ((MemStats.AvailablePhysical / 1024 / 1024) >= UE_APPLE_USE_MIMALLOC_MIN_FREE_RAM_MB))
	{
		NSLog(@"Using mimalloc allocator.\n");
		FPlatformMemory::AllocatorToUse = FPlatformMemory::EMemoryAllocatorToUse::Mimalloc;
		return;
	}
	if (USE_MALLOC_BINNED3)
	{
		if (!FApplePlatformMemory::CanOverallocateVirtualMemory())
		{
			NSLog(@"MallocBinned3 requested but com.apple.developer.kernel.extended-virtual-addressing entitlement not found. Check your entitlements. Falling back to Ansi.\n");
			FPlatformMemory::AllocatorToUse = FPlatformMemory::EMemoryAllocatorToUse::Ansi;
			return;
		}

		NSLog(@"Using MallocBinned3 allocator.\n");
		FPlatformMemory::AllocatorToUse = FPlatformMemory::EMemoryAllocatorToUse::Binned3;
		return;
	}
    else if (USE_MALLOC_BINNED2)
    {
		NSLog(@"Using MallocBinned2 allocator.\n");
		FPlatformMemory::AllocatorToUse = FPlatformMemory::EMemoryAllocatorToUse::Binned2;
        return;
    }
    else
    {
		NSLog(@"Defaulting to Ansi allocator.\n");
		FPlatformMemory::AllocatorToUse = FPlatformMemory::EMemoryAllocatorToUse::Ansi;
        return;
    }
}

#if !defined(UE_APPLE_DISABLE_MALLOC_ROUTER)
#	define UE_APPLE_DISABLE_MALLOC_ROUTER 0
#endif

// We need to create this decorator to route any calls to delete if that pointer was allocated from the crt allocator as some system libs mix allocator calls
template <class T>
struct FAppleMallocRouter final : public T
{
#if !UE_APPLE_DISABLE_MALLOC_ROUTER
	virtual void* Realloc(void* Ptr, SIZE_T NewSize, uint32 Alignment) override
	{
		if (Ptr && FPlatformMemory::PtrIsOSMalloc(Ptr))
		{
			return ::realloc(Ptr, NewSize);
		}

		return T::Realloc(Ptr, NewSize, Alignment);
	}

	virtual void* TryRealloc(void* Ptr, SIZE_T NewSize, uint32 Alignment) override
	{
		if (Ptr && FPlatformMemory::PtrIsOSMalloc(Ptr))
		{
			return ::realloc(Ptr, NewSize);
		}

		return T::TryRealloc(Ptr, NewSize, Alignment);
	}

	virtual void Free(void* Ptr) override
	{
		if (Ptr && FPlatformMemory::PtrIsOSMalloc(Ptr))
		{
			::free(Ptr);
		}
		else
		{
			T::Free(Ptr);
		}
	}
#endif
};

FMalloc* FApplePlatformMemory::BaseAllocator()
{
	static FMalloc* Instance = nullptr;
	if (Instance != nullptr)
	{
		return Instance;
	}

	const FPlatformMemoryStats MemStats = FApplePlatformMemory::GetStats();
	FPlatformMemory::ProgramSize = MemStats.UsedPhysical;

	SelectAllocatorToUse(MemStats);
    
    switch (AllocatorToUse)
    {
        case EMemoryAllocatorToUse::Ansi:
        {
            Instance = new FMallocAnsi();
            break;
        }

		case EMemoryAllocatorToUse::Mimalloc:
		{
			Instance = new FAppleMallocRouter<FMallocMimalloc>();
			break;
		}

		case EMemoryAllocatorToUse::Binned3:
		{
			Instance = new FAppleMallocRouter<FMallocBinned3>();
			break;
		}

        case EMemoryAllocatorToUse::Binned2:
        {
            Instance = new FAppleMallocRouter<FMallocBinned2>();
            break;
        }

        default:    // intentional fall-through
        case EMemoryAllocatorToUse::Binned:
        {
            // get free memory
			vm_statistics64 Stats{};
            mach_msg_type_number_t StatsSize = HOST_VM_INFO64_COUNT;
            host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info_t)&Stats, &StatsSize);
            // 1 << FMath::CeilLogTwo(MemoryConstants.TotalPhysical) should really be FMath::RoundUpToPowerOfTwo,
            // but that overflows to 0 when MemoryConstants.TotalPhysical is close to 4GB, since CeilLogTwo returns 32
            // this then causes the MemoryLimit to be 0 and crashing the app
            uint64 MemoryLimit = FMath::Min<uint64>( uint64(1) << FMath::CeilLogTwo((Stats.free_count + Stats.inactive_count) * GetConstants().PageSize), 0x100000000);

            // [RCL] 2017-03-06 FIXME: perhaps BinnedPageSize should be used here, but leaving this change to the Mac platform owner.
            Instance = new FMallocBinned((uint32)(GetConstants().PageSize&MAX_uint32), MemoryLimit);
        }
    }
	return Instance;
}

#if ENABLE_LOW_LEVEL_MEM_TRACKER && !PLATFORM_DESKTOP
// The last TASK_VM_INFO read by GetStats, reused by the LLM tick (which calls GetStats first) instead of a second query.
static UE::FMutex GLastTaskVMInfoMutex;
static task_vm_info_data_t GLastTaskVMInfo{};
static mach_msg_type_number_t GLastTaskVMInfoCount = 0;
#endif

FPlatformMemoryStats FApplePlatformMemory::GetStats()
{
	const FPlatformMemoryConstants& MemoryConstants = FPlatformMemory::GetConstants();
	static FPlatformMemoryStats MemoryStats;
	
	// Gather platform memory stats for the host and the specific process.
	vm_statistics64 Stats{};
	task_vm_info ProcessStats{};
	mach_msg_type_number_t StatsSize = HOST_VM_INFO64_COUNT;
	mach_msg_type_number_t ProcessStatsSize = TASK_VM_INFO_COUNT;
	FMemory::Memset(&Stats, 0, sizeof(Stats));
	if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info_t)&Stats, &StatsSize))
	{
		UE_LOGF(LogTemp, Warning, "Failed to fetch vm statistics");
	}
	if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&ProcessStats, &ProcessStatsSize))
	{
		UE_LOGF(LogTemp, Warning, "Failed to fetch task-level vm statistics");
	}
#if ENABLE_LOW_LEVEL_MEM_TRACKER && !PLATFORM_DESKTOP
	else
	{
		UE::TUniqueLock Lock(GLastTaskVMInfoMutex);
		GLastTaskVMInfo = ProcessStats;
		GLastTaskVMInfoCount = ProcessStatsSize;
	}
#endif

	uint64_t FreeMem = 0;
#if PLATFORM_IOS
	FreeMem = os_proc_available_memory();
#else
    FreeMem = (Stats.free_count + Stats.inactive_count) * MemoryConstants.PageSize;
#endif

	MemoryStats.AvailablePhysical = FreeMem;

	// Calculate the number of available free pages on iOS/macOS. Apple considers "inactive_count" pages
	// as pages that the app says it doesn't need anymore and can be recycled/freed, but could be reactivated 
	// if the app does request those resources again.  Apple tries to maximize use of memory and 
	// considers "free" pages a waste of resources.
	MemoryStats.AvailableVirtual = (Stats.free_count + Stats.inactive_count) * MemoryConstants.PageSize;
	
	struct rusage_info_v5 rusage_payload;
		 
	int ret = proc_pid_rusage(getpid(),
							  RUSAGE_INFO_V5, // I.e., new RUSAGE_INFO_V5 as RUSAGE_INFO_V6 is unsupported on iOS 15.
							  (rusage_info_t *)&rusage_payload);
	NSCAssert(ret == 0, @"Could not get rusage: %i.", errno); // Look up in `man errno`.
			
	MemoryStats.UsedPhysical = rusage_payload.ri_phys_footprint;

	if(MemoryStats.UsedPhysical > MemoryStats.PeakUsedPhysical)
	{
		MemoryStats.PeakUsedPhysical = MemoryStats.UsedPhysical;
	}

	MemoryStats.UsedVirtual = ProcessStats.virtual_size;
	if(MemoryStats.UsedVirtual > MemoryStats.PeakUsedVirtual)
	{
		MemoryStats.PeakUsedVirtual = MemoryStats.UsedVirtual;
	}
	
	return MemoryStats;
}

const FPlatformMemoryConstants& FApplePlatformMemory::GetConstants()
{
	static FPlatformMemoryConstants MemoryConstants;
	
	if( MemoryConstants.TotalPhysical == 0 )
	{
		// Gather platform memory constants.
		int64 AvailablePhysical = 0;
		
#if PLATFORM_IOS && !WITH_IOS_SIMULATOR
		AvailablePhysical = os_proc_available_memory();
#else
		int Mib[] = {CTL_HW, HW_MEMSIZE};
		size_t Length = sizeof(int64);
		sysctl(Mib, 2, &AvailablePhysical, &Length, NULL, 0);
#endif
		
		MemoryConstants.TotalPhysical = AvailablePhysical;
		MemoryConstants.TotalVirtual = AvailablePhysical;	// Calculate true value below, but default to physical if vmstats call fails 
		MemoryConstants.PageSize = (uint32)vm_page_size;
		MemoryConstants.OsAllocationGranularity = (uint32)vm_page_size;
		MemoryConstants.BinnedPageSize = FMath::Max((SIZE_T)65536, (SIZE_T)vm_page_size);
		
		// macOS reports the correct amount of physical memory, however iOS reports a lower amount of 
		// actual physical memory. To work around this, we add 1Gb - 1b so it will be truncated 
		// correctly and will not affect macOS
		MemoryConstants.TotalPhysicalGB = ([NSProcessInfo processInfo].physicalMemory + (1024*1024*1024 - 1)) / 1024 / 1024 / 1024;
		MemoryConstants.AddressLimit = FPlatformMath::RoundUpToPowerOfTwo64(MemoryConstants.TotalPhysical);

		// Calculate total and available Virtual Memory
		mach_port_t HostPort = mach_host_self();
		mach_msg_type_number_t HostSize = sizeof(vm_statistics64_data_t) / sizeof(integer_t);

		// verify that actual device pagesize matches defined size in vm_page_size.h
		vm_size_t PageSize = 0;
		host_page_size(HostPort, &PageSize);
		ensure(vm_page_size == PageSize);

		vm_statistics64_data_t vm_stat;
		if (host_statistics64(HostPort, HOST_VM_INFO64, (host_info_t)&vm_stat, &HostSize) != KERN_SUCCESS)
		{
			UE_LOGF(LogTemp, Warning, "Failed to fetch vm statistics");
			return MemoryConstants;
		}

		uint64 VMemUsed = (vm_stat.active_count +
						  vm_stat.inactive_count +
						  vm_stat.wire_count) *
						 PageSize;
		uint64 VMemFree = vm_stat.free_count * PageSize;
		uint64 VMemTotal = VMemUsed + VMemFree;

		MemoryConstants.TotalVirtual = VMemTotal;
	}
	
	return MemoryConstants;
}

uint64 FApplePlatformMemory::GetMemoryUsedFast()
{
	mach_task_basic_info_data_t TaskInfo;
	mach_msg_type_number_t TaskInfoCount = MACH_TASK_BASIC_INFO_COUNT;
	task_info( mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&TaskInfo, &TaskInfoCount );
	return TaskInfo.resident_size;
}

bool FApplePlatformMemory::PageProtect(void* const Ptr, const SIZE_T Size, const bool bCanRead, const bool bCanWrite)
{
	int32 ProtectMode;
	if (bCanRead && bCanWrite)
	{
		ProtectMode = PROT_READ | PROT_WRITE;
	}
	else if (bCanRead)
	{
		ProtectMode = PROT_READ;
	}
	else if (bCanWrite)
	{
		ProtectMode = PROT_WRITE;
	}
	else
	{
		ProtectMode = PROT_NONE;
	}
	return mprotect(Ptr, Size, static_cast<int32>(ProtectMode)) == 0;
}

#ifndef MALLOC_LEAKDETECTION
	#define MALLOC_LEAKDETECTION 0
#endif

// check bookkeeping info against the passed in parameters in Debug and Development (the latter only in games and servers. also, only if leak detection is disabled, otherwise things are very slow)
#define UE_PLATFORM_SANITY_CHECK_OS_ALLOCATIONS			(UE_BUILD_DEBUG || (UE_BUILD_DEVELOPMENT && (UE_GAME || UE_SERVER) && !MALLOC_LEAKDETECTION))

/** This structure is stored in the page after each OS allocation and checks that its properties are valid on Free. Should be less than the page size (4096 on all platforms we support) */
struct FOSAllocationDescriptor
{
	enum class MagicType : uint64
	{
		Marker = 0xd0c233ccf493dfb0
	};

	/** Magic that makes sure that we are not passed a pointer somewhere into the middle of the allocation (and/or the structure wasn't stomped). */
	MagicType	Magic;

	/** This should include the descriptor itself. */
	void*		PointerToUnmap;

	/** This should include the total size of allocation, so after unmapping it everything is gone, including the descriptor */
	SIZE_T		SizeToUnmap;

	/** Debug info that makes sure that the correct size is preserved. */
	SIZE_T		OriginalSizeAsPassed;
};

void* _Nullable FApplePlatformMemory::BinnedAllocFromOS(SIZE_T Size)
{
	// Binned2 requires allocations to be BinnedPageSize-aligned. Simple mmap() does not guarantee this for recommended BinnedPageSize (64KB).
#if USE_MALLOC_BINNED2
	static SIZE_T OSPageSize = FPlatformMemory::GetConstants().PageSize;
	// guard against someone not passing size in whole pages
	SIZE_T SizeInWholePages = (Size % OSPageSize) ? (Size + OSPageSize - (Size % OSPageSize)) : Size;
	void* Pointer = nullptr;

	// Binned expects OS allocations to be BinnedPageSize-aligned, and that page is at least 64KB. mmap() alone cannot do this, so carve out the needed chunks.
	const SIZE_T ExpectedAlignment = FPlatformMemory::GetConstants().BinnedPageSize;
	// Descriptor is only used if we're sanity checking. However, #ifdef'ing its use would make the code more fragile. Size needs to be at least one page.
#if UE_PLATFORM_SANITY_CHECK_OS_ALLOCATIONS
	const SIZE_T DescriptorSize = OSPageSize;
#else
	const SIZE_T DescriptorSize = 0;
#endif

	SIZE_T ActualSizeMapped = SizeInWholePages + ExpectedAlignment;

	// the remainder of the map will be used for the descriptor, if any.
	// we always allocate at least one page more than needed
	void* PointerWeGotFromMMap = MmapWithTag(nullptr, ActualSizeMapped, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, MmapTag::BinnedAllocFromOS, 0);
	// store these values, to unmap later

	Pointer = PointerWeGotFromMMap;
	if (Pointer == MAP_FAILED)
	{
		FPlatformMemory::OnOutOfMemory(ActualSizeMapped, ExpectedAlignment);
		// unreachable
	}

	SIZE_T Offset = (reinterpret_cast<SIZE_T>(Pointer) % ExpectedAlignment);

	// See if we need to unmap anything in the front. If the pointer happened to be aligned, we don't need to unmap anything.
	if (LIKELY(Offset != 0))
	{
		// figure out how much to unmap before the alignment.
		SIZE_T SizeToNextAlignedPointer = ExpectedAlignment - Offset;
		void* AlignedPointer = reinterpret_cast<void*>(reinterpret_cast<SIZE_T>(Pointer) + SizeToNextAlignedPointer);

		// unmap the part before
		if (munmap(Pointer, SizeToNextAlignedPointer) != 0)
		{
			FPlatformMemory::OnOutOfMemory(SizeToNextAlignedPointer, ExpectedAlignment);
			// unreachable
		}

		// account for reduced mmaped size
		ActualSizeMapped -= SizeToNextAlignedPointer;

		// now, make it appear as if we initially got the allocation right
		Pointer = AlignedPointer;
	}

	// at this point, Pointer is aligned at the expected alignment - either we lucked out on the initial allocation
	// or we already got rid of the extra memory that was allocated in the front.
	checkf((reinterpret_cast<SIZE_T>(Pointer) % ExpectedAlignment) == 0, TEXT("BinnedAllocFromOS(): Internal error: did not align the pointer as expected."));

	// Now unmap the tail only, if any, but leave just enough space for the descriptor
	void* TailPtr = reinterpret_cast<void*>(reinterpret_cast<SIZE_T>(Pointer) + SizeInWholePages + DescriptorSize);
	SSIZE_T TailSize = ActualSizeMapped - SizeInWholePages - DescriptorSize;

	if (LIKELY(TailSize > 0))
	{
		if (munmap(TailPtr, TailSize) != 0)
		{
			FPlatformMemory::OnOutOfMemory(TailSize, ExpectedAlignment);
			// unreachable
		}
	}

	// we're done with this allocation, fill in the descriptor with the info
	if (LIKELY(DescriptorSize > 0))
	{
		FOSAllocationDescriptor* AllocDescriptor = reinterpret_cast<FOSAllocationDescriptor*>(reinterpret_cast<SIZE_T>(Pointer) + Size);
		AllocDescriptor->Magic = FOSAllocationDescriptor::MagicType::Marker;
		AllocDescriptor->PointerToUnmap = Pointer;
		AllocDescriptor->SizeToUnmap = SizeInWholePages + DescriptorSize;
		AllocDescriptor->OriginalSizeAsPassed = Size;
	}

	LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Platform, Pointer, Size));
	return Pointer;
#else
	void* Ptr = MmapWithTag(nullptr, Size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, MmapTag::BinnedAllocFromOS, 0);
	if (Ptr == (void*)-1)
	{
		UE_LOGF(LogTemp, Warning, "mmap failure allocating %zu, error code: %d", Size, errno);
		Ptr = nullptr;
	}
	else
	{
		LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Platform, Ptr, Size));
	}
	return Ptr;
#endif // USE_MALLOC_BINNED2
}

void FApplePlatformMemory::BinnedFreeToOS(void* Ptr, SIZE_T Size)
{
	// Binned2 requires allocations to be BinnedPageSize-aligned. Simple mmap() does not guarantee this for recommended BinnedPageSize (64KB).
#if USE_MALLOC_BINNED2
	LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Platform, Ptr));
	// guard against someone not passing size in whole pages
	static SIZE_T OSPageSize = FPlatformMemory::GetConstants().PageSize;
	SIZE_T SizeInWholePages = (Size % OSPageSize) ? (Size + OSPageSize - (Size % OSPageSize)) : Size;

	#if (UE_PLATFORM_SANITY_CHECK_OS_ALLOCATIONS)
	{
		const SIZE_T DescriptorSize = OSPageSize;

		FOSAllocationDescriptor* AllocDescriptor = reinterpret_cast<FOSAllocationDescriptor*>(reinterpret_cast<SIZE_T>(Ptr) + Size);
		if (UNLIKELY(AllocDescriptor->Magic != FOSAllocationDescriptor::MagicType::Marker))
		{
			UE_LOGF(LogHAL, Fatal, "BinnedFreeToOS() has been passed an address %p (size %llu) not allocated through it.", Ptr, (uint64)Size);
			// unreachable
			return;
		}

		void* PointerToUnmap = AllocDescriptor->PointerToUnmap;
		SIZE_T SizeToUnmap = AllocDescriptor->SizeToUnmap;

		// this check only makes sense when we're not reducing number of maps, since the pointer will have to be different.
		if (UNLIKELY(PointerToUnmap != Ptr || SizeToUnmap != SizeInWholePages + DescriptorSize))
		{
			UE_LOGF(LogHAL, Fatal, "BinnedFreeToOS(): info mismatch: descriptor ptr: %p, size %llu, but our pointer is %p and size %llu.", PointerToUnmap, SizeToUnmap, AllocDescriptor, (uint64)(SizeInWholePages + DescriptorSize));
			// unreachable
			return;
		}

		if (UNLIKELY(AllocDescriptor->OriginalSizeAsPassed != Size))
		{
			UE_LOGF(LogHAL, Fatal, "BinnedFreeToOS(): info mismatch: descriptor original size %llu, our size is %llu for pointer %p", AllocDescriptor->OriginalSizeAsPassed, Size, Ptr);
			// unreachable
			return;
		}

		AllocDescriptor = nullptr;	// just so no one touches it

		if (UNLIKELY(munmap(PointerToUnmap, SizeToUnmap) != 0))
		{
			FPlatformMemory::OnOutOfMemory(SizeToUnmap, 0);
			// unreachable
		}
	}
	#else
	{
		if (UNLIKELY(munmap(Ptr, SizeInWholePages) != 0))
		{
			FPlatformMemory::OnOutOfMemory(SizeInWholePages, 0);
			// unreachable
		}
	}
	#endif
#else
	LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Platform, Ptr));
	if (munmap(Ptr, Size) != 0)
	{
		const int ErrNo = errno;
		UE_LOGF(LogHAL, Fatal, "munmap(addr=%p, len=%llu) failed with errno = %d (%s)", Ptr, Size,
			ErrNo, strerror(ErrNo));
	}
#endif // USE_MALLOC_BINNED2
}

bool FApplePlatformMemory::PtrIsOSMalloc( void* Ptr)
{
	return malloc_zone_from_ptr(Ptr) != nullptr;
}

bool FApplePlatformMemory::IsNanoMallocAvailable()
{
	return (NanoRegionStart != 0) && (NanoRegionEnd != 0);
}

bool FApplePlatformMemory::PtrIsFromNanoMalloc( void* Ptr)
{
	return IsNanoMallocAvailable() && ((uintptr_t) Ptr >= NanoRegionStart && (uintptr_t) Ptr < NanoRegionEnd);
}

size_t FApplePlatformMemory::FPlatformVirtualMemoryBlock::GetVirtualSizeAlignment()
{
	static SIZE_T OSPageSize = FPlatformMemory::GetConstants().PageSize;
	return OSPageSize;
}

size_t FApplePlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment()
{
	static SIZE_T OSPageSize = FPlatformMemory::GetConstants().PageSize;
	return OSPageSize;
}

FApplePlatformMemory::FPlatformVirtualMemoryBlock FApplePlatformMemory::FPlatformVirtualMemoryBlock::AllocateVirtual(size_t InSize, size_t InAlignment)
{
	FPlatformVirtualMemoryBlock Result;
	InSize = Align(InSize, GetVirtualSizeAlignment());
	Result.VMSizeDivVirtualSizeAlignment = InSize / GetVirtualSizeAlignment();
	size_t Alignment = FMath::Max(InAlignment, GetVirtualSizeAlignment());
	check(Alignment <= GetVirtualSizeAlignment());

	Result.Ptr = MmapWithTag(nullptr, Result.GetActualSize(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, MmapTag::AllocateVirtualMemoryBlock, 0);
	if (!LIKELY(Result.Ptr != MAP_FAILED))
	{
		FPlatformMemory::OnOutOfMemory(Result.GetActualSize(), InAlignment);
	}
	check(Result.Ptr && IsAligned(Result.Ptr, Alignment));
	return Result;
}



void FApplePlatformMemory::FPlatformVirtualMemoryBlock::FreeVirtual()
{
	if (Ptr)
	{
		check(GetActualSize() > 0);
		if (munmap(Ptr, GetActualSize()) != 0)
		{
			// we can ran out of VMAs here
			FPlatformMemory::OnOutOfMemory(GetActualSize(), 0);
			// unreachable
		}
		Ptr = nullptr;
		VMSizeDivVirtualSizeAlignment = 0;
	}
}

void FApplePlatformMemory::FPlatformVirtualMemoryBlock::Commit(size_t InOffset, size_t InSize)
{
	check(IsAligned(InOffset, GetCommitAlignment()) && IsAligned(InSize, GetCommitAlignment()));
	check(InOffset >= 0 && InSize >= 0 && InOffset + InSize <= GetActualSize() && Ptr);
	madvise(((uint8*)Ptr) + InOffset, InSize, MADV_FREE_REUSE);
}

void FApplePlatformMemory::FPlatformVirtualMemoryBlock::Decommit(size_t InOffset, size_t InSize)
{
	check(IsAligned(InOffset, GetCommitAlignment()) && IsAligned(InSize, GetCommitAlignment()));
	check(InOffset >= 0 && InSize >= 0 && InOffset + InSize <= GetActualSize() && Ptr);
	if (madvise(((uint8*)Ptr) + InOffset, InSize, MADV_FREE_REUSABLE) != 0)
	{
		// we can ran out of VMAs here too!
		FPlatformMemory::OnOutOfMemory(InSize, 0);
	}
}



/**
 * LLM uses these low level functions (LLMAlloc and LLMFree) to allocate memory. It grabs
 * the function pointers by calling FPlatformMemory::GetLLMAllocFunctions. If these functions
 * are not implemented GetLLMAllocFunctions should return false and LLM will be disabled.
 */

#if ENABLE_LOW_LEVEL_MEM_TRACKER

int64 LLMMallocTotal = 0;

void* LLMAlloc(size_t Size)
{
    void* Ptr = MmapWithTag(nullptr, Size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, MmapTag::LLMAlloc, 0);
	if (Ptr == MAP_FAILED)
	{
		const int ErrNo = errno;
		UE_LOGF(LogHAL, Error, "mmap(Size=%llu) failed with errno = %d (%s)", Size,
			ErrNo, strerror(ErrNo));
	}
	else
	{
		LLMMallocTotal += Size;
	}
    
    return Ptr;
}

void LLMFree(void* Addr, size_t Size)
{
    LLMMallocTotal -= Size;
    if (Addr != nullptr && munmap(Addr, Size) != 0)
    {
        const int ErrNo = errno;
        UE_LOGF(LogHAL, Fatal, "munmap(addr=%p, len=%llu) failed with errno = %d (%s)", Addr, Size,
               ErrNo, strerror(ErrNo));
    }
}

#endif

#if ENABLE_LOW_LEVEL_MEM_TRACKER && !PLATFORM_DESKTOP
// Wakes the measurement thread early: the interval changed, or the LLM tick resumed while the thread was parked.
static UE::FManualResetEvent GLLMResidencyWake;
static std::atomic<bool> GLLMResidencyParked{false};
static void OnLLMResidentQueryIntervalChanged(IConsoleVariable*)
{
	GLLMResidencyWake.Notify();
}
// Read by the measurement thread and by the LLM tick, which can run on the async loading thread.
static TAutoConsoleVariable<float> CVarLLMResidentQueryInterval(
	TEXT("LLM.Apple.ResidentQueryInterval"),
	2.0f,
	TEXT("Seconds between background VM-tag residency measurements that LLM compares against phys_footprint. Values below 0.5 are raised to 0.5; <= 0 disables them, and LLM then reports committed sizes."),
	FConsoleVariableDelegate::CreateStatic(&OnLLMResidentQueryIntervalChanged),
	ECVF_Default);

// Memory the OS allocates in the process outside any engine hook, measured from the VM map.
LLM_DEFINE_TAG(OSFootprint);
LLM_DEFINE_TAG(OSFootprint_ThreadStacks, "ThreadStacks", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_Untagged, "Untagged", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_PurgeableNonvolatile, "PurgeableNonvolatile", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_Other, "Other", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_SystemMalloc, "SystemMalloc", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_FileCopyOnWrite, "FileCopyOnWrite", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_SystemMallocUnused, "SystemMallocUnused", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_GraphicsDriver, "GraphicsDriver", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_Media, "Media", "OSFootprint");
LLM_DEFINE_TAG(OSFootprint_Neural, "Neural", "OSFootprint");
LLM_DEFINE_TAG(BinnedOSNonResident);

CSV_DEFINE_CATEGORY(LLMResidency, true);

struct FLLMResidencySample
{
	/** Generation the walk started in, and when it finished. */
	uint32 Generation = 0;
	double EndTimeSeconds = 0.0;
	int64 MimallocBytes = 0;
	/** mimalloc's committed bytes at walk start, or -1 without mimalloc. */
	int64 MimallocCommittedBytes = -1;
	int64 LLMAllocBytes = 0;
	/** BinnedAllocFromOS's mappings: billed bytes, and their mapped size. */
	int64 BinnedOSBytes = 0;
	int64 BinnedOSMappedBytes = 0;
	/** Billed bytes of virtual memory blocks (Binned3's pools, the persistent linear allocator, ...). */
	int64 VirtualBlockBytes = 0;
	/** phys_footprint less the graphics and purgeable ledgers, read at walk end (see GetLLMNonResidentBytes). */
	int64 CPULedgerBytes = 0;
	int64 ThreadStackBytes = 0;
	int64 UntaggedBytes = 0;
	int64 OSOtherBytes = 0;
	int64 SystemMallocBytes = 0;
	/** Private copies of file pages (e.g. written __DATA), which are billed. */
	int64 FileCopyOnWriteBytes = 0;
	double WalkMilliseconds = 0.0;
};

static bool IsSystemMallocTag(uint32 Tag)
{
	switch (Tag)
	{
	case VM_MEMORY_MALLOC:
	case VM_MEMORY_MALLOC_SMALL:
	case VM_MEMORY_MALLOC_LARGE:
	case VM_MEMORY_MALLOC_HUGE:
	case VM_MEMORY_SBRK:
	case VM_MEMORY_REALLOC:
	case VM_MEMORY_MALLOC_TINY:
	case VM_MEMORY_MALLOC_LARGE_REUSABLE:
	case VM_MEMORY_MALLOC_LARGE_REUSED:
	case VM_MEMORY_MALLOC_NANO:
	case VM_MEMORY_MALLOC_MEDIUM:
	case VM_MEMORY_MALLOC_PROB_GUARD:
		return true;
	default:
		return false;
	}
}

// Media and neural objects that count toward the footprint are billed to phys_footprint as well as to their tag ledger.
static int64 GetLLMMediaBytes(const task_vm_info_data_t& VMInfo)
{
	return static_cast<int64>(VMInfo.ledger_tag_media_footprint + VMInfo.ledger_tag_media_footprint_compressed);
}

static int64 GetLLMNeuralBytes(const task_vm_info_data_t& VMInfo)
{
	return static_cast<int64>(VMInfo.ledger_tag_neural_footprint + VMInfo.ledger_tag_neural_footprint_compressed);
}

/** The footprint outside the graphics, media, neural and purgeable ledgers: what the CPU-side owners in the walk are billed. */
static int64 GetLLMCPULedgerBytes(const task_vm_info_data_t& VMInfo)
{
	return static_cast<int64>(VMInfo.phys_footprint)
		- static_cast<int64>(VMInfo.ledger_tag_graphics_footprint + VMInfo.ledger_tag_graphics_footprint_compressed)
		- GetLLMMediaBytes(VMInfo)
		- GetLLMNeuralBytes(VMInfo)
		- static_cast<int64>(VMInfo.ledger_purgeable_nonvolatile + VMInfo.ledger_purgeable_novolatile_compressed);
}

/**
 * Estimated footprint-billed bytes by owner, from a VM map walk. Takes hundreds of milliseconds, so it only runs on the
 * measurement thread. Returns false if any part failed.
 */
static bool QueryLLMResidency(FLLMResidencySample& OutSample)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(QueryLLMResidency);
	FLLMResidencySample Sample;
	int64 CleanReusableBytes = 0;
	const double StartSeconds = FPlatformTime::Seconds();

#if MIMALLOC_ENABLED
	if (FPlatformMemory::AllocatorToUse == FPlatformMemory::EMemoryAllocatorToUse::Mimalloc)
	{
		Sample.MimallocCommittedBytes = FMallocMimalloc::GetLLMTrackedCommittedBytes();
	}
#endif

	const mach_port_t Task = mach_task_self();
	const int64 PageSize = static_cast<int64>(vm_page_size);
	const bool bWalked = FApplePlatformMemory::ForEachVMRegion(true, [&Sample, &CleanReusableBytes, Task, PageSize](uint64 Address, uint64 Size, const vm_region_submap_info_64& Info)
	{
		// Written pages of a copy-on-write file mapping are billed; dirtied plus compressed pages approximate them.
		if (Info.external_pager && Info.share_mode == SM_COW)
		{
			const int64 PrivateBytes = (static_cast<int64>(Info.pages_dirtied) + static_cast<int64>(Info.pages_swapped_out)) * PageSize;
			Sample.FileCopyOnWriteBytes += PrivateBytes;
		}
		else if (!Info.external_pager)
		{
			// Reusable pages are not billed; pages_reusable only counts clean ones (see the correction after the walk).
			// Clamped, so a region never takes bytes off its bucket.
			const int64 BilledBytes = FMath::Max<int64>(0, (static_cast<int64>(Info.pages_resident) - static_cast<int64>(Info.pages_reusable) + static_cast<int64>(Info.pages_swapped_out)) * PageSize);
			CleanReusableBytes += static_cast<int64>(Info.pages_reusable) * PageSize;
			// The engine's own tags and thread stacks are never purgeable, so only other regions need the purgeable-state query.
			switch (Info.user_tag)
			{
			case MmapTagValueMimalloc:
				Sample.MimallocBytes += BilledBytes;
				break;
			case MmapTagValueLLMAlloc:
				Sample.LLMAllocBytes += BilledBytes;
				break;
			case MmapTagValueBinnedAllocFromOS:
				Sample.BinnedOSBytes += BilledBytes;
				Sample.BinnedOSMappedBytes += static_cast<int64>(Size);
				break;
			case MmapTagValueAllocateVirtualMemoryBlock:
				Sample.VirtualBlockBytes += BilledBytes;
				break;
			case VM_MEMORY_STACK:
				Sample.ThreadStackBytes += BilledBytes;
				break;
			case VM_MEMORY_IOACCELERATOR:
			case VM_MEMORY_IOSURFACE:
				// Billed through the graphics and purgeable ledgers.
				break;
			default:
			{
				int PurgeableState = 0;
				if (vm_purgable_control(Task, static_cast<vm_address_t>(Address), VM_PURGABLE_GET_STATE, &PurgeableState) == KERN_SUCCESS)
				{
					// Billed through the purgeable ledgers.
				}
				else if (IsSystemMallocTag(Info.user_tag))
				{
					Sample.SystemMallocBytes += BilledBytes;
				}
				else if (Info.user_tag == 0)
				{
					Sample.UntaggedBytes += BilledBytes;
				}
				else
				{
					Sample.OSOtherBytes += BilledBytes;
				}
				break;
			}
			}
		}
	});
	if (!bWalked)
	{
		return false;
	}

	task_vm_info_data_t VMInfo{};
	mach_msg_type_number_t VMInfoCount = TASK_VM_INFO_COUNT;
	if (task_info(Task, TASK_VM_INFO, reinterpret_cast<task_info_t>(&VMInfo), &VMInfoCount) != KERN_SUCCESS || VMInfoCount < TASK_VM_INFO_REV3_COUNT)
	{
		return false;
	}
	Sample.CPULedgerBytes = GetLLMCPULedgerBytes(VMInfo);

	// A MADV_FREE_REUSABLE page written again without MADV_FREE_REUSE stays unbilled but reads as dirty, so it was counted
	// above. mimalloc reuses spans that way, so the task's reusable pages beyond the clean ones seen are taken off its bucket.
	if (Sample.MimallocCommittedBytes >= 0)
	{
		const int64 DirtyReusableBytes = FMath::Clamp<int64>(static_cast<int64>(VMInfo.reusable) - CleanReusableBytes, 0, Sample.MimallocBytes);
		Sample.MimallocBytes -= DirtyReusableBytes;
	}

	Sample.EndTimeSeconds = FPlatformTime::Seconds();
	Sample.WalkMilliseconds = (Sample.EndTimeSeconds - StartSeconds) * 1000.0;
	OutSample = Sample;
	return true;
}

// Published by the measurement thread, consumed by the LLM tick; guarded by GLLMResidencyMutex.
struct FLLMResidencyPublished
{
	FLLMResidencySample Sample;
	/** Bumped by each successful walk. */
	uint32 Sequence = 0;
	/** Failed walks since the last success; the measurement is dropped after three. */
	uint32 ConsecutiveFailures = 0;
};
static FLLMResidencyPublished GLLMResidencyPublished;
static UE::FMutex GLLMResidencyMutex;
// Bumped when measuring is disabled, so a walk already in flight is discarded.
static std::atomic<uint32> GLLMResidencyGeneration{0};
// When the LLM tick last asked for a measurement; the thread parks once ticks stop (e.g. LLM disabled at runtime).
static std::atomic<double> GLLMResidencyLastTickSeconds{0.0};

/** No measurement is used once it is this old; a hung thread would otherwise freeze the tags. */
static double GetLLMResidencyMaxAgeSeconds(float IntervalSeconds)
{
	return FMath::Max(120.0, 10.0 * IntervalSeconds);
}

/** The measurement interval in seconds, at least 0.5 (a walk takes hundreds of milliseconds); 0 means disabled. */
static float GetLLMResidentQueryInterval()
{
	const float IntervalSeconds = CVarLLMResidentQueryInterval.GetValueOnAnyThread();
	if (!FMath::IsFinite(IntervalSeconds) || IntervalSeconds <= 0.0f)
	{
		return 0.0f;
	}
	return FMath::Max(IntervalSeconds, 0.5f);
}

static void* _Nullable LLMResidencyThreadMain(void* _Nullable)
{
	pthread_setname_np("LLMResidency");
	while (true)
	{
		GLLMResidencyWake.Reset();
		const float IntervalSeconds = GetLLMResidentQueryInterval();
		const uint32 Generation = GLLMResidencyGeneration.load(std::memory_order_acquire);
		FLLMResidencySample Sample;
		const bool bTicking = FPlatformTime::Seconds() - GLLMResidencyLastTickSeconds.load(std::memory_order_relaxed) < GetLLMResidencyMaxAgeSeconds(IntervalSeconds);
		const bool bMeasure = IntervalSeconds > 0.0f && bTicking;
		if (bMeasure)
		{
			const bool bSucceeded = QueryLLMResidency(Sample);
			{
				UE::TUniqueLock Lock(GLLMResidencyMutex);
				if (bSucceeded)
				{
					Sample.Generation = Generation;
					GLLMResidencyPublished.Sample = Sample;
					++GLLMResidencyPublished.Sequence;
					GLLMResidencyPublished.ConsecutiveFailures = 0;
				}
				else
				{
					++GLLMResidencyPublished.ConsecutiveFailures;
				}
			}
			if (bSucceeded)
			{
				static bool bLoggedSlowWalk = false;
				if (!bLoggedSlowWalk && Sample.WalkMilliseconds > IntervalSeconds * 1000.0)
				{
					bLoggedSlowWalk = true;
					UE_LOGF(LogMemory, Warning, "LLM resident memory walk took %.0f ms, longer than LLM.Apple.ResidentQueryInterval (%.1f s)", Sample.WalkMilliseconds, IntervalSeconds);
				}
			}
		}
		if (bMeasure)
		{
			GLLMResidencyWake.WaitFor(UE::FMonotonicTimeSpan::FromSeconds(IntervalSeconds));
		}
		else
		{
			// Parked while measuring is disabled, or while the LLM tick is not asking for it.
			GLLMResidencyParked.store(true, std::memory_order_release);
			GLLMResidencyWake.Wait();
			GLLMResidencyParked.store(false, std::memory_order_relaxed);
		}
	}
}

/**
 * The measurement for this LLM tick, or nullptr. UpdateCustomLLMTags latches it (bLatchForTick); later calls in the
 * tick get the same one.
 */
static const FLLMResidencySample* _Nullable GetLLMResidencyForTick(bool bLatchForTick)
{
	struct FTickState
	{
		FLLMResidencySample Latest;
		const FLLMResidencySample* _Nullable TickResidency = nullptr;
		uint32 LastSequence = 0;
		bool bThreadCreateAttempted = false;
		bool bHasLatest = false;
		bool bWasEnabled = true;
	};
	static FTickState State;

	if (!bLatchForTick)
	{
		return State.TickResidency;
	}

	const float IntervalSeconds = GetLLMResidentQueryInterval();
	if (IntervalSeconds <= 0.0f)
	{
		if (State.bWasEnabled)
		{
			State.bWasEnabled = false;
			GLLMResidencyGeneration.fetch_add(1, std::memory_order_acq_rel);
		}
		State.bHasLatest = false;
		State.TickResidency = nullptr;
		return nullptr;
	}
	State.bWasEnabled = true;
	GLLMResidencyLastTickSeconds.store(FPlatformTime::Seconds(), std::memory_order_relaxed);

	if (!State.bThreadCreateAttempted)
	{
		State.bThreadCreateAttempted = true;
		// Raw pthread: UE's Apple threads set only a scheduling priority, not a QoS class, and this thread is detached
		// and never joined.
		pthread_attr_t Attributes;
		pthread_attr_init(&Attributes);
		pthread_attr_set_qos_class_np(&Attributes, QOS_CLASS_UTILITY, 0);
		pthread_attr_setdetachstate(&Attributes, PTHREAD_CREATE_DETACHED);
		pthread_t Thread;
		const int Result = pthread_create(&Thread, &Attributes, &LLMResidencyThreadMain, nullptr);
		pthread_attr_destroy(&Attributes);
		if (Result != 0)
		{
			UE_LOGF(LogMemory, Warning, "LLM resident memory thread could not start (error %d); LLM reports committed sizes", Result);
		}
	}
	else if (GLLMResidencyParked.load(std::memory_order_acquire))
	{
		GLLMResidencyWake.Notify();
	}

	uint32 Sequence = 0;
	uint32 ConsecutiveFailures = 0;
	{
		UE::TUniqueLock Lock(GLLMResidencyMutex);
		Sequence = GLLMResidencyPublished.Sequence;
		ConsecutiveFailures = GLLMResidencyPublished.ConsecutiveFailures;
		if (Sequence != State.LastSequence && GLLMResidencyPublished.Sample.Generation == GLLMResidencyGeneration.load(std::memory_order_acquire))
		{
			State.Latest = GLLMResidencyPublished.Sample;
			State.bHasLatest = true;
		}
	}
	State.LastSequence = Sequence;

	// A slow walk keeps the last measurement. Drop it after repeated failures, or if the thread looks hung.
	const double MaxAgeSeconds = GetLLMResidencyMaxAgeSeconds(IntervalSeconds);
	const double AgeSeconds = FPlatformTime::Seconds() - State.Latest.EndTimeSeconds;
	if (State.bHasLatest && (ConsecutiveFailures >= 3 || AgeSeconds > MaxAgeSeconds))
	{
		if (AgeSeconds > MaxAgeSeconds)
		{
			UE_LOGF(LogMemory, Warning, "LLM resident memory measurement is %.0f s old; dropping it", AgeSeconds);
		}
		State.bHasLatest = false;
	}
	State.TickResidency = State.bHasLatest ? &State.Latest : nullptr;
	return State.TickResidency;
}
#endif

bool FApplePlatformMemory::GetLLMNonResidentBytes(FLLMResidencyQuery& Query)
{
	// Mobile only: measured and tuned on iOS devices. Mac's total is phys_footprint too, so it has the same mismatch;
	// enabling this there is a follow-up.
#if ENABLE_LOW_LEVEL_MEM_TRACKER && !PLATFORM_DESKTOP
	// phys_footprint does not bill the engine's file mappings (ApplePlatformFile.cpp).
	Query.MMIONonResidentBytes = Query.MMIOTrackedBytes;

	const FLLMResidencySample* _Nullable Residency = GetLLMResidencyForTick(false);

	// Charges billed outside the VM walk, from the task's ledgers; set to zero without a current measurement.
	int64 PurgeableNonvolatileBytes = 0;
	int64 GraphicsBytes = 0;
	int64 MediaBytes = 0;
	int64 NeuralBytes = 0;
	// Change in CPU-billed memory since the walk. The heap is the only owner that moves at frame rate, so this is added
	// to its billed size below: the residual then has the time resolution of a tick, not of the walk interval.
	int64 HeapAgeDeltaBytes = 0;
	if (Residency != nullptr)
	{
		task_vm_info_data_t VMInfo{};
		mach_msg_type_number_t VMInfoCount = 0;
		{
			UE::TUniqueLock Lock(GLastTaskVMInfoMutex);
			VMInfo = GLastTaskVMInfo;
			VMInfoCount = GLastTaskVMInfoCount;
		}
		if (VMInfoCount >= TASK_VM_INFO_REV3_COUNT)
		{
			PurgeableNonvolatileBytes = static_cast<int64>(VMInfo.ledger_purgeable_nonvolatile + VMInfo.ledger_purgeable_novolatile_compressed);
			GraphicsBytes = static_cast<int64>(VMInfo.ledger_tag_graphics_footprint + VMInfo.ledger_tag_graphics_footprint_compressed);
			MediaBytes = GetLLMMediaBytes(VMInfo);
			NeuralBytes = GetLLMNeuralBytes(VMInfo);
			HeapAgeDeltaBytes = GetLLMCPULedgerBytes(VMInfo) - Residency->CPULedgerBytes;
		}
	}
	// The graphics ledger less what Metal registers (MetalLLM.cpp): resources as RHI on both trackers, and heaps as
	// System on Platform only.
	const int64 DefaultGraphicsDriverBytes = Residency != nullptr ? FMath::Max<int64>(0, GraphicsBytes - Query.PlatformRHIBytes) : 0;
	const int64 PlatformGraphicsDriverBytes = Residency != nullptr ? FMath::Max<int64>(0, GraphicsBytes - Query.PlatformRHIBytes - Query.PlatformSystemBytes) : 0;
	// System malloc pages the malloc zone proxy has no allocation for. Proxy only; zero with FMallocAnsi, which reports
	// its ::malloc memory itself.
	const bool bSystemMallocTracked = IsSystemMallocTrackedByLLM() && AllocatorToUse != EMemoryAllocatorToUse::Ansi;
	const int64 SystemMallocUnusedBytes = (Residency != nullptr && bSystemMallocTracked) ? FMath::Max<int64>(0, Residency->SystemMallocBytes - Query.DefaultSystemBytes) : 0;
	auto AddTagAmount = [&Query](
		const FLLMTagDeclaration& Tag,
		ELLMTracker Tracker,
		int64 Amount,
		bool bAddToTotal)
	{
		check(Query.NumTagAmounts < FLLMResidencyQuery::MaxTagAmounts);
		Query.TagAmounts[Query.NumTagAmounts++] = { &Tag, Tracker, Amount, bAddToTotal };
	};
	for (ELLMTracker Tracker : { ELLMTracker::Default, ELLMTracker::Platform })
	{
		AddTagAmount(LLMTagDeclaration_OSFootprint_PurgeableNonvolatile, Tracker, PurgeableNonvolatileBytes, true);
		AddTagAmount(LLMTagDeclaration_OSFootprint_Media, Tracker, MediaBytes, true);
		AddTagAmount(LLMTagDeclaration_OSFootprint_Neural, Tracker, NeuralBytes, true);
	}
	AddTagAmount(LLMTagDeclaration_OSFootprint_GraphicsDriver, ELLMTracker::Default, DefaultGraphicsDriverBytes, true);
	AddTagAmount(LLMTagDeclaration_OSFootprint_GraphicsDriver, ELLMTracker::Platform, PlatformGraphicsDriverBytes, true);
	// Default only: Platform has the whole system malloc census.
	AddTagAmount(LLMTagDeclaration_OSFootprint_SystemMallocUnused, ELLMTracker::Default, SystemMallocUnusedBytes, true);
	// BinnedAllocFromOS pages mapped but never touched. Its callers reach both trackers (directly, or via FMallocUnused),
	// so one amount on each removes it. Exception: the AssetRegistry's FNonBufferingReadOnlyArchive buffer is Platform
	// only, so Default can be over-corrected by any untouched part of it.
	const int64 BinnedOSNonResidentBytes = Residency != nullptr ? FMath::Max<int64>(0, Residency->BinnedOSMappedBytes - Residency->BinnedOSBytes) : 0;
	for (ELLMTracker Tracker : { ELLMTracker::Default, ELLMTracker::Platform })
	{
		AddTagAmount(LLMTagDeclaration_BinnedOSNonResident, Tracker, -BinnedOSNonResidentBytes, true);
	}

	if (Residency == nullptr)
	{
		return true;
	}
	CSV_CUSTOM_STAT(LLMResidency, WalkMs, static_cast<float>(Residency->WalkMilliseconds), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(LLMResidency, SampleAgeMs, static_cast<float>((FPlatformTime::Seconds() - Residency->EndTimeSeconds) * 1000.0), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(LLMResidency, HeapAgeDeltaMB, static_cast<float>(static_cast<double>(HeapAgeDeltaBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);

	// mimalloc has a tag of its own; Binned3's memory is all in virtual memory blocks and BinnedAllocFromOS mappings.
#if MIMALLOC_ENABLED
	const int64 MimallocCommittedBytes = (AllocatorToUse == EMemoryAllocatorToUse::Mimalloc) ? FMallocMimalloc::GetLLMTrackedCommittedBytes() : -1;
#else
	const int64 MimallocCommittedBytes = -1;
#endif
	bool bAllocatorCorrected = false;
	if (AllocatorToUse == EMemoryAllocatorToUse::Binned3)
	{
		// Binned3's Platform FMalloc is commits in virtual memory blocks plus BinnedAllocFromOS mappings; this takes the
		// block commits less what the blocks bill (signed). Assumes the only tag-240 mappings outside FMalloc are the
		// crash pools (subtracted here) and the AssetRegistry buffer above (not subtracted), and no large virtual memory
		// block user besides FMalloc (VirtualStackAllocator is unused on iOS).
		FLowLevelMemTracker& LowLevelMemTracker = FLowLevelMemTracker::Get();
		const int64 FMallocBytes = LowLevelMemTracker.GetTagAmountForTracker(ELLMTracker::Platform, ELLMTag::FMalloc);
		const int64 CrashPoolBytes = LowLevelMemTracker.GetTagAmountForTracker(ELLMTracker::Platform, ELLMTag::GenericPlatformMallocCrashPlatform);
		const int64 FMallocBinnedOSBytes = FMath::Max<int64>(0, Residency->BinnedOSMappedBytes - CrashPoolBytes);
		const int64 BlockResidentBytes = FMath::Max<int64>(0, Residency->VirtualBlockBytes + HeapAgeDeltaBytes);
		Query.AllocatorNonResidentBytes = FMallocBytes - FMallocBinnedOSBytes - BlockResidentBytes;
		bAllocatorCorrected = true;
	}
	else if (MimallocCommittedBytes >= 0 && Residency->MimallocCommittedBytes >= 0)
	{
		const int64 MimallocResidentBytes = FMath::Max<int64>(0, Residency->MimallocBytes + HeapAgeDeltaBytes);
		// Signed: reset pages can stay billed after leaving the committed count.
		Query.AllocatorNonResidentBytes = MimallocCommittedBytes - MimallocResidentBytes;
		bAllocatorCorrected = true;
	}
	Query.LLMNonResidentBytes = FMath::Max<int64>(0, Query.LLMMappedBytes - Residency->LLMAllocBytes);
	Query.bResidencyApplied = bAllocatorCorrected || AllocatorToUse == EMemoryAllocatorToUse::Ansi;
	return true;
#else
	return false;
#endif
}

void FApplePlatformMemory::UpdateCustomLLMTags()
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER && !PLATFORM_DESKTOP
	static bool bHasSetCensusTags = false;
	const FLLMResidencySample* _Nullable Residency = GetLLMResidencyForTick(true);
	if (Residency == nullptr && !bHasSetCensusTags)
	{
		return;
	}
	// Clear the tags, rather than freeze them, when there is no measurement.
	const FLLMResidencySample Census = Residency != nullptr ? *Residency : FLLMResidencySample();
	bHasSetCensusTags = Residency != nullptr;

	FLowLevelMemTracker& LowLevelMemTracker = FLowLevelMemTracker::Get();
	for (ELLMTracker Tracker : { ELLMTracker::Default, ELLMTracker::Platform })
	{
		LowLevelMemTracker.SetTagAmountForTracker(Tracker, LLM_TAG_NAME(OSFootprint_ThreadStacks), ELLMTagSet::None, Census.ThreadStackBytes, true);
		LowLevelMemTracker.SetTagAmountForTracker(Tracker, LLM_TAG_NAME(OSFootprint_Untagged), ELLMTagSet::None, Census.UntaggedBytes, true);
		LowLevelMemTracker.SetTagAmountForTracker(Tracker, LLM_TAG_NAME(OSFootprint_Other), ELLMTagSet::None, Census.OSOtherBytes, true);
		LowLevelMemTracker.SetTagAmountForTracker(Tracker, LLM_TAG_NAME(OSFootprint_FileCopyOnWrite), ELLMTagSet::None, Census.FileCopyOnWriteBytes, true);
	}
	// Platform only: Default sees these through the malloc zone proxy. FMallocAnsi already reports them on Platform.
	const int64 SystemMallocBytes = (AllocatorToUse == EMemoryAllocatorToUse::Ansi) ? 0 : Census.SystemMallocBytes;
	LowLevelMemTracker.SetTagAmountForTracker(ELLMTracker::Platform, LLM_TAG_NAME(OSFootprint_SystemMalloc), ELLMTagSet::None, SystemMallocBytes, true);
#endif
}

bool FApplePlatformMemory::ForEachVMRegion(bool bRecurseSubmaps, TFunctionRef<void(uint64 Address, uint64 Size, const vm_region_submap_info_64& Info)> Visitor)
{
	const mach_port_t Task = mach_task_self();
	vm_address_t Address = 0;
	natural_t RequestedDepth = 0;
	while (true)
	{
		vm_size_t Size = 0;
		natural_t Depth = RequestedDepth;
		vm_region_submap_info_64 Info{};
		mach_msg_type_number_t InfoCount = VM_REGION_SUBMAP_INFO_COUNT_64;
		const kern_return_t Result = vm_region_recurse_64(Task, &Address, &Size, &Depth, reinterpret_cast<vm_region_recurse_info_t>(&Info), &InfoCount);
		if (Result == KERN_INVALID_ADDRESS)
		{
			// Past the last region.
			return true;
		}
		if (Result != KERN_SUCCESS)
		{
			return false;
		}
		if (Info.is_submap && bRecurseSubmaps)
		{
			// Descend; the mappings inside are at the same address.
			++RequestedDepth;
			continue;
		}
		Visitor(Address, Size, Info);
		Address += Size;
		RequestedDepth = Depth;
	}
}

bool FApplePlatformMemory::IsSystemMallocTrackedByLLM()
{
#if APPLE_SUPPORT_MALLOC_ZONE_PROXY
	return AppleMZO::IsReportingToLLM();
#else
	return false;
#endif
}

bool FApplePlatformMemory::GetLLMAllocFunctions(void*_Nonnull(*_Nonnull&OutAllocFunction)(size_t), void(*_Nonnull&OutFreeFunction)(void*, size_t), int32& OutAlignment)
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER
    OutAllocFunction = LLMAlloc;
    OutFreeFunction = LLMFree;
    OutAlignment = vm_page_size;
    return true;
#else
    return false;
#endif
}

#if APPLE_SUPPORT_INSTRUMENTED_ALLOCS

#if USE_APPLE_SUPPORT_INSTRUMENTED_ALLOCS

// https://github.com/apple-oss-distributions/CF/blob/main/CFRuntime.c#L84-L92
enum class CFTraceEvent : int32_t
{
	ObjectRetained = 12,
	ObjectReleased = 13,
	Malloc = 16,
	_Free = 19,
	Zombie = 21,
	VMalloc = 23,
	_Free2 = 26, // ?
	Retain = 28,
	Released = 29,
	_Free3 = 30, // ?
};
extern "C" void __CFRecordAllocationEvent(int32_t CFTraceType, void* Ptr, int64_t Size, uint64_t Data, const char* Name);
extern "C" void __CFSetLastAllocationEventName(void* Ptr, const char* Name);

// https://github.com/apple-oss-distributions/libmalloc/blob/main/private/stack_logging.h#L71
enum class MallocLogger : uint32_t
{
	Free = 0,
	Generic = 1,
	Alloc = 2,
	Dealloc = 4,
	FlagZone = 8, // ?
	VMAlloc = 16,
	VMDealloc = 32,
	FlagCleared = 64, // ?
	FileMapOrSharedMem = 128
};
typedef void(FnMallocLogger)(uint32_t MallocLoggerType, uintptr_t Arg1, uintptr_t Arg2, uintptr_t Arg3, uintptr_t Result, uint32_t NumFramesToSkip);
extern "C" FnMallocLogger *malloc_logger;

void FApplePlatformMemory::OnLowLevelMemory_Alloc(void const* Pointer, uint64 Size, uint64 Tag)
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER
	const char* EventName = FLowLevelMemTracker::IsEnabled() ? LLMGetTagNameANSI((ELLMTag)Tag) : "UE";

	// mmap will already call logger internally
	// see https://github.com/apple-oss-distributions/xnu/blob/main/libsyscall/wrappers/unix03/mmap.c#L72
	if (Tag == (uint64)ELLMTracker::Platform)
	{
		__CFSetLastAllocationEventName((void*)Pointer, EventName);
		return;
	}
#else
	const char* EventName = "UE";
#endif // ENABLE_LOW_LEVEL_MEM_TRACKER

	if (malloc_logger)
	{
		malloc_logger((uint32_t)MallocLogger::Alloc, 0, (uintptr_t)Size, 0, (uintptr_t)Pointer, 0);
		__CFSetLastAllocationEventName((void*)Pointer, EventName);
	}
}

void FApplePlatformMemory::OnLowLevelMemory_Free(void const* Pointer, uint64 Size, uint64 Tag)
{
#if ENABLE_LOW_LEVEL_MEM_TRACKER
	// munmap will already call logger internally
	if (Tag == (uint64)ELLMTracker::Platform)
	{
		return;
	}
#endif // ENABLE_LOW_LEVEL_MEM_TRACKER

	if (malloc_logger)
	{
		malloc_logger((uint32_t)MallocLogger::Dealloc, 0, (uintptr_t)Pointer, 0, 0, 0);
	}
}

#else

void FApplePlatformMemory::OnLowLevelMemory_Alloc(void const* Pointer, uint64 Size, uint64 Tag)
{
}

void FApplePlatformMemory::OnLowLevelMemory_Free(void const* Pointer, uint64 Size, uint64 Tag)
{
}

#endif // USE_APPLE_SUPPORT_INSTRUMENTED_ALLOCS

#endif // APPLE_SUPPORT_INSTRUMENTED_ALLOCS

bool FApplePlatformMemory::CanOverallocateVirtualMemory()
{
#if PLATFORM_IOS || PLATFORM_TVOS
	static bool bHasExtendedVirtualAddressingEntitlement = FIOSPlatformMisc::IsEntitlementEnabled("com.apple.developer.kernel.extended-virtual-addressing");
	return bHasExtendedVirtualAddressingEntitlement;
#else
	return true;	// 64 bit Mac process can allocate ~18 exabytes of addressable space
#endif
}

NS_ASSUME_NONNULL_END
