// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

#include "CoreTypes.h"

#include "Misc/EnumClassFlags.h"
#include "Misc/RWSpinLock.h"
#include "Misc/ScopeRWLock.h"
#include "Templates/RefCounting.h"

#include "Sanitizer/Types.h"
#include "Instrumentation/Types.h"
#include "Instrumentation/Containers.h"

namespace UE::Sanitizer::RaceDetector {

	using namespace UE::Instrumentation;

	extern volatile bool bDetailedLogGlobal;

	// ------------------------------------------------------------------------------
	// Clocks.
	// ------------------------------------------------------------------------------
	using FClock = uint32;
	using FContextId = uint8;

	class FClockBank 
	{
	public:
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FClockBank()
		{
			Reset();
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void Acquire(FClockBank& Other, void* ReturnAddress)
		{
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Clocks); ++Index)
			{
				if (Other.Clocks[Index] > Clocks[Index])
				{
					Clocks[Index] = Other.Clocks[Index];
					Locations[Index] = ReturnAddress;
				}
			}
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void Release(FClockBank& Other, void* ReturnAddress)
		{
			Other.Acquire(*this, ReturnAddress);
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void AcquireRelease(FClockBank& Other, void* ReturnAddress)
		{
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Clocks); ++Index)
			{
				if (Clocks[Index] > Other.Clocks[Index])
				{
					Other.Clocks[Index] = Clocks[Index];
					Other.Locations[Index] = ReturnAddress;
				}
				else if (Other.Clocks[Index] > Clocks[Index])
				{
					Clocks[Index] = Other.Clocks[Index];
					Locations[Index] = ReturnAddress;
				}
			}
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void Reset()
		{
			memset(Clocks, 0, sizeof(Clocks));
			memset(Locations, 0, sizeof(Locations));
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FClock& Get(FContextId ContextId)
		{
			return Clocks[ContextId];
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FCallstackLocation GetLocation(FContextId ContextId)
		{
			return FCallstackLocation::FromCallstackFrames(&Locations[ContextId], 1, 2);
		}

	private:
		FClock Clocks[256] = {};
		void* Locations[256] = {};
	};


	// ------------------------------------------------------------------------------
	// Memory access.
	// ------------------------------------------------------------------------------
	enum EMemoryAccessType : uint8 {
		ACCESS_TYPE_INVALID = 0b0,
		ACCESS_TYPE_READ = 0b1,
		ACCESS_TYPE_WRITE = 0b10,
		ACCESS_TYPE_ATOMIC = 0b100,

		ACCESS_TYPE_ATOMIC_READ = ACCESS_TYPE_ATOMIC | ACCESS_TYPE_READ,
		ACCESS_TYPE_ATOMIC_WRITE = ACCESS_TYPE_ATOMIC | ACCESS_TYPE_WRITE,
		ACCESS_TYPE_ATOMIC_READ_WRITE = ACCESS_TYPE_ATOMIC_READ | ACCESS_TYPE_ATOMIC_WRITE
	};
	ENUM_CLASS_FLAGS(EMemoryAccessType);
	INSTRUMENTATION_FUNCTION_ATTRIBUTES inline const TCHAR* AccessTypeToString(EMemoryAccessType AccessType)
	{
		switch (AccessType)
		{
		case ACCESS_TYPE_READ:
			return TEXT("Read");
		case ACCESS_TYPE_WRITE:
			return TEXT("Write");
		case ACCESS_TYPE_ATOMIC_READ:
			return TEXT("AtomicRead");
		case ACCESS_TYPE_ATOMIC_WRITE:
			return TEXT("AtomicWrite");
		case ACCESS_TYPE_ATOMIC_READ_WRITE:
			return TEXT("AtomicReadWrite");
		}
		return TEXT("Unknown");
	}
	INSTRUMENTATION_FUNCTION_ATTRIBUTES inline bool IsReadMemoryAccess(EMemoryAccessType AccessType)
	{
		return EnumHasAnyFlags(AccessType, EMemoryAccessType::ACCESS_TYPE_READ);
	}
	INSTRUMENTATION_FUNCTION_ATTRIBUTES inline bool IsWriteMemoryAccess(EMemoryAccessType AccessType)
	{
		return EnumHasAnyFlags(AccessType, EMemoryAccessType::ACCESS_TYPE_WRITE);
	}
	INSTRUMENTATION_FUNCTION_ATTRIBUTES inline bool IsAtomicMemoryAccess(EMemoryAccessType AccessType)
	{
		return EnumHasAnyFlags(AccessType, EMemoryAccessType::ACCESS_TYPE_ATOMIC);
	}

	struct FMemoryAccess 
	{
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE FMemoryAccess()
		{
		}

		// Not sure why yet but Clang is not inlining this by default
		// Did we mess up the clang compilation settings??
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE FMemoryAccess(uint64 InRawValue)
			: RawValue(InRawValue)
		{
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE FMemoryAccess(FContextId InContextId, FClock InClock, uint8 InOffset, uint8 InSize, EMemoryAccessType InAccessType, bool bInHasSyncObjectAttached)
			: Clock(InClock)
			, ContextId(InContextId)
			, Access((uint8)(((1ul<<InSize) - 1ul) << InOffset))
			, AccessType(InAccessType)
			, bHasSyncObjectAttached(bInHasSyncObjectAttached)
		{
		}
		
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE uint8 GetOffset() const { return (uint8)FMath::CountTrailingZeros(Access); }
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE uint8 GetSize() const { return (uint8)FMath::CountBits(Access >> GetOffset()); }
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FORCEINLINE bool IsValid() const { return AccessType != EMemoryAccessType::ACCESS_TYPE_INVALID; }

		union
		{
			struct
			{
				FClock     Clock;
				FContextId ContextId;
				// Each bit represent a 1-byte slot used in our 8 byte shadow
				// and can easily be tested for overlaps with other accesses.
				uint8      Access; 
				union
				{
					struct
					{
						uint8 bIsRead : 1;
						uint8 bIsWrite : 1;
						uint8 bIsAtomic : 1;
					};
					EMemoryAccessType AccessType : 3;
				};
				uint8 bHasSyncObjectAttached : 1;
			};

			uint64 RawValue;
		};
	};

	// Used to store all accesses made by a thread since we don't have 
	// enough space in the shadow memory to store callstacks.
	// Storage space can certainly be improved by storing
	// function entry and exit instead of full callstack every time.
	// The current setup amount to about 8MB of memory per thread
	// for a maximum of 256 thread the shadow memory can account for.
	// This is totally acceptable for race detection purpose for now
	// and can be revisited later if needed.
	struct FAccessHistory
	{
		SAFE_OPERATOR_NEW_DELETE()

		struct FEntry
		{
			void*              Pointer;
			FMemoryAccess      Access;
			FCallstackLocation Location;
			UPTRINT            Data;
		};

		static const uint32 NumEntry = 128 * 1024;
		uint32 Index;
		uint64 ResetCount;
		double LastReset;
		uint32 LastResetClock;
		FEntry Entries[NumEntry];
	};

	// ------------------------------------------------------------------------------
	// Race Detector Context.
	// ------------------------------------------------------------------------------
	
	// We use ref-counting because this otherwise might get deleted
	// by other threads and we'd need to hold a lock while scanning
	// the history for race report, which would be unnaceptable.
	struct FContext : public TRefCountingMixin<FContext> {
		SAFE_OPERATOR_NEW_DELETE()

			INSTRUMENTATION_FUNCTION_ATTRIBUTES FContext(uint32 InThreadId)
			: ThreadId(InThreadId)
		{
		}

		uint32 GlobalEpoch = 0;
		// When we activate tracing, we need to recapture the current stack
		uint32 StackEpoch = 0;
		// Unassigned until the first memory access
		FContextId ContextId = 0;
		// Avoid reading another TLS value for this
		uint32 ThreadId;
		// Prevents recursion for instrumentation
		uint32 InstrumentationDepth = 0;
		// Prevents recursion for detoured intrumentation
		uint32 WinInstrumentationDepth = 0;
		// Used to avoid instrumenting CreateThread while inside a higher level thread creation function (i.e. beginthreadx)
		uint32 ThreadCreationDepth = 0; 
		// When we want detailed logging for diagnostic purpose
		uint32 DetailedLogDepth = 0;
		// When we want detailed log only on a single address
		void* DetailedLogAddress = nullptr; 
		// Clock used while waiting to get a context id assigned.
		FClock StandbyClock;
		// Each thread holds a bank of clocks to synchronize with every other context.
		FClockBank ClockBank;
		// We need to keep the callstack for each thread 
		static constexpr SIZE_T MaxCallstackSize = 512;
		void* CurrentCallstack[MaxCallstackSize];
		uint16 CurrentCallstackSize = 0;
		// We use this to pass thread arguments to functions that dont have parameters (i.e. ExitThread).
		void* ThreadArgs = nullptr;
		// The clock for this context Id
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FClock& CurrentClock()
		{ 
			// Make sure we use the same value for the comparison and the get in case
			// this is called from another thread while we're releasing our context id.
			const FContextId LocalContextId = ContextId;
			return LocalContextId == 0 ? StandbyClock : ClockBank.Get(LocalContextId);
		}
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void IncrementClock()
		{
			CurrentClock()++; 
			
			if (UNLIKELY(DetailedLogDepth || bDetailedLogGlobal))
			{
				FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] Thread is now at clock %d\n"), ThreadId, CurrentClock());
			}
		}

		// Lazily created on first instrumented access
		TUniquePtr<FAccessHistory> AccessHistory;

		INSTRUMENTATION_FUNCTION_ATTRIBUTES static bool IsValid(FContext* Context)
		{
			return reinterpret_cast<int64>(Context) > 0;
		}
	};

	CORE_API extern FContext* GetThreadContext();

	struct FInstrumentationScope
	{
		bool bNeedDecrement = false;
		INSTRUMENTATION_FUNCTION_ATTRIBUTES FInstrumentationScope()
		{
			FContext* Context = GetThreadContext();
			if (FContext::IsValid(Context))
			{
				Context->WinInstrumentationDepth++;
				bNeedDecrement = true;
			}
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES ~FInstrumentationScope()
		{
			if (bNeedDecrement)
			{
				GetThreadContext()->WinInstrumentationDepth--;
			}
		}
	};

	class FSyncObject : public TRefCountingMixin<FSyncObject> {
	public:
		SAFE_OPERATOR_NEW_DELETE()

		INSTRUMENTATION_FUNCTION_ATTRIBUTES FSyncObject()
		{
			FPlatformAtomics::InterlockedIncrement(&SyncObjectCount);
		}
		
		INSTRUMENTATION_FUNCTION_ATTRIBUTES ~FSyncObject()
		{
			FPlatformAtomics::InterlockedDecrement(&SyncObjectCount);
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncAcquire(FContext& Context, const TFunctionRef<void()>& AtomicOp, void* ReturnAddress, void* SyncAddress, const TCHAR* OpName)
		{
			UE::TWriteScopeLock Scope(Lock);
			SyncAcquireAsSoleOwnerOrReadOwner(Context, ReturnAddress, SyncAddress, OpName);
			AtomicOp();
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncRelease(FContext& Context, const TFunctionRef<void()>& AtomicOp, void* ReturnAddress, void* SyncAddress, const TCHAR* OpName)
		{
			UE::TWriteScopeLock Scope(Lock);
			SyncReleaseAsSoleOwner(Context, ReturnAddress, SyncAddress, OpName);
			AtomicOp();
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncAcquireRelease(FContext& Context, const TFunctionRef<void()>& AtomicOp, void* ReturnAddress, void* SyncAddress, const TCHAR* OpName)
		{
			if (UNLIKELY(Context.DetailedLogDepth || bDetailedLogGlobal))
			{
				FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] %s acq_rel of 0x%p from function at 0x%p\n"), Context.ThreadId, OpName, SyncAddress, ReturnAddress);
			}

			UE::TWriteScopeLock Scope(Lock);
			Context.ClockBank.AcquireRelease(ClockBank, ReturnAddress);
			AtomicOp();
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncWithFailureSupport(FContext& Context, const TFunctionRef<bool()>& AtomicOp, EMemoryAccessType AccessType, FAtomicMemoryOrder SuccessOrder, FAtomicMemoryOrder FailureOrder, void* ReturnAddress, void* SyncAddress, const TCHAR* OpName, const TFunctionRef<void(FAtomicMemoryOrder ActualOrder)>& ActualAccessCallback)
		{
			using namespace UE::Instrumentation;

			// We only need a take a write lock when we do a release or acq_rel operation otherwise
			// it's impossible to test for failure order as the AtomicOp inside the write lock would never fail.
			// An acquire only operation is safe to run under read-lock since we're reading from the syncobject and writing into the context clockbank which is owned by the current thread.
			// Per the standard, failure memory order cannot be release nor acq_release, so we don't need to look at the failure order to choose our lock type.
			// See https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2017/n4659.pdf §32.6.1
			// #17 Requires: The failure argument shall not be memory_order_release nor memory_order_acq_rel.
			// 
			// Also for the time being MSVC atomic implementation always combines both order so we have no way to test our support of different SuccessOrder and FailureOrder until they fix their implementation.
			UE::TRWScopeLock Scope(Lock, IsAtomicOrderRelease(SuccessOrder) ? SLT_Write : SLT_ReadOnly);
			bool bSucceeded = AtomicOp();

			FAtomicMemoryOrder Order = bSucceeded ? SuccessOrder : FailureOrder;
			const TCHAR* OpResult = bSucceeded ? TEXT("success") : TEXT("failure");

			ActualAccessCallback(Order);

			if (IsAtomicOrderRelaxed(Order))
			{
				if (UNLIKELY(Context.DetailedLogDepth || bDetailedLogGlobal))
				{
					FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] %s %s relaxed of 0x%p from function at 0x%p\n"), Context.ThreadId, OpName, OpResult, SyncAddress, ReturnAddress);
				}

				// Do nothing in the relaxed case since no barrier is provided.
				return;
			}
			else if (AccessType == ACCESS_TYPE_ATOMIC_READ_WRITE && IsAtomicOrderAcquireRelease(Order))
			{
				if (UNLIKELY(Context.DetailedLogDepth || bDetailedLogGlobal))
				{
					FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] %s %s acq_rel of 0x%p from function at 0x%p\n"), Context.ThreadId, OpName, OpResult, SyncAddress, ReturnAddress);
				}

				Context.ClockBank.AcquireRelease(ClockBank, ReturnAddress);
			}
			else if ((AccessType & ACCESS_TYPE_ATOMIC_READ) == ACCESS_TYPE_ATOMIC_READ && IsAtomicOrderAcquire(Order))
			{
				if (UNLIKELY(Context.DetailedLogDepth || bDetailedLogGlobal))
				{
					FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] %s %s acquire 0x%p from function at 0x%p\n"), Context.ThreadId, OpName, OpResult, SyncAddress, ReturnAddress);
				}

				Context.ClockBank.Acquire(ClockBank, ReturnAddress);
			}
			else if ((AccessType & ACCESS_TYPE_ATOMIC_WRITE) == ACCESS_TYPE_ATOMIC_WRITE && IsAtomicOrderRelease(Order))
			{
				if (UNLIKELY(Context.DetailedLogDepth || bDetailedLogGlobal))
				{
					FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] %s %s release 0x%p from function at 0x%p\n"), Context.ThreadId, OpName, OpResult, SyncAddress, ReturnAddress);
				}

				Context.ClockBank.Release(ClockBank, ReturnAddress);
			}
			else
			{
				checkf(false, TEXT("Unexpected memory order"));
			}

			Context.IncrementClock();
		}

		// Must be called by a thread that has either this object's spin lock,
		// or an external lock that is guaranteed to be held.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncReleaseAsSoleOwner(FContext& Context, void* ReturnAddress, void* SyncAddress, const TCHAR* OpName)
		{
			if (UNLIKELY(Context.DetailedLogDepth || bDetailedLogGlobal))
			{
				FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] %s releases 0x%p from function at 0x%p\n"), Context.ThreadId, OpName, SyncAddress, ReturnAddress);
			}

			Context.ClockBank.Release(ClockBank, ReturnAddress);
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES void SyncAcquireAsSoleOwnerOrReadOwner(FContext& Context, void* ReturnAddress, void* SyncAddress, const TCHAR* OpName)
		{
			if (UNLIKELY(Context.DetailedLogDepth || bDetailedLogGlobal))
			{
				FPlatformMisc::LowLevelOutputDebugStringf(TEXT("[%d] %s acquires 0x%p from function at 0x%p\n"), Context.ThreadId, OpName, SyncAddress, ReturnAddress);
		 	}

			Context.ClockBank.Acquire(ClockBank, ReturnAddress);
		}

		INSTRUMENTATION_FUNCTION_ATTRIBUTES static uint64 GetSyncObjectCount()
		{
			return SyncObjectCount;
		}
	private:
		UE::FRWSpinLock Lock;
		FClockBank ClockBank;
		static volatile int64 SyncObjectCount;
	};

	// One SyncObjectBank per 64-bit aligned address
	struct FSyncObjectBank
	{
		SAFE_OPERATOR_NEW_DELETE()

		// Contains 8 sync object for each byte of the 64-bit.
		TRefCountPtr<FSyncObject> SyncObjects[8];
	};

	// ------------------------------------------------------------------------------
	// Shadow memory.
	// ------------------------------------------------------------------------------
	struct FShadowMemory 
	{
		FMemoryAccess Accesses[4];
	};

} // UE::Sanitizer::RaceDetector

#endif // USING_INSTRUMENTATION