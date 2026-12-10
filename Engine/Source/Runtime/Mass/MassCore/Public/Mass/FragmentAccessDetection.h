// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityMacros.h"
#include "HAL/Platform.h"

#define UE_API MASSCORE_API

namespace UE::Mass::Debug
{
	/** Declared intent of a fragment-memory acquisition, as classified by the accessor handing out the pointer. */
	enum class EFragmentAccessIntent : uint8
	{
		Read,
		Write
	};

	/**
	 * RAII scope declaring that fragment access performed by the calling thread is sanctioned even while Mass is
	 * processing, silencing external-fragment-access detection for the scope's lifetime. Intended for
	 * introspection and debug tooling that reads entity data at arbitrary times and accepts the risk of tearing.
	 * Thread-local and counted, so scopes nest freely. Not a licence for gameplay code to touch fragments
	 * mid-processing - gameplay mutations belong in deferred commands.
	 */
	struct FScopedSanctionedFragmentAccess
	{
#if WITH_MASSENTITY_DEBUG
		UE_API FScopedSanctionedFragmentAccess();
		UE_API ~FScopedSanctionedFragmentAccess();
#else
		FScopedSanctionedFragmentAccess()
		{
		}
#endif // WITH_MASSENTITY_DEBUG

		FScopedSanctionedFragmentAccess(const FScopedSanctionedFragmentAccess&) = delete;
		FScopedSanctionedFragmentAccess(FScopedSanctionedFragmentAccess&&) = delete;
		FScopedSanctionedFragmentAccess& operator=(const FScopedSanctionedFragmentAccess&) = delete;
		FScopedSanctionedFragmentAccess& operator=(FScopedSanctionedFragmentAccess&&) = delete;
	};

#if WITH_MASSENTITY_DEBUG
	/**
	 * Mode of the external fragment-access detector, driven by the mass.debug.DetectExternalFragmentAccess console
	 * variable: 0 disabled, 1 log each unique offending callstack once, 2 ensure. Exported so the check can be
	 * gated inline at hot call sites; treat as read-only outside the detector implementation.
	 */
	extern UE_API int32 GDetectExternalFragmentAccessMode;

	/** @return whether the calling thread holds at least one FScopedSanctionedFragmentAccess */
	UE_API bool IsCurrentThreadSanctionedForFragmentAccess();

	/**
	 * @return whether any processing scope or command-flush window is currently open on any entity manager.
	 * Serves purely as a cheap early-out for debug detectors (false means no manager can be mid-window);
	 * per-manager window state remains authoritative. May read stale-low for the instants around a window opening
	 * on another thread - the accepted consequence is a missed report at that boundary, never a false positive.
	 */
	UE_API bool HasAnyOpenProcessingScope();

	/**
	 * Total number of external fragment-access violations reported since process start, exposed for tests. Never
	 * reset - unlike the once-per-callstack throttle, which restarts on every detector mode change - so consume it
	 * via deltas, the way the tests do. Mode-1 duplicates suppressed by that throttle are not counted.
	 */
	UE_API int32 GetExternalAccessReportCount();

	/**
	 * RAII contribution to the global open-window count behind HasAnyOpenProcessingScope. AutoRTFM-aware: the
	 * count is adjusted in the open and restored by an on-abort handler if the enclosing transaction rolls back.
	 */
	struct FScopedProcessingWindowCount
	{
		UE_API FScopedProcessingWindowCount();
		UE_API ~FScopedProcessingWindowCount();

		FScopedProcessingWindowCount(const FScopedProcessingWindowCount&) = delete;
		FScopedProcessingWindowCount(FScopedProcessingWindowCount&&) = delete;
		FScopedProcessingWindowCount& operator=(const FScopedProcessingWindowCount&) = delete;
		FScopedProcessingWindowCount& operator=(FScopedProcessingWindowCount&&) = delete;
	};
#endif // WITH_MASSENTITY_DEBUG
} // namespace UE::Mass::Debug

#undef UE_API
