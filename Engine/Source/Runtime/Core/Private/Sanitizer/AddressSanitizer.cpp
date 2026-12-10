// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sanitizer/AddressSanitizer.h"

#if USING_INSTRUMENTATION

#include "Sanitizer/SanitizerCommon.h"
#include "Sanitizer/AddressSanitizerPlatform.h"
#include "Sanitizer/Types.h"

#include "Instrumentation/Types.h"
#include "Instrumentation/Defines.h"
#include "Instrumentation/EntryPoints.h"
#include "Instrumentation/Containers.h"

#include "AutoRTFM/Defines.h"
#include "CoreTypes.h"
#include "Async/RecursiveMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/MemoryBase.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformStackWalk.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Math/VectorRegister.h"
#include "Misc/CString.h"
#include "Misc/Parse.h"
#include "Templates/Atomic.h"
#include "Templates/TypeCompatibleBytes.h"

#include <string.h>

DEFINE_LOG_CATEGORY_STATIC(LogAddressSanitizer, Log, All);

using namespace UE::Instrumentation;

namespace UE::Sanitizer::AddressSanitizer {

	static bool bRuntimeInitialized = false;

	// Can't be an atomic - unoptimized atomics can call back into instrumented functions and recurse.
	static volatile uint64 AddressSanitizerActive = 0;

	// Guards hooking/unhooking, which is not thread-safe.
	static UE::FRecursiveMutex Mutex;

	// ------------------------------------------------------------------------------
	// Shadow memory.
	//
	// 1 shadow byte describes one 8-byte granule, using the clang ASan encoding: 0 = all 8 bytes
	// addressable, 1-7 = only the first K bytes, negative = poison. The shadow for the whole application
	// address range is reserved by Platform::InitializePlatform and committed on demand, so untracked
	// memory (stacks, globals, foreign allocations) reads as addressable and can never false-positive.
	// Only the allocator proxy below ever writes poison.
	// ------------------------------------------------------------------------------

	static constexpr int8 ShadowHeapRedzone = (int8)0xfa;
	static constexpr int8 ShadowHeapFreed = (int8)0xfd;

	// Cached copies of Platform::GetShadowMemoryBase/Size, set during Initialize and never reset:
	// the allocator proxy outlives Shutdown and depends on the shadow to classify pointers.
	static UPTRINT ShadowMemoryBase = 0;
	static UPTRINT ShadowMemorySize = 0;

	static bool bFatalReports 					= true; 	// Fatal by default, -asannonfatal switches to log-and-continue.
	static volatile int64 ReportedErrorCount 	= 0;
	static thread_local bool bInErrorReport 	= false; 	// The log path runs instrumented code, so a report that trips a check while reporting would recurse forever.
	static int32 GAsanBreakOnError 				= 2; 		// Break into the debugger on a report: 0 = never, 1 = break once then disarm, 2 = always.

	// Only log each callstack in non-fatal mode once
	static CommonBase::FRWSpinLock ReportedSiteHashesLock;
	static TSet<uint32> ReportedSiteHashes;

	FORCEINLINE INSTRUMENTATION_FUNCTION_ATTRIBUTES int8* MemToShadow(UPTRINT Address)
	{
		return (int8*)(ShadowMemoryBase + (Address >> 3));
	}

	// Writes shadow for NumGranules 8-byte granules starting at a granule-aligned address.
	FORCEINLINE INSTRUMENTATION_FUNCTION_ATTRIBUTES void SetShadowGranules(UPTRINT GranuleAlignedAddress, UPTRINT NumGranules, int8 Value)
	{
		FMemory::Memset(MemToShadow(GranuleAlignedAddress), (uint8)Value, NumGranules);
	}

	// Alias-safe unaligned 8-byte shadow load that compiles to a single mov. Uses the builtin directly
	// because clang will not inline an instrumentable function (like UE's BitCast) into one marked
	// disable_sanitizer_instrumentation, which would leave a real call on this path.
	struct FShadowBytes8 { int8 Bytes[8]; };
	FORCEINLINE INSTRUMENTATION_FUNCTION_ATTRIBUTES uint64 LoadShadowWord(const int8* Shadow)
	{
		return __builtin_bit_cast(uint64, *(const FShadowBytes8*)Shadow);
	}

	// Cold scalar reference implementation of the range check and the only code that produces verdicts.
	// The wide screens in FindBadAddress only route ranges here: equivalence by construction, torn wide reads harmless.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCENOINLINE static UPTRINT FindBadAddressSlow(UPTRINT Address, uint64 Size)
	{
		UPTRINT FirstGranule = Address >> 3;
		UPTRINT LastGranule = (Address + Size - 1) >> 3;
		if (Size == 0 || Size > (1ull << 48) || LastGranule >= ShadowMemorySize)
		{
			return 0;
		}

		const int8* Shadow = (const int8*)(ShadowMemoryBase + FirstGranule);
		UPTRINT NumGranules = LastGranule - FirstGranule + 1;

		// First granule: the access may start mid-granule.
		int8 ShadowValue = Shadow[0];
		if (ShadowValue != 0)
		{
			uint64 StartOffset = Address & 7;
			uint64 EndOffset = (NumGranules == 1) ? ((Address + Size - 1) & 7) : 7;
			if (ShadowValue < 0 || (int64)EndOffset >= (int64)ShadowValue)
			{
				uint64 FirstBadOffset = (ShadowValue > 0 && (int64)StartOffset < (int64)ShadowValue) ? (uint64)ShadowValue : StartOffset;
				return (FirstGranule << 3) + FirstBadOffset;
			}
		}

		for (UPTRINT Granule = 1; Granule < NumGranules; ++Granule)
		{
			ShadowValue = Shadow[Granule];
			if (ShadowValue == 0)
			{
				continue;
			}

			uint64 EndOffset = (Granule == NumGranules - 1) ? ((Address + Size - 1) & 7) : 7;
			if (ShadowValue < 0 || (int64)EndOffset >= (int64)ShadowValue)
			{
				uint64 FirstBadOffset = (ShadowValue > 0) ? (uint64)ShadowValue : 0;
				return ((FirstGranule + Granule) << 3) + FirstBadOffset;
			}
		}

		return 0;
	}

	// Returns the address of the first inaccessible byte in [Address, Address + Size), or 0 if the whole range is addressable.
	//
	// A partial granule can never satisfy an access that continues past it, so every granule before the last
	// is addressable iff its shadow byte is zero: the head check is an all-zero test done with overlapping
	// wide loads. Only the last granule, where a partial prefix can legally end the access, is evaluated as
	// a single byte. Any nonzero sighting defers to FindBadAddressSlow.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static UPTRINT FindBadAddress(UPTRINT Address, uint64 Size)
	{
		UPTRINT FirstGranule = Address >> 3;
		UPTRINT LastGranule = (Address + Size - 1) >> 3;

		// Covers Size == 0, the pre-Initialize window (ShadowMemorySize == 0), nonsense sizes and
		// addresses outside the covered range (wild/kernel pointers fault at the real access instead).
		if (Size == 0 || Size > (1ull << 48) || LastGranule >= ShadowMemorySize)
		{
			return 0;
		}

		const int8* Shadow = (const int8*)(ShadowMemoryBase + FirstGranule);
		UPTRINT NumGranules = LastGranule - FirstGranule + 1;
		uint64 EndOffset = (Address + Size - 1) & 7;

		if (NumGranules == 1)
		{
			int8 ShadowValue = Shadow[0];
			if (LIKELY(ShadowValue == 0))
			{
				return 0;
			}

			if (ShadowValue > 0 && (int64)EndOffset < (int64)ShadowValue)
			{
				return 0;
			}

			uint64 StartOffset = Address & 7;
			return (FirstGranule << 3) + ((ShadowValue > 0 && (int64)StartOffset < (int64)ShadowValue) ? (uint64)ShadowValue : StartOffset);
		}

		UPTRINT HeadCount = NumGranules - 1;
		if (UNLIKELY(FirstGranule + 16 > ShadowMemorySize))
		{
			// The overlapping wide loads below could read past the end of the shadow reservation here.
			// Unreachable for real allocations.
			return FindBadAddressSlow(Address, Size);
		}

		if (HeadCount < 8)
		{
			if (UNLIKELY((LoadShadowWord(Shadow) & ((1ull << (HeadCount << 3)) - 1)) != 0))
			{
				return FindBadAddressSlow(Address, Size);
			}
		}
		else if (HeadCount < 16)
		{
			if (UNLIKELY((LoadShadowWord(Shadow) | LoadShadowWord(Shadow + HeadCount - 8)) != 0))
			{
				return FindBadAddressSlow(Address, Size);
			}
		}
		else
		{
			const VectorRegister4Int VectorZero = MakeVectorRegisterInt(0, 0, 0, 0);
			UPTRINT Granule = 0;
			for (; Granule + 16 <= HeadCount; Granule += 16)
			{
				VectorRegister4Int Chunk = VectorIntLoad(Shadow + Granule);
				if (UNLIKELY(VectorMaskBits(VectorCastIntToFloat(VectorIntCompareEQ(Chunk, VectorZero))) != 0xF))
				{
					return FindBadAddressSlow(Address, Size);
				}
			}

			if (Granule < HeadCount)
			{
				VectorRegister4Int Chunk = VectorIntLoad(Shadow + HeadCount - 16);
				if (UNLIKELY(VectorMaskBits(VectorCastIntToFloat(VectorIntCompareEQ(Chunk, VectorZero))) != 0xF))
				{
					return FindBadAddressSlow(Address, Size);
				}
			}
		}

		// Last granule: the only one where a partial prefix can legally end the access.
		int8 ShadowValue = Shadow[HeadCount];
		if (UNLIKELY(ShadowValue != 0))
		{
			if (ShadowValue < 0 || (int64)EndOffset >= (int64)ShadowValue)
			{
				return ((FirstGranule + HeadCount) << 3) + ((ShadowValue > 0) ? (uint64)ShadowValue : 0);
			}
		}

		return 0;
	}

	// ------------------------------------------------------------------------------
	// Heap block metadata.
	//
	// Inner block layout: [ left redzone >= 32 bytes | user data | right redzone ].
	// The last 32 bytes of the left redzone are the header. The user pointer stays aligned because
	// the left redzone is max(32, Alignment) and the inner block is allocated with that alignment.
	// ------------------------------------------------------------------------------

