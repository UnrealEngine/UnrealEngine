// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassProcessingThreadMark.h"

#if WITH_MASSENTITY_DEBUG

#include "Mass/EntityManager.h"
#include "Mass/TestableEnsures.h"
#include "AutoRTFM.h"
#include "HAL/IConsoleManager.h"
#include <atomic>

namespace UE::Mass
{
	namespace Private
	{
		thread_local FProcessingThreadScope* GProcessingThreadScopeHead = nullptr;
		thread_local int32 GSanctionedFragmentAccessCount = 0;

		std::atomic<int32> GOpenProcessingScopeCount{0};
		std::atomic<int32> GExternalAccessReportCount{0};

		FAutoConsoleVariableRef CVarDetectExternalFragmentAccess(TEXT("mass.debug.DetectExternalFragmentAccess"), Debug::GDetectExternalFragmentAccessMode
			, TEXT("Detects code outside the Mass framework acquiring fragment memory pointers while the owning entity manager ")
			  TEXT("is processing or flushing commands. 0: disabled, 1: log each unique offending callstack once, 2: ensure. ")
			  TEXT("Covers regular fragment storage only - sparse elements, chunk fragments and shared fragments are not checked.")
			, FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
				{
					// A mode change starts a fresh diagnostic session; the once-per-callstack throttle starts over with it.
					Debug::ResetExternalAccessReportThrottle();
				}));
	} // namespace Private

	//-----------------------------------------------------------------------------
	// FProcessingThreadScope
	//-----------------------------------------------------------------------------
	FProcessingThreadScope::FProcessingThreadScope(const FMassEntityManager& InManager)
		: FProcessingThreadScope(InManager, /*bInActive=*/true)
	{
	}

	FProcessingThreadScope::FProcessingThreadScope(const FMassEntityManager& InManager, const bool bInActive)
		: Manager(bInActive ? &InManager : nullptr)
		, Prev(nullptr)
	{
		if (Manager == nullptr)
		{
			return;
		}
		UE_AUTORTFM_OPEN
		{
			Prev = Private::GProcessingThreadScopeHead;
			Private::GProcessingThreadScopeHead = this;
		};
		// The previous head is captured by value: abort handlers run after the transaction's memory rollback, so
		// member reads through `this` would observe restored bytes. Handlers run in LIFO order, which nested
		// scopes' head restoration depends on.
		AutoRTFM::PushOnAbortHandler(this, [PrevScope = Prev]
			{
				Private::GProcessingThreadScopeHead = PrevScope;
			});
	}

	FProcessingThreadScope::~FProcessingThreadScope()
	{
		if (Manager == nullptr)
		{
			return;
		}
		UE_AUTORTFM_OPEN
		{
			// The intrusive stack chains through raw pointers into stack frames, so an out-of-order or cross-thread
			// destruction leaves the head pointing at a dead frame and every later stack walk reads freed memory.
			// An ensure rather than checkSlow: checkSlow needs DO_GUARD_SLOW and so compiles out of Development
			// builds this code runs in, and a continuable diagnostic beats crashing a debug detector even in Debug.
			if (LIKELY(testableEnsureMsgf(Private::GProcessingThreadScopeHead == this
				, "FProcessingThreadScope destroyed out of creation order or on a different thread than it was created on")))
			{
				Private::GProcessingThreadScopeHead = Prev;
			}
			else
			{
				// Writing Prev to the head here would install a frame from another thread's chain (or drop scopes
				// still alive above this one), so the head is left alone. What is repairable is same-thread
				// out-of-order destruction: this scope is still linked further down the chain - unlink it so later
				// walks no longer visit this dying frame. On cross-thread destruction the walk finds nothing and the
				// creating thread's chain keeps its stale link, which is the violation the ensure just reported.
				for (FProcessingThreadScope* Scope = Private::GProcessingThreadScopeHead; Scope; Scope = Scope->Prev)
				{
					if (Scope->Prev == this)
					{
						Scope->Prev = Prev;
						break;
					}
				}
			}
		};
		AutoRTFM::PopOnAbortHandler(this);
	}

	bool FProcessingThreadScope::IsCurrentThreadInside(const FMassEntityManager* InManager)
	{
		for (const FProcessingThreadScope* Scope = Private::GProcessingThreadScopeHead; Scope; Scope = Scope->Prev)
		{
			if (Scope->Manager == InManager)
			{
				return true;
			}
		}
		return false;
	}

	namespace Debug
	{
		// Written from the console/game thread through the console-variable system, read concurrently by worker
		// threads at the inline detection gates. The race is intentional and benign - readers act on a plain int
		// snapshot and a torn value is impossible for a naturally-aligned int32 - matching how console-variable-by-ref
		// state is treated engine-wide.
		int32 GDetectExternalFragmentAccessMode = 0;

		//-----------------------------------------------------------------------------
		// FScopedSanctionedFragmentAccess
		//-----------------------------------------------------------------------------
		FScopedSanctionedFragmentAccess::FScopedSanctionedFragmentAccess()
		{
			UE_AUTORTFM_OPEN
			{
				++Private::GSanctionedFragmentAccessCount;
			};
			AutoRTFM::PushOnAbortHandler(this, []
				{
					--Private::GSanctionedFragmentAccessCount;
				});
		}

		FScopedSanctionedFragmentAccess::~FScopedSanctionedFragmentAccess()
		{
			UE_AUTORTFM_OPEN
			{
				--Private::GSanctionedFragmentAccessCount;
			};
			AutoRTFM::PopOnAbortHandler(this);
		}

		//-----------------------------------------------------------------------------
		// FScopedProcessingWindowCount
		//-----------------------------------------------------------------------------
		FScopedProcessingWindowCount::FScopedProcessingWindowCount()
		{
			UE_AUTORTFM_OPEN
			{
				Private::GOpenProcessingScopeCount.fetch_add(1, std::memory_order_relaxed);
			};
			AutoRTFM::PushOnAbortHandler(this, []
				{
					Private::GOpenProcessingScopeCount.fetch_sub(1, std::memory_order_relaxed);
				});
		}

		FScopedProcessingWindowCount::~FScopedProcessingWindowCount()
		{
			UE_AUTORTFM_OPEN
			{
				Private::GOpenProcessingScopeCount.fetch_sub(1, std::memory_order_relaxed);
			};
			AutoRTFM::PopOnAbortHandler(this);
		}

		//-----------------------------------------------------------------------------
		// queries
		//-----------------------------------------------------------------------------
		bool IsCurrentThreadInsideMassProcessing(const FMassEntityManager& Manager)
		{
			return FProcessingThreadScope::IsCurrentThreadInside(&Manager);
		}

		bool IsCurrentThreadSanctionedForFragmentAccess()
		{
			return Private::GSanctionedFragmentAccessCount > 0;
		}

		bool HasAnyOpenProcessingScope()
		{
			// A pre-filter read before the authoritative per-manager state is inherently allowed to be stale-low for
			// the instants around a window opening on another thread, whatever the memory ordering - the reader
			// consults this before it consults the state the writer updates after. The consequence is bounded to a
			// missed report at the window-open boundary, never a false positive, which is an accepted trade for
			// keeping the disabled/idle cost of every fragment acquisition at a single relaxed load.
			return Private::GOpenProcessingScopeCount.load(std::memory_order_relaxed) > 0;
		}

		int32 GetExternalAccessReportCount()
		{
			return Private::GExternalAccessReportCount.load(std::memory_order_relaxed);
		}

		void IncrementExternalAccessReportCount()
		{
			Private::GExternalAccessReportCount.fetch_add(1, std::memory_order_relaxed);
		}
	} // namespace Debug
} // namespace UE::Mass

#endif // WITH_MASSENTITY_DEBUG
