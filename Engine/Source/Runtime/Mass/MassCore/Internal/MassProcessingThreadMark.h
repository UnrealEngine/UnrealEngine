// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/FragmentAccessDetection.h"

#define UE_API MASSCORE_API

struct FMassEntityManager;

namespace UE::Mass
{
#if WITH_MASSENTITY_DEBUG
	/**
	 * Marks the current thread as executing Mass framework code on behalf of the given entity manager. The framework
	 * places these scopes at every site that executes processors, observers or deferred commands; archetype-level
	 * query execution marks its thread conditionally - only when the execution context descends from a dispatched
	 * processor pipeline - so ad hoc (Local-context) query runs stay unmarked. External fragment-access detection
	 * treats fragment-pointer acquisition on an unmarked thread during a processing or command-flush window as a
	 * violation.
	 * Scopes nest and form a per-thread intrusive stack; a thread counts as "inside Mass" for a manager if any scope
	 * on its stack names that manager. Instances are strictly stack-scoped and must be destroyed on the thread that
	 * created them, in reverse creation order.
	 */
	struct FProcessingThreadScope
	{
		UE_API explicit FProcessingThreadScope(const FMassEntityManager& InManager);
		/**
		 * Conditional variant: marks the thread only when bInActive is true, otherwise the scope is inert. Used where
		 * the same code path serves both framework-driven execution (which must mark) and ad hoc external callers
		 * (which must remain unmarked so fragment-access detection can see them).
		 */
		UE_API FProcessingThreadScope(const FMassEntityManager& InManager, bool bInActive);
		UE_API ~FProcessingThreadScope();

		/**
		 * @return whether any scope on the calling thread's stack names the given manager. Takes a pointer because
		 * the address is only ever compared, never dereferenced - callers may pass a potentially stale pointer.
		 */
		static bool IsCurrentThreadInside(const FMassEntityManager* Manager);
#else
	struct FProcessingThreadScope
	{
		explicit FProcessingThreadScope(const FMassEntityManager&)
		{
		}
		FProcessingThreadScope(const FMassEntityManager&, bool)
		{
		}
#endif // WITH_MASSENTITY_DEBUG

		// Copying or moving would corrupt the intrusive per-thread stack, and the AutoRTFM abort-handler
		// bookkeeping is keyed on `this`.
		FProcessingThreadScope(const FProcessingThreadScope&) = delete;
		FProcessingThreadScope(FProcessingThreadScope&&) = delete;
		FProcessingThreadScope& operator=(const FProcessingThreadScope&) = delete;
		FProcessingThreadScope& operator=(FProcessingThreadScope&&) = delete;

#if WITH_MASSENTITY_DEBUG
	private:
		const FMassEntityManager* Manager;
		FProcessingThreadScope* Prev;
#endif // WITH_MASSENTITY_DEBUG
	};

#if WITH_MASSENTITY_DEBUG
	namespace Debug
	{
		/** @return whether any FProcessingThreadScope on the calling thread's stack names the given manager */
		UE_API bool IsCurrentThreadInsideMassProcessing(const FMassEntityManager& Manager);

		/** Implementation details of the external-access detector's reporting path. */
		void IncrementExternalAccessReportCount();
		void ResetExternalAccessReportThrottle();
	} // namespace Debug
#endif // WITH_MASSENTITY_DEBUG
} // namespace UE::Mass

#undef UE_API