	struct FASanBlockHeader
	{
		// Magic and FreeStackId share the first 64-bit word so a free publishes both with one CAS.
		uint32 Magic;
		uint32 FreeStackId;
		uint64 RequestedSize;
		uint32 LeftRedzoneSize;
		uint32 AllocStackId;
		uint32 AllocThreadId;
		uint32 FreeThreadId;
	};
	static_assert(sizeof(FASanBlockHeader) == 32, "The block header must fit the minimum left redzone");
	static_assert(offsetof(FASanBlockHeader, Magic) == 0 && offsetof(FASanBlockHeader, FreeStackId) == 4, "Magic and FreeStackId must form the first 64-bit word");

	static constexpr uint32 BlockMagicAllocated = 0xA5A110C5u;
	static constexpr uint32 BlockMagicFreed = 0xA5F6EED1u;
	static constexpr uint64 RightRedzoneBytes = 16;
	static constexpr uint32 MinLeftRedzoneBytes = 32;
	static constexpr uint32 MaxLeftRedzoneBytes = 1u << 20;

	FORCEINLINE INSTRUMENTATION_FUNCTION_ATTRIBUTES uint64 GetBlockSpan(uint32 LeftRedzoneSize, uint64 RequestedSize)
	{
		return (uint64)LeftRedzoneSize + Platform::Align(RequestedSize, 8) + RightRedzoneBytes;
	}

	// Returns the header if the pointer is the user pointer of one of our blocks (live or quarantined).
	// Safe for arbitrary pointers: the shadow is consulted before any header byte is touched.
	// Allocations that predate the proxy install have untouched shadow and classify as foreign.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static FASanBlockHeader* TryGetBlockHeader(UPTRINT UserAddress)
	{
		// Our user pointers are always at least 32-aligned (the left redzone is a power of two >= 32).
		if (ShadowMemorySize == 0 || UserAddress < MinLeftRedzoneBytes || (UserAddress & 31) != 0)
		{
			return nullptr;
		}

		UPTRINT HeaderGranule = (UserAddress - sizeof(FASanBlockHeader)) >> 3;
		if (HeaderGranule + 3 >= ShadowMemorySize)
		{
			return nullptr;
		}

		const int8* Shadow = (const int8*)(ShadowMemoryBase + HeaderGranule);
		if (Shadow[0] != ShadowHeapRedzone || Shadow[1] != ShadowHeapRedzone || Shadow[2] != ShadowHeapRedzone || Shadow[3] != ShadowHeapRedzone)
		{
			return nullptr;
		}

		// The four granules before the pointer are redzone, so reading them as a header is safe.
		// The magic plus the left redzone sanity checks make a stray match astronomically unlikely.
		FASanBlockHeader* Header = (FASanBlockHeader*)(UserAddress - sizeof(FASanBlockHeader));
		if (Header->Magic != BlockMagicAllocated && Header->Magic != BlockMagicFreed)
		{
			return nullptr;
		}

		uint32 LeftRedzoneSize = Header->LeftRedzoneSize;
		if (LeftRedzoneSize < MinLeftRedzoneBytes || LeftRedzoneSize > MaxLeftRedzoneBytes || (LeftRedzoneSize & (LeftRedzoneSize - 1)) != 0)
		{
			return nullptr;
		}

		return Header;
	}

	// ------------------------------------------------------------------------------
	// Breadcrumb stack depot: hash-consed callstacks captured at alloc and free so reports can show
	// where a block was allocated and freed. The block header stores the ids. Published stacks are
	// never moved or freed, so the report path reads them without the lock.
	// ------------------------------------------------------------------------------

	// Captures allocation/free callstacks for error reports, disabled by -asannobreadcrumbs.
	static bool bBreadcrumbs = true;

	// Shadow call stack maintained by the FuncEntry/FuncExit hooks while breadcrumbs are on.
	// Capturing a breadcrumb is then a copy of the innermost entries: no unwind tables, and only
	// instrumented (user) frames appear since the allocator internals are instrumentation-disabled.
	struct FShadowCallStack
	{
		static constexpr uint32 Capacity = 192;

		// Total live call depth. Only the first Capacity frames are recorded, deeper calls just count.
		uint32 Depth = 0;
		void* Frames[Capacity];
	};
	static thread_local FShadowCallStack GShadowCallStack;

	// Per-thread memo of the last captured stack, to skip the locked lookup when a thread captures
	// the same stack repeatedly (the common allocation pattern).
	static thread_local uint64 GLastBreadcrumbHash = 0;
	static thread_local uint32 GLastBreadcrumbId = 0;

	class AUTORTFM_DISABLE FASanStackDepot
	{
	public:
		// Capture depth: with the shadow call stack the capture is a copy, so this is purely a
		// report-quality and depot-size knob.
		static constexpr uint32 MaxFrames = 12;

		// Captures the current callstack and returns its depot id, 0 if nothing was captured.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES uint32 CaptureStack()
		{
			void* Frames[MaxFrames];
			uint32 NumFrames = 0;

			// Copy the innermost recorded frames, innermost first to match the depot layout.
			// Past Capacity the innermost frames were only counted, so those stacks go to the OS walker
			// below instead of passing off outer frames as the capture site.
			const FShadowCallStack& ShadowStack = GShadowCallStack;
			uint32 Recorded = (ShadowStack.Depth <= FShadowCallStack::Capacity) ? ShadowStack.Depth : 0;
			while (NumFrames < MaxFrames && NumFrames < Recorded)
			{
				Frames[NumFrames] = ShadowStack.Frames[Recorded - 1 - NumFrames];
				NumFrames++;
			}

			if (NumFrames == 0)
			{
				// No usable shadow frames (OS threads, early boot, stacks deeper than Capacity): use the OS walker.
				NumFrames = Platform::CaptureStackBackTrace(0, MaxFrames, Frames);
				if (NumFrames == 0)
				{
					return 0;
				}
			}

			uint64 Hash = CityHash64((const char*)Frames, NumFrames * sizeof(void*));

			// Fast path: the same thread just captured this stack, so reuse its id without the lock.
			if (Hash == GLastBreadcrumbHash && GLastBreadcrumbId != 0)
			{
				return GLastBreadcrumbId;
			}

			{
				CommonBase::TReadScopeLock<CommonBase::FRWSpinLock> ScopeLock(Lock);
				if (const uint32* Id = HashToId.Find(Hash))
				{
					GLastBreadcrumbHash = Hash;
					GLastBreadcrumbId = *Id;
					return *Id;
				}
			}

			CommonBase::TWriteScopeLock<CommonBase::FRWSpinLock> ScopeLock(Lock);
			if (const uint32* Id = HashToId.Find(Hash))
			{
				GLastBreadcrumbHash = Hash;
				GLastBreadcrumbId = *Id;
				return *Id;
			}

			// Ids are 1-based so that 0 can mean "not recorded".
			uint32 Id = NumStacks + 1;
			uint32 ChunkIndex = NumStacks / StacksPerChunk;
			if (ChunkIndex >= MaxChunks)
			{
				return 0;
			}

			if (Chunks[ChunkIndex] == nullptr)
			{
				Chunks[ChunkIndex] = (FStack*)TInstrumentationSafeBaseAllocator::Realloc(nullptr, StacksPerChunk * sizeof(FStack), 0);
				if (Chunks[ChunkIndex] == nullptr)
				{
					// Out of memory: leave this stack unrecorded.
					return 0;
				}
			}

			FStack& Stack = Chunks[ChunkIndex][NumStacks % StacksPerChunk];
			Stack.NumFrames = NumFrames;
			FMemory::Memcpy(Stack.Frames, Frames, NumFrames * sizeof(void*));
			HashToId.Add(Hash, Id);

			// Publish last: GetStack rejects ids beyond NumStacks, so a stack is only readable once fully written.
			NumStacks = Id;
			GLastBreadcrumbHash = Hash;
			GLastBreadcrumbId = Id;
			return Id;
		}

		// Returns the recorded callstack in the outer-to-inner order FCallstackLocation expects.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FCallstackLocation GetStack(uint32 Id)
		{
			if (Id == 0 || Id > NumStacks)
			{
				return FCallstackLocation();
			}

			const FStack& Stack = Chunks[(Id - 1) / StacksPerChunk][(Id - 1) % StacksPerChunk];
			void* Reversed[MaxFrames];
			for (uint32 Index = 0; Index < Stack.NumFrames; ++Index)
			{
				Reversed[Index] = Stack.Frames[Stack.NumFrames - 1 - Index];
			}

			return FCallstackLocation(Reversed, Stack.NumFrames);
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void GetStats(uint64& OutStacks, uint64& OutBytes)
		{
			CommonBase::TReadScopeLock<CommonBase::FRWSpinLock> ScopeLock(Lock);
			OutStacks = NumStacks;
			uint64 NumChunks = ((uint64)NumStacks + StacksPerChunk - 1) / StacksPerChunk;
			OutBytes = NumChunks * StacksPerChunk * sizeof(FStack) + HashToId.GetAllocatedSize();
		}

	private:
		struct FStack
		{
			uint32 NumFrames;
			void* Frames[MaxFrames];
		};

		static constexpr uint32 StacksPerChunk = 2048;
		static constexpr uint32 MaxChunks = 8192;

		CommonBase::FRWSpinLock Lock;
		TSafeMap<uint64, uint32> HashToId;
		FStack* Chunks[MaxChunks] = {};
		volatile uint32 NumStacks = 0;
	};

	// Held in a union so the depot is never destructed: the allocator proxy outlives static destruction
	// and keeps capturing stacks for frees made by destructors that run after this file's own.
	union FASanStackDepotStorage
	{
		FASanStackDepot Depot;

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FASanStackDepotStorage() : Depot() {}
		INSTRUMENTATION_FUNCTION_ATTRIBUTES ~FASanStackDepotStorage() {}
	};

	static FASanStackDepotStorage GStackDepotStorage;
	static FASanStackDepot& GStackDepot = GStackDepotStorage.Depot;

	// ------------------------------------------------------------------------------
	// Error reporting.
	// ------------------------------------------------------------------------------

	// Captures the current callstack in the outer-to-inner order FCallstackLocation expects.
	// Deliberately skips nothing: inlining/tail calls in the report path make a fixed skip count swallow
	// the frame performing the bad access. Visible sanitizer frames at the top are the safe trade.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static FCallstackLocation CaptureReportCallstack()
	{
		void* Frames[32];
		uint16 NumFrames = Platform::CaptureStackBackTrace(0, 32, Frames);

		void* Reversed[32];
		for (uint16 Index = 0; Index < NumFrames; ++Index)
		{
			Reversed[Index] = Frames[NumFrames - 1 - Index];
		}

		return FCallstackLocation(Reversed, NumFrames);
	}

	// Returns whether this callstack has not been reported before (always true in fatal mode).
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static bool ShouldLogSite(const FCallstackLocation& Callstack)
	{
		bool bAlreadyReported = false;
		if (!bFatalReports)
		{
			CommonBase::TWriteScopeLock<CommonBase::FRWSpinLock> ScopeLock(ReportedSiteHashesLock);
			ReportedSiteHashes.Add(Callstack.GetHash(), &bAlreadyReported);
		}

		return !bAlreadyReported;
	}

	// Symbolizes and logs the callstack, formatted so Visual Studio can click through to source.
	// Symbol resolution is primed by InitStackWalking during Initialize, and GetFullLocation guards
	// against the oversubscription deadlock internally.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static void LogSymbolizedBacktrace(const FCallstackLocation& Callstack)
	{
		FFullLocation FullLocation = Callstack.GetFullLocation();
		FString Text = FullLocation.ToString();
		UE_LOGF(LogAddressSanitizer, Error, "%ls", *Text);

		// Also emit the raw report to the debugger output: no log prefixes, so file (line) stays clickable.
		if (Platform::IsDebuggerPresent())
		{
			FPlatformMisc::LowLevelOutputDebugStringf(TEXT("%s\n"), *Text);
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES static void BreakIntoDebuggerIfRequested()
	{
		if (GAsanBreakOnError != 0 && Platform::IsDebuggerPresent())
		{
			if (GAsanBreakOnError == 1)
			{
				GAsanBreakOnError = 0;
			}

			// The bad access (or free) is live a couple of frames up from here.
			PLATFORM_BREAK();
		}
	}

	// Logs where the block was allocated and, for freed blocks, where it was freed.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static void LogBlockBreadcrumbs(const FASanBlockHeader* Header)
	{
		if (Header->AllocStackId != 0)
		{
			UE_LOGF(LogAddressSanitizer, Error, "    block allocated by thread %u here:", Header->AllocThreadId);
			LogSymbolizedBacktrace(GStackDepot.GetStack(Header->AllocStackId));
		}

		if (Header->Magic == BlockMagicFreed && Header->FreeStackId != 0)
		{
			if (Header->FreeThreadId != 0)
			{
				UE_LOGF(LogAddressSanitizer, Error, "    block freed by thread %u here:", Header->FreeThreadId);
			}
			else
			{
				// A racing free stores its thread id right after publishing the freed state.
				UE_LOGF(LogAddressSanitizer, Error, "    block freed by another thread here:");
			}

			LogSymbolizedBacktrace(GStackDepot.GetStack(Header->FreeStackId));
		}
	}

	// Best-effort identification of the heap block an address belongs to by walking the shadow.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static FASanBlockHeader* TryFindNearbyBlock(UPTRINT BadAddress, UPTRINT& OutUserAddress)
	{
		constexpr UPTRINT MaxScanGranules = 16384;
		UPTRINT Granule = BadAddress >> 3;
		if (Granule >= ShadowMemorySize)
		{
			return nullptr;
		}

		int8 ShadowValue = *(int8*)(ShadowMemoryBase + Granule);
		if (ShadowValue == ShadowHeapFreed)
		{
			// Walk left over the freed user range to the first granule after its left redzone.
			UPTRINT Steps = 0;
			while (Granule > 0 && Steps++ < MaxScanGranules && *(int8*)(ShadowMemoryBase + Granule - 1) == ShadowHeapFreed)
			{
				--Granule;
			}

			OutUserAddress = Granule << 3;
			return TryGetBlockHeader(OutUserAddress);
		}

		if (ShadowValue == ShadowHeapRedzone)
		{
			// Could be the right redzone of the block on the left or the left redzone of the block on the
			// right. Resolve both neighbors and attribute the hit to the redzone that owns the address.
			UPTRINT RunEnd = Granule;
			UPTRINT Steps = 0;
			while (Steps++ < MaxScanGranules && RunEnd + 1 < ShadowMemorySize && *(int8*)(ShadowMemoryBase + RunEnd + 1) == ShadowHeapRedzone)
			{
				++RunEnd;
			}

			UPTRINT RunStart = Granule;
			Steps = 0;
			while (RunStart > 0 && Steps++ < MaxScanGranules && *(int8*)(ShadowMemoryBase + RunStart - 1) == ShadowHeapRedzone)
			{
				--RunStart;
			}

			// Left candidate: walk left over the preceding user range (live or freed) to its block start.
			FASanBlockHeader* LeftHeader = nullptr;
			UPTRINT LeftUserAddress = 0;
			if (RunStart > 0)
			{
				UPTRINT Cursor = RunStart - 1;
				int8 Interior = *(int8*)(ShadowMemoryBase + Cursor) == ShadowHeapFreed ? ShadowHeapFreed : (int8)0;
				Steps = 0;
				while (Cursor > 0 && Steps++ < MaxScanGranules && *(int8*)(ShadowMemoryBase + Cursor - 1) == Interior)
				{
					--Cursor;
				}

				LeftUserAddress = Cursor << 3;
				LeftHeader = TryGetBlockHeader(LeftUserAddress);
			}

			// The left block owns the first RightRedzoneBytes of the run, the rest belongs to the right
			// block. With no valid right block any hit in the run is an overflow off the left block.
			FASanBlockHeader* RightHeader = TryGetBlockHeader((RunEnd + 1) << 3);
			if (LeftHeader && (!RightHeader || BadAddress < LeftUserAddress + Platform::Align(LeftHeader->RequestedSize, 8) + RightRedzoneBytes))
			{
				OutUserAddress = LeftUserAddress;
				return LeftHeader;
			}

			OutUserAddress = (RunEnd + 1) << 3;
			return RightHeader;
		}

		if (ShadowValue > 0)
		{
			// Partial tail granule: the overflow tripped on the slack bytes after the end of a live block.
			// Walk left over its fully-addressable user granules to the left redzone boundary.
			// The scan cap bounds the walk if the zero shadow turns out to be untracked memory instead.
			UPTRINT Steps = 0;
			while (Granule > 0 && Steps++ < MaxScanGranules && *(int8*)(ShadowMemoryBase + Granule - 1) == 0)
			{
				--Granule;
			}

			if (Granule == 0 || *(int8*)(ShadowMemoryBase + Granule - 1) != ShadowHeapRedzone)
			{
				return nullptr;
			}

			OutUserAddress = Granule << 3;
			return TryGetBlockHeader(OutUserAddress);
		}

		return nullptr;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES static void ReportBadAccess(UPTRINT BadAddress, UPTRINT AccessAddress, uint64 AccessSize, bool bIsWrite)
	{
		if (bInErrorReport)
		{
			return;
		}

		bInErrorReport = true;
		FPlatformAtomics::InterlockedIncrement(&ReportedErrorCount);

		FCallstackLocation Callstack = CaptureReportCallstack();
		if (ShouldLogSite(Callstack))
		{
			int8 ShadowValue = ((BadAddress >> 3) < ShadowMemorySize) ? *MemToShadow(BadAddress) : 0;
			const char* Kind =
				ShadowValue == ShadowHeapFreed ? "heap-use-after-free" :
				ShadowValue == ShadowHeapRedzone ? "heap-buffer-overflow" :
				ShadowValue > 0 ? "heap-buffer-overflow" :
				"bad-access";

			// Resolve the block and copy its header before logging anything: the log path frees through
			// the proxy, which can evict the block from the quarantine and release its header.
			UPTRINT UserAddress = 0;
			FASanBlockHeader HeaderCopy = {};
			const FASanBlockHeader* Header = TryFindNearbyBlock(BadAddress, UserAddress);
			if (Header)
			{
				HeaderCopy = *Header;
				Header = &HeaderCopy;
			}

			UE_LOGF(LogAddressSanitizer, Error,
				"====== AddressSanitizer: %hs on %hs of size %llu at %p (first bad byte %p, shadow 0x%02x) ======",
				Kind, bIsWrite ? "write" : "read", (unsigned long long)AccessSize, (void*)AccessAddress, (void*)BadAddress, (uint8)ShadowValue);

			if (Header)
			{
				int64 Offset = (int64)(BadAddress - UserAddress);
				const char* Where = NULL;
				uint64 Distance = 0;
				if (Offset < 0)
				{
					Where = "to the left of";
					Distance = (uint64)(-Offset);
				}
				else if ((uint64)Offset >= Header->RequestedSize)
				{
					Where = "to the right of";
					Distance = (uint64)Offset - Header->RequestedSize;
				}
				else
				{
					Where = "inside";
					Distance = (uint64)Offset;
				}

				UE_LOGF(LogAddressSanitizer, Error,
					"    address is %llu bytes %hs the %llu-byte %hs block at %p",
					(unsigned long long)Distance, Where, (unsigned long long)Header->RequestedSize,
					Header->Magic == BlockMagicFreed ? "freed" : "live", (void*)UserAddress);
			}

			LogSymbolizedBacktrace(Callstack);

			if (Header)
			{
				LogBlockBreadcrumbs(Header);
			}

			BreakIntoDebuggerIfRequested();

			if (bFatalReports)
			{
				UE_LOGF(LogAddressSanitizer, Fatal,
					"AddressSanitizer: %hs on %hs of size %llu at %p (see log for details, -asannonfatal to continue instead)",
					Kind, bIsWrite ? "write" : "read", (unsigned long long)AccessSize, (void*)AccessAddress);
			}
		}

		bInErrorReport = false;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES static void ReportBadFree(UPTRINT UserAddress, const FASanBlockHeader* Header, const char* Operation)
	{
		if (bInErrorReport)
		{
			return;
		}

		bInErrorReport = true;
		FPlatformAtomics::InterlockedIncrement(&ReportedErrorCount);

		FCallstackLocation Callstack = CaptureReportCallstack();
		if (ShouldLogSite(Callstack))
		{
			// Report from a copy for the same reason as ReportBadAccess: logging can evict the block.
			const FASanBlockHeader HeaderCopy = *Header;

			UE_LOGF(LogAddressSanitizer, Error,
				"====== AddressSanitizer: %hs on %p (%llu-byte block already freed) ======",
				Operation, (void*)UserAddress, (unsigned long long)HeaderCopy.RequestedSize);

			LogSymbolizedBacktrace(Callstack);

			LogBlockBreadcrumbs(&HeaderCopy);

			BreakIntoDebuggerIfRequested();

			if (bFatalReports)
			{
				UE_LOGF(LogAddressSanitizer, Fatal,
					"AddressSanitizer: %hs on %p (see log for details, -asannonfatal to continue instead)",
					Operation, (void*)UserAddress);
			}
		}

		bInErrorReport = false;
	}

	// Out-of-line tail of the scalar access check, kept out of the handlers so their fast path stays
	// small for the icache. Simply re-derives the verdict with the full range semantics.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCENOINLINE static void SlowCheckAccess(UPTRINT Address, uint64 Size, bool bIsWrite)
	{
		UPTRINT BadAddress = FindBadAddress(Address, Size);
		if (BadAddress != 0)
		{
			ReportBadAccess(BadAddress, Address, Size, bIsWrite);
		}
	}

	// Scalar access fast path shared by the load/store/vptr/atomic handlers.
	// Decides the overwhelmingly common cases from the first granule's shadow byte alone:
	//  - shadow 0 and the access does not cross the granule: addressable
	//  - partial granule (1-7) and the access ends inside the valid prefix: addressable
	// Everything else (granule-crossing, poison, prefix overrun) goes to the slow path.
	FORCEINLINE INSTRUMENTATION_FUNCTION_ATTRIBUTES void CheckAccessFast(UPTRINT Address, uint32 Size, bool bIsWrite)
	{
		UPTRINT Granule = Address >> 3;
		// One bound covers the pre-Initialize window (ShadowMemorySize == 0) and wild/kernel pointers.
		// Only the first granule's shadow is ever read here, so the handler itself can never fault.
		if (UNLIKELY(Granule >= ShadowMemorySize))
		{
			return;
		}

		int8 ShadowValue = *(const int8*)(ShadowMemoryBase + Granule);
		uint64 Contained = (Address & 7) + Size;
		if (LIKELY(ShadowValue == 0))
		{
			if (LIKELY(Contained <= 8))
			{
				return;
			}
		}
		// The sign check must guard the cast: a sign-extended negative shadow byte would wave poisoned accesses through.
		else if (ShadowValue > 0 && Contained <= (uint64)ShadowValue)
		{
			return;
		}

		SlowCheckAccess(Address, Size, bIsWrite);
	}

} // UE::Sanitizer::AddressSanitizer

#define INSTRUMENTATION_ASAN_FUNCTION_PREFIX INSTRUMENTATION_FUNCTION_ATTRIBUTES CORE_API

namespace UE::Sanitizer::AddressSanitizer {

// ------------------------------------------------------------------------------
// Instrumentation handlers, hotpatched into the __Thunk__Instrument_* functions.
// Each one checks the shadow for the accessed range and reports when it hits poison.
// The atomic handlers must perform the real atomic op since the compiler replaced the original instruction.
// The handlers sit inside the namespace (extern "C" keeps the unmangled names) rather than relying
// on global using directives, which leak into the other sanitizer cpps in unity builds.
// ------------------------------------------------------------------------------
extern "C" {

	INSTRUMENTATION_ASAN_FUNCTION_PREFIX __attribute__((hot)) void __ASan__Instrument_Load(uint64 Address, uint32 Size)
	{
		CheckAccessFast((UPTRINT)Address, Size, false);
	}

	INSTRUMENTATION_ASAN_FUNCTION_PREFIX __attribute__((hot)) void __ASan__Instrument_Store(uint64 Address, uint32 Size)
	{
		CheckAccessFast((UPTRINT)Address, Size, true);
	}

	INSTRUMENTATION_ASAN_FUNCTION_PREFIX void __ASan__Instrument_LoadRange(uint64 Address, uint32 Size)
	{
		UPTRINT BadAddress = FindBadAddress((UPTRINT)Address, Size);
		if (UNLIKELY(BadAddress != 0))
		{
			ReportBadAccess(BadAddress, (UPTRINT)Address, Size, false);
		}
	}

	INSTRUMENTATION_ASAN_FUNCTION_PREFIX void __ASan__Instrument_StoreRange(uint64 Address, uint32 Size)
	{
		UPTRINT BadAddress = FindBadAddress((UPTRINT)Address, Size);
		if (UNLIKELY(BadAddress != 0))
		{
			ReportBadAccess(BadAddress, (UPTRINT)Address, Size, true);
		}
	}

	INSTRUMENTATION_ASAN_FUNCTION_PREFIX void __ASan__Instrument_VPtr_Load(void** Address)
	{
		CheckAccessFast((UPTRINT)Address, sizeof(void*), false);
	}

	INSTRUMENTATION_ASAN_FUNCTION_PREFIX void __ASan__Instrument_VPtr_Store(void** Address, void* Value)
	{
		CheckAccessFast((UPTRINT)Address, sizeof(void*), true);
	}

	// Maintain the per-thread shadow call stack for breadcrumbs. Hooked only when breadcrumbs are on,
	// otherwise these stay RET-bypassed. Depth counts past Capacity so deep stacks stay balanced.
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX __attribute__((hot)) void __ASan__Instrument_FuncEntry(void* ReturnAddress)
	{
		FShadowCallStack& Stack = GShadowCallStack;
		if (Stack.Depth < FShadowCallStack::Capacity)
		{
			Stack.Frames[Stack.Depth] = ReturnAddress;
		}

		Stack.Depth++;
	}

	INSTRUMENTATION_ASAN_FUNCTION_PREFIX __attribute__((hot)) void __ASan__Instrument_FuncExit()
	{
		FShadowCallStack& Stack = GShadowCallStack;
		if (Stack.Depth > 0)
		{
			Stack.Depth--;
		}
	}

#define ASAN_CHECK_ATOMIC(Atomic, Type, bIsWrite) \
	CheckAccessFast((UPTRINT)(Atomic), sizeof(Type), bIsWrite);

#define ASAN_INSTRUMENT_LOAD_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicLoad_##Type(Type* Atomic, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, false) \
		return UE::Core::Private::Atomic::Load(Atomic); \
	}

#define ASAN_INSTRUMENT_STORE_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX void __ASan__Instrument_AtomicStore_##Type(Type* Atomic, Type Val, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		UE::Core::Private::Atomic::Store(Atomic, Val); \
	}

#define ASAN_INSTRUMENT_EXCHANGE_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicExchange_##Type(Type* Atomic, Type Val, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		return UE::Core::Private::Atomic::Exchange(Atomic, Val); \
	}

#define ASAN_INSTRUMENT_COMPARE_EXCHANGE_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicCompareExchange_##Type(Type* Atomic, Type* Expected, Type Val, FAtomicMemoryOrder SuccessMemoryOrder, FAtomicMemoryOrder FailureMemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		Type Ret = UE::Core::Private::Atomic::CompareExchange(Atomic, *Expected, Val); \
		if (Ret != *Expected) \
		{ \
			*Expected = Ret; \
		} \
		return Ret; \
	}

#define ASAN_INSTRUMENT_FETCHADD_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicFetchAdd_##Type(Type* Atomic, Type Val, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		return UE::Core::Private::Atomic::AddExchange(Atomic, Val); \
	}

#define ASAN_INSTRUMENT_FETCHSUB_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicFetchSub_##Type(Type* Atomic, Type Val, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		return UE::Core::Private::Atomic::SubExchange(Atomic, Val); \
	}

#define ASAN_INSTRUMENT_FETCHOR_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicFetchOr_##Type(Type* Atomic, Type Val, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		return UE::Core::Private::Atomic::OrExchange(Atomic, Val); \
	}

#define ASAN_INSTRUMENT_FETCHXOR_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicFetchXor_##Type(Type* Atomic, Type Val, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		return UE::Core::Private::Atomic::XorExchange(Atomic, Val); \
	}

#define ASAN_INSTRUMENT_FETCHAND_FUNC(Type) \
	INSTRUMENTATION_ASAN_FUNCTION_PREFIX Type __ASan__Instrument_AtomicFetchAnd_##Type(Type* Atomic, Type Val, FAtomicMemoryOrder MemoryOrder) \
	{ \
		ASAN_CHECK_ATOMIC(Atomic, Type, true) \
		return UE::Core::Private::Atomic::AndExchange(Atomic, Val); \
	}

	ASAN_INSTRUMENT_LOAD_FUNC(int8)
	ASAN_INSTRUMENT_LOAD_FUNC(int16)
	ASAN_INSTRUMENT_LOAD_FUNC(int32)
	ASAN_INSTRUMENT_LOAD_FUNC(int64)

	ASAN_INSTRUMENT_STORE_FUNC(int8)
	ASAN_INSTRUMENT_STORE_FUNC(int16)
	ASAN_INSTRUMENT_STORE_FUNC(int32)
	ASAN_INSTRUMENT_STORE_FUNC(int64)

	ASAN_INSTRUMENT_EXCHANGE_FUNC(int8)
	ASAN_INSTRUMENT_EXCHANGE_FUNC(int16)
	ASAN_INSTRUMENT_EXCHANGE_FUNC(int32)
	ASAN_INSTRUMENT_EXCHANGE_FUNC(int64)

	ASAN_INSTRUMENT_COMPARE_EXCHANGE_FUNC(int8)
	ASAN_INSTRUMENT_COMPARE_EXCHANGE_FUNC(int16)
	ASAN_INSTRUMENT_COMPARE_EXCHANGE_FUNC(int32)
	ASAN_INSTRUMENT_COMPARE_EXCHANGE_FUNC(int64)

	ASAN_INSTRUMENT_FETCHADD_FUNC(int8)
	ASAN_INSTRUMENT_FETCHADD_FUNC(int16)
	ASAN_INSTRUMENT_FETCHADD_FUNC(int32)
	ASAN_INSTRUMENT_FETCHADD_FUNC(int64)
	ASAN_INSTRUMENT_FETCHSUB_FUNC(int8)
	ASAN_INSTRUMENT_FETCHSUB_FUNC(int16)
	ASAN_INSTRUMENT_FETCHSUB_FUNC(int32)
	ASAN_INSTRUMENT_FETCHSUB_FUNC(int64)
	ASAN_INSTRUMENT_FETCHOR_FUNC(int8)
	ASAN_INSTRUMENT_FETCHOR_FUNC(int16)
	ASAN_INSTRUMENT_FETCHOR_FUNC(int32)
	ASAN_INSTRUMENT_FETCHOR_FUNC(int64)
	ASAN_INSTRUMENT_FETCHXOR_FUNC(int8)
	ASAN_INSTRUMENT_FETCHXOR_FUNC(int16)
	ASAN_INSTRUMENT_FETCHXOR_FUNC(int32)
	ASAN_INSTRUMENT_FETCHXOR_FUNC(int64)
	ASAN_INSTRUMENT_FETCHAND_FUNC(int8)
	ASAN_INSTRUMENT_FETCHAND_FUNC(int16)
	ASAN_INSTRUMENT_FETCHAND_FUNC(int32)
	ASAN_INSTRUMENT_FETCHAND_FUNC(int64)

#undef ASAN_INSTRUMENT_LOAD_FUNC
#undef ASAN_INSTRUMENT_STORE_FUNC
#undef ASAN_INSTRUMENT_EXCHANGE_FUNC
#undef ASAN_INSTRUMENT_COMPARE_EXCHANGE_FUNC
#undef ASAN_INSTRUMENT_FETCHADD_FUNC
#undef ASAN_INSTRUMENT_FETCHSUB_FUNC
#undef ASAN_INSTRUMENT_FETCHOR_FUNC
#undef ASAN_INSTRUMENT_FETCHXOR_FUNC
#undef ASAN_INSTRUMENT_FETCHAND_FUNC
#undef ASAN_CHECK_ATOMIC
}

// ------------------------------------------------------------------------------
// FMallocASan: proxy over the real allocator. Surrounds every allocation with poisoned redzones
// (heap buffer overflows) and routes freed blocks, poisoned, through a FIFO byte-budget quarantine
// (use-after-free, double-free). Poisoning is maintained unconditionally - only the checks toggle -
// so enabling checks mid-session is immediately correct.
//
// Installed once and never uninstalled: live blocks hand out pointers offset into the inner
// allocation, so Free must keep translating forever.
// ------------------------------------------------------------------------------
class AUTORTFM_DISABLE FMallocASan final : public FMalloc
{
private:
	FMalloc* InnerMalloc;

	struct FQuarantineEntry
	{
		UPTRINT Block;
		uint64 Span;
	};

	static constexpr int32 MaxEvictionsPerFree = 64;

	// FIFO ring of quarantined blocks.
	// Storage comes straight from the inner allocator so the bookkeeping never recurses into the proxy.
	FQuarantineEntry* QuarantineRing = nullptr;
	uint64 QuarantineCapacity = 0;
	uint64 QuarantineHead = 0;
	uint64 QuarantineCount = 0;
	uint64 QuarantineBytes = 0;
	uint64 QuarantineLimitBytes = 0;
	CommonBase::FRWSpinLock QuarantineLock;

public:
	SAFE_OPERATOR_NEW_DELETE();

	INSTRUMENTATION_FUNCTION_ATTRIBUTES explicit FMallocASan(FMalloc* InMalloc, uint64 InQuarantineLimitBytes)
		: InnerMalloc(InMalloc)
		, QuarantineLimitBytes(InQuarantineLimitBytes)
	{
		checkf(InnerMalloc, TEXT("FMallocASan is used without a valid malloc!"));
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void GetQuarantineStats(uint64& OutBytes, uint64& OutBlocks)
	{
		CommonBase::TReadScopeLock<CommonBase::FRWSpinLock> ScopeLock(QuarantineLock);
		OutBytes = QuarantineBytes;
		OutBlocks = QuarantineCount;
	}

	// ~ begin FMalloc interface

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void* Malloc(SIZE_T Size, uint32 Alignment) override
	{
		return MallocInternal(Size, Alignment, false);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void* TryMalloc(SIZE_T Size, uint32 Alignment) override
	{
		return MallocInternal(Size, Alignment, true);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void* Realloc(void* InPtr, SIZE_T NewSize, uint32 Alignment) override
	{
		return ReallocInternal(InPtr, NewSize, Alignment, false);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void* TryRealloc(void* InPtr, SIZE_T NewSize, uint32 Alignment) override
	{
		return ReallocInternal(InPtr, NewSize, Alignment, true);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void Free(void* InPtr) override
	{
		if (!InPtr)
		{
			return;
		}

		if (FASanBlockHeader* Header = TryGetBlockHeader((UPTRINT)InPtr))
		{
			FreeOurBlock(InPtr, Header);
		}
		else
		{
			// Allocated before the proxy was installed: no redzones, pass straight through.
			InnerMalloc->Free(InPtr);
		}
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual SIZE_T QuantizeSize(SIZE_T Count, uint32 Alignment) override
	{
		// Inner quantization can never be exposed to callers: writing into it would stomp the right redzone.
		return Count;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual bool GetAllocationSize(void* Ptr, SIZE_T& SizeOut) override
	{
		if (FASanBlockHeader* Header = TryGetBlockHeader((UPTRINT)Ptr))
		{
			// Report the requested size: callers may legally use every byte this returns, and the redzones are off limits.
			SizeOut = (SIZE_T)Header->RequestedSize;
			return true;
		}

		return InnerMalloc->GetAllocationSize(Ptr, SizeOut);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void InitializeStatsMetadata() override
	{
		InnerMalloc->InitializeStatsMetadata();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void UpdateStats() override
	{
		InnerMalloc->UpdateStats();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void GetAllocatorStats(FGenericMemoryStats& OutStats) override
	{
		InnerMalloc->GetAllocatorStats(OutStats);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void DumpAllocatorStats(class FOutputDevice& Ar) override
	{
		InnerMalloc->DumpAllocatorStats(Ar);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual bool IsInternallyThreadSafe() const override
	{
		return InnerMalloc->IsInternallyThreadSafe();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual bool ValidateHeap() override
	{
		return InnerMalloc->ValidateHeap();
	}

#if UE_ALLOW_EXEC_COMMANDS
	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual bool Exec(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override
	{
		return InnerMalloc->Exec(InWorld, Cmd, Ar);
	}
#endif // UE_ALLOW_EXEC_COMMANDS

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual const TCHAR* GetDescriptiveName() override
	{
		return InnerMalloc->GetDescriptiveName();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void Trim(bool bTrimThreadCaches) override
	{
		InnerMalloc->Trim(bTrimThreadCaches);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void SetupTLSCachesOnCurrentThread() override
	{
		InnerMalloc->SetupTLSCachesOnCurrentThread();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void MarkTLSCachesAsUsedOnCurrentThread() override
	{
		InnerMalloc->MarkTLSCachesAsUsedOnCurrentThread();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void MarkTLSCachesAsUnusedOnCurrentThread() override
	{
		InnerMalloc->MarkTLSCachesAsUnusedOnCurrentThread();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void ClearAndDisableTLSCachesOnCurrentThread() override
	{
		InnerMalloc->ClearAndDisableTLSCachesOnCurrentThread();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void OnMallocInitialized() override
	{
		InnerMalloc->OnMallocInitialized();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void OnPreFork() override
	{
		InnerMalloc->OnPreFork();
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES virtual void OnPostFork() override
	{
		InnerMalloc->OnPostFork();
	}

	// ~ end FMalloc interface

private:
	INSTRUMENTATION_FUNCTION_ATTRIBUTES static void PoisonNewBlock(UPTRINT Block, uint32 LeftRedzoneSize, uint64 RequestedSize)
	{
		UPTRINT User = Block + LeftRedzoneSize;

		// Left redzone (the left redzone size is always a multiple of 8).
		SetShadowGranules(Block, LeftRedzoneSize >> 3, ShadowHeapRedzone);

		// User range: full granules addressable, then the partial tail granule if any.
		uint64 FullGranules = RequestedSize >> 3;
		SetShadowGranules(User, FullGranules, 0);
		UPTRINT Cursor = User + (FullGranules << 3);
		uint8 PartialBytes = (uint8)(RequestedSize & 7);
		if (PartialBytes != 0)
		{
			*MemToShadow(Cursor) = (int8)PartialBytes;
			Cursor += 8;
		}

		// Right redzone up to the end of the span we sized for.
		UPTRINT BlockEnd = Block + GetBlockSpan(LeftRedzoneSize, RequestedSize);
		SetShadowGranules(Cursor, (BlockEnd - Cursor) >> 3, ShadowHeapRedzone);
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void* MallocInternal(SIZE_T Size, uint32 Alignment, bool bTryMalloc)
	{
		// The left redzone doubles as the alignment pad.
		uint32 LeftRedzoneSize = MinLeftRedzoneBytes;
		if (Alignment > LeftRedzoneSize)
		{
			LeftRedzoneSize = Alignment;
		}

		if (LeftRedzoneSize > MaxLeftRedzoneBytes || (uint64)Size > (1ull << 48))
		{
			// Degenerate request (huge alignment or absurd size): pass through unsanitized rather than risk span overflow.
			return bTryMalloc ? InnerMalloc->TryMalloc(Size, Alignment) : InnerMalloc->Malloc(Size, Alignment);
		}

		uint64 Span = GetBlockSpan(LeftRedzoneSize, Size);
		void* Block = bTryMalloc ? InnerMalloc->TryMalloc(Span, LeftRedzoneSize) : InnerMalloc->Malloc(Span, LeftRedzoneSize);
		uint8* User = nullptr;
		if (Block)
		{
			User = (uint8*)Block + LeftRedzoneSize;
			FASanBlockHeader* Header = (FASanBlockHeader*)(User - sizeof(FASanBlockHeader));
			Header->Magic = BlockMagicAllocated;
			Header->LeftRedzoneSize = LeftRedzoneSize;
			Header->RequestedSize = Size;
			Header->AllocStackId = bBreadcrumbs ? GStackDepot.CaptureStack() : 0;
			Header->FreeStackId = 0;
			Header->AllocThreadId = Platform::GetCurrentThreadId();
			Header->FreeThreadId = 0;

			PoisonNewBlock((UPTRINT)Block, LeftRedzoneSize, Size);
		}

		return User;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void* ReallocInternal(void* InPtr, SIZE_T NewSize, uint32 Alignment, bool bTryRealloc)
	{
		if (!InPtr)
		{
			return MallocInternal(NewSize, Alignment, bTryRealloc);
		}

		FASanBlockHeader* Header = TryGetBlockHeader((UPTRINT)InPtr);
		if (Header && Header->Magic == BlockMagicFreed)
		{
			ReportBadFree((UPTRINT)InPtr, Header, "realloc-after-free");
			return nullptr;
		}

		uint64 OldSize = 0;
		if (Header)
		{
			OldSize = Header->RequestedSize;
		}
		else
		{
			SIZE_T InnerSize = 0;
			InnerMalloc->GetAllocationSize(InPtr, InnerSize);
			OldSize = InnerSize;
		}

		if (NewSize == 0)
		{
			Free(InPtr);
			return nullptr;
		}

		// Always move so the old range goes through the quarantine and stale pointers are caught.
		void* NewPtr = MallocInternal(NewSize, Alignment, bTryRealloc);
		if (!NewPtr)
		{
			// TryRealloc contract: the original allocation stays valid on failure.
			return nullptr;
		}

		if (OldSize != 0)
		{
			FMemory::Memcpy(NewPtr, InPtr, (SIZE_T)(OldSize < (uint64)NewSize ? OldSize : (uint64)NewSize));
		}

		if (Header)
		{
			FreeOurBlock(InPtr, Header);
		}
		else
		{
			InnerMalloc->Free(InPtr);
		}

		return NewPtr;
	}

	INSTRUMENTATION_FUNCTION_ATTRIBUTES void FreeOurBlock(void* User, FASanBlockHeader* Header)
	{
		// Captured ahead of the CAS so the free site is published together with the freed state.
		uint32 FreeStackId = bBreadcrumbs ? GStackDepot.CaptureStack() : 0;

		// Arm the freed state exactly once: losing this CAS means a concurrent double-free. Magic and
		// FreeStackId are swapped as one word so a racing double-free report always finds the free site.
		const int64 AllocatedWord = (int64)BlockMagicAllocated;
		const int64 FreedWord = (int64)((uint64)BlockMagicFreed | ((uint64)FreeStackId << 32));
		if (FPlatformAtomics::InterlockedCompareExchange((volatile int64*)Header, FreedWord, AllocatedWord) != AllocatedWord)
		{
			ReportBadFree((UPTRINT)User, Header, "double-free");
			return;
		}

		Header->FreeThreadId = Platform::GetCurrentThreadId();

		uint32 LeftRedzoneSize = Header->LeftRedzoneSize;
		uint64 RequestedSize = Header->RequestedSize;
		UPTRINT Block = (UPTRINT)User - LeftRedzoneSize;
		uint64 Span = GetBlockSpan(LeftRedzoneSize, RequestedSize);

		// Poison the user range: every access reports use-after-free until the block leaves the quarantine.
		SetShadowGranules((UPTRINT)User, Platform::Align(RequestedSize, 8) >> 3, ShadowHeapFreed);

		FQuarantineEntry Evicted[MaxEvictionsPerFree];
		int32 NumEvicted = 0;
		{
			CommonBase::TWriteScopeLock<CommonBase::FRWSpinLock> ScopeLock(QuarantineLock);
			QuarantinePush(Block, Span);
			while (QuarantineBytes > QuarantineLimitBytes && QuarantineCount > 0 && NumEvicted < MaxEvictionsPerFree)
			{
				Evicted[NumEvicted++] = QuarantinePop();
			}
		}

		// Give evicted blocks back outside the lock.
		// Unpoison first: the inner allocator recycles the memory with any layout, and stale shadow would misfire.
		for (int32 Index = 0; Index < NumEvicted; ++Index)
		{
			SetShadowGranules(Evicted[Index].Block, Evicted[Index].Span >> 3, 0);
			InnerMalloc->Free((void*)Evicted[Index].Block);
		}
	}

	// Call under the quarantine write lock.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES void QuarantinePush(UPTRINT Block, uint64 Span)
	{
		if (QuarantineCount == QuarantineCapacity)
		{
			uint64 NewCapacity = QuarantineCapacity != 0 ? QuarantineCapacity * 2 : 1024;
			FQuarantineEntry* NewRing = (FQuarantineEntry*)InnerMalloc->Malloc(NewCapacity * sizeof(FQuarantineEntry), alignof(FQuarantineEntry));
			for (uint64 Index = 0; Index < QuarantineCount; ++Index)
			{
				NewRing[Index] = QuarantineRing[(QuarantineHead + Index) % QuarantineCapacity];
			}
			if (QuarantineRing)
			{
				InnerMalloc->Free(QuarantineRing);
			}

			QuarantineRing = NewRing;
			QuarantineCapacity = NewCapacity;
			QuarantineHead = 0;
		}

		QuarantineRing[(QuarantineHead + QuarantineCount) % QuarantineCapacity] = { Block, Span };
		QuarantineCount++;
		QuarantineBytes += Span;
	}

	// Call under the quarantine write lock.
	INSTRUMENTATION_FUNCTION_ATTRIBUTES FQuarantineEntry QuarantinePop()
	{
		FQuarantineEntry Entry = QuarantineRing[QuarantineHead];
		QuarantineHead = (QuarantineHead + 1) % QuarantineCapacity;
		QuarantineCount--;
		QuarantineBytes -= Entry.Span;
		return Entry;
	}
};

static FMallocASan* GMallocASan = nullptr;

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void InstallMallocProxy(uint64 QuarantineLimitBytes)
{
	while (true)
	{
		FMalloc* LocalGMalloc = UE::Private::GMalloc;
		FMallocASan* Proxy = new FMallocASan(LocalGMalloc, QuarantineLimitBytes);
		if (FPlatformAtomics::InterlockedCompareExchangePointer((void**)&UE::Private::GMalloc, Proxy, LocalGMalloc) == LocalGMalloc)
		{
			GMallocASan = Proxy;
			return;
		}

		delete Proxy;
	}
}

// ------------------------------------------------------------------------------
// Hotpatch tables.
// ------------------------------------------------------------------------------

// Atomics: prepared without RET bypass.
// When deactivated, the entry NOPs fall through into the default thunk body which performs the raw atomic op.
static TArray<TPair<void*, void*>> HotpatchInstrumentationFunctions;
// Hottest no-op thunks: RET-bypassed when checks are inactive.
static TArray<TPair<void*, void*>> HotpatchInstrumentationFunctionsFast;
// FuncEntry/FuncExit when breadcrumbs are on: hooked from Initialize to Shutdown whatever the checks
// toggle says. The proxy captures stacks while checks are off, and a shadow call stack that missed
// entries or exits no longer matches the real one.
static TArray<TPair<void*, void*>> BreadcrumbFunctions;
// FuncEntry/FuncExit when breadcrumbs are off: prepared with the RET bypass and never activated.
static TArray<TPair<void*, void*>> PermanentlyBypassedFunctions;

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void PopulateHotPatchFunctions()
{
	if (!HotpatchInstrumentationFunctions.IsEmpty())
	{
		return;
	}

	if (bBreadcrumbs)
	{
		// The shadow call stack needs every instrumented function entry and exit.
		BreadcrumbFunctions.Emplace(__Thunk__Instrument_FuncEntry, __ASan__Instrument_FuncEntry);
		BreadcrumbFunctions.Emplace(__Thunk__Instrument_FuncExit, __ASan__Instrument_FuncExit);
	}
	else
	{
		PermanentlyBypassedFunctions.Emplace(__Thunk__Instrument_FuncEntry, __ASan__Instrument_FuncEntry);
		PermanentlyBypassedFunctions.Emplace(__Thunk__Instrument_FuncExit, __ASan__Instrument_FuncExit);
	}

	HotpatchInstrumentationFunctionsFast.Emplace(__Thunk__Instrument_Store, __ASan__Instrument_Store);
	HotpatchInstrumentationFunctionsFast.Emplace(__Thunk__Instrument_Load, __ASan__Instrument_Load);
	HotpatchInstrumentationFunctionsFast.Emplace(__Thunk__Instrument_StoreRange, __ASan__Instrument_StoreRange);
	HotpatchInstrumentationFunctionsFast.Emplace(__Thunk__Instrument_LoadRange, __ASan__Instrument_LoadRange);
	HotpatchInstrumentationFunctionsFast.Emplace(__Thunk__Instrument_VPtr_Store, __ASan__Instrument_VPtr_Store);
	HotpatchInstrumentationFunctionsFast.Emplace(__Thunk__Instrument_VPtr_Load, __ASan__Instrument_VPtr_Load);

	// AnnotateHappensBefore/After thunks are left untouched: already no-ops with race detector semantics only.

#define ASAN_HOTPATCH_FUNC(Type) \
	HotpatchInstrumentationFunctions.Emplace(__Thunk__Instrument_AtomicLoad_##Type, __ASan__Instrument_AtomicLoad_##Type); \
	HotpatchInstrumentationFunctions.Emplace(__Thunk__Instrument_AtomicStore_##Type, __ASan__Instrument_AtomicStore_##Type); \
	HotpatchInstrumentationFunctions.Emplace(__Thunk__Instrument_AtomicExchange_##Type, __ASan__Instrument_AtomicExchange_##Type); \
	HotpatchInstrumentationFunctions.Emplace(__Thunk__Instrument_AtomicCompareExchange_##Type, __ASan__Instrument_AtomicCompareExchange_##Type);

#define ASAN_HOTPATCH_RMW_FUNC(Func, Type) \
	HotpatchInstrumentationFunctions.Emplace(__Thunk__Instrument_Atomic##Func##_##Type, __ASan__Instrument_Atomic##Func##_##Type);

	ASAN_HOTPATCH_FUNC(int8)
	ASAN_HOTPATCH_FUNC(int16)
	ASAN_HOTPATCH_FUNC(int32)
	ASAN_HOTPATCH_FUNC(int64)

	ASAN_HOTPATCH_RMW_FUNC(FetchAdd, int8)
	ASAN_HOTPATCH_RMW_FUNC(FetchAdd, int16)
	ASAN_HOTPATCH_RMW_FUNC(FetchAdd, int32)
	ASAN_HOTPATCH_RMW_FUNC(FetchAdd, int64)
	ASAN_HOTPATCH_RMW_FUNC(FetchSub, int8)
	ASAN_HOTPATCH_RMW_FUNC(FetchSub, int16)
	ASAN_HOTPATCH_RMW_FUNC(FetchSub, int32)
	ASAN_HOTPATCH_RMW_FUNC(FetchSub, int64)
	ASAN_HOTPATCH_RMW_FUNC(FetchOr, int8)
	ASAN_HOTPATCH_RMW_FUNC(FetchOr, int16)
	ASAN_HOTPATCH_RMW_FUNC(FetchOr, int32)
	ASAN_HOTPATCH_RMW_FUNC(FetchOr, int64)
	ASAN_HOTPATCH_RMW_FUNC(FetchXor, int8)
	ASAN_HOTPATCH_RMW_FUNC(FetchXor, int16)
	ASAN_HOTPATCH_RMW_FUNC(FetchXor, int32)
	ASAN_HOTPATCH_RMW_FUNC(FetchXor, int64)
	ASAN_HOTPATCH_RMW_FUNC(FetchAnd, int8)
	ASAN_HOTPATCH_RMW_FUNC(FetchAnd, int16)
	ASAN_HOTPATCH_RMW_FUNC(FetchAnd, int32)
	ASAN_HOTPATCH_RMW_FUNC(FetchAnd, int64)

#undef ASAN_HOTPATCH_FUNC
#undef ASAN_HOTPATCH_RMW_FUNC
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void PrepareHotPatchFunctions()
{
	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctions)
	{
		Platform::PrepareTrampoline(ThunkFn, DetouredFn, false /* bUseRETBypass */);
	}

	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctionsFast)
	{
		Platform::PrepareTrampoline(ThunkFn, DetouredFn, true /* bUseRETBypass */);
	}

	for (const auto [ThunkFn, DetouredFn] : BreadcrumbFunctions)
	{
		Platform::PrepareTrampoline(ThunkFn, DetouredFn, true /* bUseRETBypass */);
	}

	// Preparing with the RET bypass immediately places RETs at the thunk entry.
	// Since these are never activated, this is their permanent state.
	for (const auto [ThunkFn, DetouredFn] : PermanentlyBypassedFunctions)
	{
		Platform::PrepareTrampoline(ThunkFn, DetouredFn, true /* bUseRETBypass */);
	}

	Platform::FlushInstructionCache();
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void CleanupHotPatchFunctions()
{
	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctions)
	{
		Platform::CleanupTrampoline(ThunkFn);
	}

	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctionsFast)
	{
		Platform::CleanupTrampoline(ThunkFn);
	}

	for (const auto [ThunkFn, DetouredFn] : BreadcrumbFunctions)
	{
		Platform::CleanupTrampoline(ThunkFn);
	}

	for (const auto [ThunkFn, DetouredFn] : PermanentlyBypassedFunctions)
	{
		Platform::CleanupTrampoline(ThunkFn);
	}

	Platform::FlushInstructionCache();
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void HookInstrumentation()
{
	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctions)
	{
		Platform::ActivateTrampoline(ThunkFn);
	}

	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctionsFast)
	{
		Platform::ActivateTrampoline(ThunkFn);
	}

	Platform::FlushInstructionCache();
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void UnhookInstrumentation()
{
	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctions)
	{
		Platform::DeactivateTrampoline(ThunkFn, false /* bUseRETBypass */);
	}

	for (const auto [ThunkFn, DetouredFn] : HotpatchInstrumentationFunctionsFast)
	{
		Platform::DeactivateTrampoline(ThunkFn, true /* bUseRETBypass */);
	}

	Platform::FlushInstructionCache();
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void HookBreadcrumbs()
{
	for (const auto [ThunkFn, DetouredFn] : BreadcrumbFunctions)
	{
		Platform::ActivateTrampoline(ThunkFn);
	}

	Platform::FlushInstructionCache();
}

INSTRUMENTATION_FUNCTION_ATTRIBUTES static void UnhookBreadcrumbs()
{
	for (const auto [ThunkFn, DetouredFn] : BreadcrumbFunctions)
	{
		Platform::DeactivateTrampoline(ThunkFn, true /* bUseRETBypass */);
	}

	Platform::FlushInstructionCache();
}

// ------------------------------------------------------------------------------
// Public API.
// ------------------------------------------------------------------------------

INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES void DumpStats()
{
	uint64 QuarantineBytes = 0;
	uint64 QuarantineBlocks = 0;
	if (GMallocASan)
	{
		GMallocASan->GetQuarantineStats(QuarantineBytes, QuarantineBlocks);
	}

	uint64 BreadcrumbStacks = 0;
	uint64 BreadcrumbBytes = 0;
	GStackDepot.GetStats(BreadcrumbStacks, BreadcrumbBytes);

	UE_LOGF(LogAddressSanitizer, Log,
		"ASan stats: shadow committed=%llu KB, quarantine=%llu KB in %llu blocks, breadcrumbs=%llu stacks in %llu KB, reported errors=%lld",
		(unsigned long long)(Platform::GetShadowMemoryUsage() >> 10),
		(unsigned long long)(QuarantineBytes >> 10),
		(unsigned long long)QuarantineBlocks,
		(unsigned long long)BreadcrumbStacks,
		(unsigned long long)(BreadcrumbBytes >> 10),
		(long long)ReportedErrorCount);
}

INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES bool IsActive()
{
	return AddressSanitizerActive != 0;
}

INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES void ToggleAddressSanitizer(bool bEnable)
{
	UE::TUniqueLock ScopeLock(Mutex);

	if (!bRuntimeInitialized)
	{
		return;
	}

	if (bEnable)
	{
		if (AddressSanitizerActive++ == 0)
		{
			HookInstrumentation();
			UE_LOGF(LogAddressSanitizer, Log, "Address sanitizer checks have been toggled on");
		}
	}
	else if (AddressSanitizerActive > 0 && --AddressSanitizerActive == 0)
	{
		UnhookInstrumentation();
		UE_LOGF(LogAddressSanitizer, Log, "Address sanitizer checks have been toggled off");
		DumpStats();
	}
}

INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES bool Initialize()
{
	if (bRuntimeInitialized)
	{
		return true;
	}

	// Parsed before the hotpatch tables are built: breadcrumbs decide whether FuncEntry/FuncExit hook.
	bBreadcrumbs = !FParse::Param(Platform::GetCommandLine(), TEXT("asannobreadcrumbs"));

	PopulateHotPatchFunctions();

	PrepareHotPatchFunctions();

	if (!Platform::InitializePlatform())
	{
		return false;
	}

	// Cache the shadow geometry for the check handlers and the allocator proxy.
	// Must happen before the proxy installs (poisoning writes shadow) and before checks hook.
	ShadowMemoryBase = Platform::GetShadowMemoryBase();
	ShadowMemorySize = Platform::GetShadowMemorySize();

	uint64 QuarantineMB = 256;
	FParse::Value(Platform::GetCommandLine(), TEXT("asanquarantinemb="), QuarantineMB);
	bFatalReports = !FParse::Param(Platform::GetCommandLine(), TEXT("asannonfatal"));

	// From this point on every allocation carries redzones and every free is poisoned and quarantined.
	// Allocations made before this line have untouched shadow and pass straight through.
	InstallMallocProxy(QuarantineMB * 1024 * 1024);

	FPlatformStackWalk::InitStackWalking();

	bRuntimeInitialized = true;

	UE_LOGF(LogAddressSanitizer, Log,
		"Address sanitizer backend initialized (shadow reserved=%llu GB, quarantine limit=%llu MB, reports are %hs, breadcrumbs %hs)",
		(unsigned long long)(ShadowMemorySize >> 30), (unsigned long long)QuarantineMB, bFatalReports ? "fatal" : "non-fatal",
		bBreadcrumbs ? "on" : "off");

	HookBreadcrumbs();

	ToggleAddressSanitizer(true);

	return true;
}

INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES bool Shutdown()
{
	if (!bRuntimeInitialized)
	{
		return true;
	}

	{
		UE::TUniqueLock ScopeLock(Mutex);
		if (AddressSanitizerActive)
		{
			UnhookInstrumentation();
			AddressSanitizerActive = 0;
		}
	}

	// The shadow call stacks freeze once unhooked, so the proxy stops capturing from them.
	bBreadcrumbs = false;
	UnhookBreadcrumbs();

	CleanupHotPatchFunctions();

	if (!Platform::CleanupPlatform())
	{
		return false;
	}

	// The proxy, the shadow and the exception handler deliberately stay alive past this point:
	// live blocks hand out offset pointers that must keep translating on Free. Only the checks are off.
	bRuntimeInitialized = false;
	return true;
}

} // UE::Sanitizer::AddressSanitizer

// ------------------------------------------------------------------------------
// Console commands.
// ------------------------------------------------------------------------------

static FAutoConsoleVariableRef CVarAsanBreakOnError(
	TEXT("asan.BreakOnError"),
	UE::Sanitizer::AddressSanitizer::GAsanBreakOnError,
	TEXT("Break into the debugger (when attached) at the point of a bad access: 0 = never, 1 = break once then disarm, 2 = always (default). The offending access is live a couple of frames above the break."));

static FAutoConsoleCommand GAsanActivateCommand(
	TEXT("asan.Activate"),
	TEXT("Toggle address sanitizer checks: asan.Activate 1|0 (refcounted, only meaningful with -asan)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) INSTRUMENTATION_FUNCTION_ATTRIBUTES
		{
			const bool bEnable = Args.Num() == 0 || FCString::Atoi(*Args[0]) != 0;
			UE::Sanitizer::AddressSanitizer::ToggleAddressSanitizer(bEnable);
		}));

static FAutoConsoleCommand GAsanDumpStatsCommand(
	TEXT("asan.DumpStats"),
	TEXT("Log address sanitizer shadow/quarantine/error statistics"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) INSTRUMENTATION_FUNCTION_ATTRIBUTES
		{
			UE::Sanitizer::AddressSanitizer::DumpStats();
		}));

// Deliberately NOT marked with INSTRUMENTATION_FUNCTION_ATTRIBUTES: the self test needs a real
// instrumented access. FORCENOINLINE keeps the allocation context opaque so the pass cannot elide it.
FORCENOINLINE static uint8 ASanSelfTestReadByte(uint8* Ptr)
{
	return *Ptr;
}

FORCENOINLINE static uint8 ASanTestRead1(const uint8* Ptr) { return *Ptr; }
FORCENOINLINE static uint16 ASanTestRead2(const uint16* Ptr) { return *Ptr; }
FORCENOINLINE static uint32 ASanTestRead4(const uint32* Ptr) { return *Ptr; }
FORCENOINLINE static uint64 ASanTestRead8(const uint64* Ptr) { return *Ptr; }
FORCENOINLINE static void ASanTestCopy(void* Dst, const void* Src, SIZE_T Num) { memcpy(Dst, Src, Num); }

static FAutoConsoleCommand GAsanSelfTestCommand(
	TEXT("asan.SelfTest"),
	TEXT("Trigger heap-buffer-overflows on unaligned and 8-aligned block sizes, a use-after-free and a double-free on scratch allocations to verify detection (reports are forced non-fatal for the test)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) INSTRUMENTATION_FUNCTION_ATTRIBUTES
		{
			using namespace UE::Sanitizer::AddressSanitizer;

			if (!IsActive())
			{
				UE_LOGF(LogAddressSanitizer, Warning, "asan.SelfTest: checks are not active (missing -asan or asan.Activate 0?)");
				return;
			}

			// The errors below are intentional: don't kill the process or break into the debugger for them.
			const bool bSavedFatalReports = bFatalReports;
			const int32 SavedBreakOnError = GAsanBreakOnError;
			bFatalReports = false;
			GAsanBreakOnError = 0;
			const int64 ReportsBefore = ReportedErrorCount;

			uint8* Data = (uint8*)FMemory::Malloc(13);
			uint8 ValidByte = ASanSelfTestReadByte(Data);            // in bounds: no report
			uint8 OverflowByte = ASanSelfTestReadByte(Data + 13);    // one past the end: heap-buffer-overflow

			// 8-aligned size: the first bad byte lands in the right redzone instead of a partial granule,
			// exercising the left-block attribution of the redzone walk.
			uint8* Aligned = (uint8*)FMemory::Malloc(16);
			uint8 AlignedOverflowByte = ASanSelfTestReadByte(Aligned + 16);
			FMemory::Free(Aligned);

			// The breadcrumbs recorded for this block must point at this thread.
			const FASanBlockHeader* Header = TryGetBlockHeader((UPTRINT)Data);
			const bool bAllocBreadcrumbOk = Header && Header->AllocThreadId == Platform::GetCurrentThreadId()
				&& (Header->AllocStackId != 0) == bBreadcrumbs && Header->FreeStackId == 0;

			FMemory::Free(Data);
			const bool bFreeBreadcrumbOk = Header && Header->Magic == BlockMagicFreed
				&& Header->FreeThreadId == Platform::GetCurrentThreadId() && (Header->FreeStackId != 0) == bBreadcrumbs;

			uint8 StaleByte = ASanSelfTestReadByte(Data);            // heap-use-after-free
			FMemory::Free(Data);                                     // double-free

			const int64 NumReports = ReportedErrorCount - ReportsBefore;
			bFatalReports = bSavedFatalReports;
			GAsanBreakOnError = SavedBreakOnError;

			UE_LOGF(LogAddressSanitizer, Log,
				"asan.SelfTest: raised %lld report(s), expected 4 (bytes read: %u %u %u %u), breadcrumbs %hs",
				(long long)NumReports, ValidByte, OverflowByte, AlignedOverflowByte, StaleByte,
				(bAllocBreadcrumbOk && bFreeBreadcrumbOk) ? "ok" : "BAD");
		}));

static FAutoConsoleCommand GAsanCheckTestCommand(
	TEXT("asan.CheckTest"),
	TEXT("Differential correctness sweep of the access checks: scalar sizes 1/2/4/8 at every offset around blocks of size 1..17 (valid, partial-prefix, redzone, crossing), use-after-free, and range checks covering every wide-scan alignment phase. Reports are forced non-fatal; expect 0 mismatches."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) INSTRUMENTATION_FUNCTION_ATTRIBUTES
		{
			using namespace UE::Sanitizer::AddressSanitizer;

			if (!IsActive())
			{
				UE_LOGF(LogAddressSanitizer, Warning, "asan.CheckTest: checks are not active (missing -asan or asan.Activate 0?)");
				return;
			}

			// All raised reports below are intentional probes.
			const bool bSavedFatalReports = bFatalReports;
			const int32 SavedBreakOnError = GAsanBreakOnError;
			bFatalReports = false;
			GAsanBreakOnError = 0;

			int64 Probes = 0;
			int64 Mismatches = 0;
			uint64 Checksum = 0; // keeps the probe reads observable so they cannot be elided

			auto Expect = [&](bool bExpectReport, int64 ReportsBefore, const char* What, int64 P0, int64 P1, int64 P2) INSTRUMENTATION_FUNCTION_ATTRIBUTES
			{
				Probes++;
				const bool bReported = ReportedErrorCount != ReportsBefore;
				if (bReported != bExpectReport)
				{
					Mismatches++;
					UE_LOGF(LogAddressSanitizer, Error,
						"asan.CheckTest MISMATCH: %hs (%lld, %lld, %lld) expected %hs but got %hs",
						What, (long long)P0, (long long)P1, (long long)P2,
						bExpectReport ? "report" : "no report", bReported ? "report" : "no report");
				}
			};

			// Scalar sweep: every access size at every offset around small blocks. Offsets are bounded
			// so bad probes always land in this block's own redzones, never in foreign memory.
			// Oracle: valid iff [Offset, Offset+AccessSize) is inside [0, BlockSize).
			for (int64 BlockSize = 1; BlockSize <= 17; ++BlockSize)
			{
				uint8* Block = (uint8*)FMemory::Malloc((SIZE_T)BlockSize);
				for (int64 AccessSize = 1; AccessSize <= 8; AccessSize *= 2)
				{
					for (int64 Offset = -8; Offset <= BlockSize + 8; ++Offset)
					{
						const bool bExpectReport = (Offset < 0) || (Offset + AccessSize > BlockSize);
						const int64 ReportsBefore = ReportedErrorCount;
						const uint8* Ptr = Block + Offset;
						switch (AccessSize)
						{
							case 1: Checksum += ASanTestRead1(Ptr); break;
							case 2: Checksum += ASanTestRead2((const uint16*)Ptr); break;
							case 4: Checksum += ASanTestRead4((const uint32*)Ptr); break;
							default: Checksum += ASanTestRead8((const uint64*)Ptr); break;
						}

						Expect(bExpectReport, ReportsBefore, "scalar", BlockSize, AccessSize, Offset);
					}
				}

				FMemory::Free(Block);
				// The block just entered the quarantine: reads must report use-after-free.
				const int64 ReportsBefore = ReportedErrorCount;
				Checksum += ASanTestRead1(Block);
				Expect(true, ReportsBefore, "uaf", BlockSize, 1, 0);
			}

			// Range sweep over a block with a partial final granule (4091 & 7 == 3), at every start alignment phase.
			{
				constexpr int64 RangeBlockSize = 4091;
				uint8* Src = (uint8*)FMemory::Malloc(RangeBlockSize);
				uint8* Dst = (uint8*)FMemory::Malloc(RangeBlockSize);

				// Fully in-bounds copies: expect silence across all phases and length classes.
				for (int64 Offset = 0; Offset <= 31; ++Offset)
				{
					for (int64 Num : { 1, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 71, 72, 73, 127, 128, 129, 137, 1024, 2048 })
					{
						const int64 ReportsBefore = ReportedErrorCount;
						ASanTestCopy(Dst, Src + Offset, (SIZE_T)Num);
						Expect(false, ReportsBefore, "range-ok", Offset, Num, 0);
					}
				}

				// Tail boundary: ending exactly at the block end is fine, one past is not.
				{
					const int64 ReportsBefore = ReportedErrorCount;
					ASanTestCopy(Dst, Src + RangeBlockSize - 100, 100);
					Expect(false, ReportsBefore, "range-tail-exact", 100, 0, 0);
				}

				{
					const int64 ReportsBefore = ReportedErrorCount;
					ASanTestCopy(Dst, Src + RangeBlockSize - 100, 101);
					Expect(true, ReportsBefore, "range-tail-overrun", 101, 0, 0);
				}

				// Overruns starting at every distance from the end: the first bad byte hits every wide-scan phase.
				for (int64 Tail = 1; Tail <= 48; ++Tail)
				{
					const int64 ReportsBefore = ReportedErrorCount;
					ASanTestCopy(Dst, Src + RangeBlockSize - Tail, (SIZE_T)(Tail + 1));
					Expect(true, ReportsBefore, "range-overrun", Tail, 0, 0);
				}

				FMemory::Free(Src);
				// Freed (quarantined) source: poison hit at every start phase.
				for (int64 Offset = 0; Offset <= 31; ++Offset)
				{
					for (int64 Num : { 15, 16, 17, 33, 128, 250 })
					{
						const int64 ReportsBefore = ReportedErrorCount;
						ASanTestCopy(Dst, Src + Offset, (SIZE_T)Num);
						Expect(true, ReportsBefore, "range-uaf", Offset, Num, 0);
					}
				}

				FMemory::Free(Dst);
			}

			bFatalReports = bSavedFatalReports;
			GAsanBreakOnError = SavedBreakOnError;

			UE_LOGF(LogAddressSanitizer, Log,
				"asan.CheckTest: %lld probes, %lld mismatches (expected 0) [checksum %llu]",
				(long long)Probes, (long long)Mismatches, (unsigned long long)Checksum);
		}));

#endif // USING_INSTRUMENTATION
