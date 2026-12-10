// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Future.h"
#include "InterchangeManager.h"
#include "InterchangeTaskSystem.h"
#include "Misc/ScopeLock.h"
#include "Stats/Stats.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include <atomic>

#define UE_API INTERCHANGEENGINE_API

namespace UE
{
	namespace Interchange
	{
		class FTaskTranslator : public FInterchangeTaskBase
#if WITH_EDITOR
			, public TSharedFromThis<FTaskTranslator, ESPMode::ThreadSafe>
#endif
		{
		private:
			int32 SourceIndex = INDEX_NONE;
			TWeakPtr<FImportAsyncHelper, ESPMode::ThreadSafe> WeakAsyncHelper;
			std::atomic<bool> bExecuting{ false };

			// Set only while Execute(), or CancellableExecute()'s synchronous fallback, is actually calling
			// ExecuteTranslation() - always under CancelLock, like bExecuting. CancelTask() checks this
			// instead of trusting CancelLock's TryLock to fail: FCriticalSection is recursive, so a
			// same-thread reentrant CancelTask() call (e.g. a cancel button pumped by a message loop while
			// synchronous Translate() is still on the stack) would make TryLock succeed. A plain value
			// check can't be fooled by that re-entry the way a lock acquisition can.
			bool bSynchronousTranslationInProgress = false;

			// Also used by Execute() (always available) to serialize against CancelTask() (editor-only) -
			// kept outside the WITH_EDITOR block below so Execute()'s body doesn't need its own #if. Inert,
			// harmless overhead outside the editor, where nothing ever probes it via CancelTask()'s TryLock.
			FCriticalSection CancelLock;

#if WITH_EDITOR
			// Everything below is only needed to support CancellableExecute()/CancelTask() - the editor-only
			// UI-driven cancellable import path. UInterchangeCancellableTranslator's own cancellation API
			// (RequestCancel()/IsCancelRequested()/etc.) stays available at runtime; a translator derived
			// from it still works fine via the plain Execute()/Translate() path below with WITH_EDITOR=0,
			// just without the ability to be cancelled mid-flight - there's no UI to request that outside
			// the editor in this release.
			TSharedPtr<TPromise<void>> SharedPromise;
			TSharedFuture<void> SharedFuture;

			// True from the point CancelTask() commits to cancelling until its cleanup task finishes
			// resetting SharedPromise/bExecuting/the translator's cancel flag. Always read and written
			// under CancelLock (set/read in CancelTask(), read again in CancellableExecute()'s completion
			// continuation, cleared in the cleanup task), so a plain bool is enough - no atomic needed.
			// The one authoritative "a cancellation is in flight" signal: IsCancelRequested() alone isn't
			// proof, since RequestCancel() is public and callable directly without going through
			// CancelTask().
			bool bCancelCleanupPending = false;
#endif //WITH_EDITOR

		public:
			FTaskTranslator(int32 InSourceIndex, TWeakPtr<FImportAsyncHelper, ESPMode::ThreadSafe> InAsyncHelper)
				: SourceIndex(InSourceIndex)
				, WeakAsyncHelper(InAsyncHelper)
			{
			}

			virtual EInterchangeTaskThread GetTaskThread() const override
			{
				TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper = WeakAsyncHelper.Pin();
				if (AsyncHelper.IsValid() && AsyncHelper->bRunSynchronous)
				{
					return EInterchangeTaskThread::GameThread;
				}

				return EInterchangeTaskThread::AsyncThread;
			}

			/**
			 * Translates the source data into the task's node container;
			 * guards against re-entry, resets the node container and runs UInterchangeTranslatorBase::Translate().
			 */
			UE_API virtual void Execute() override;

#if WITH_EDITOR
			/**
			 * Runs the translation asynchronously if the translator supports cancellation and
			 * FImportAsyncHelper::bRunSynchronous is false; otherwise runs it synchronously inline.
			 * Callback fires exactly once on every path, once this task's own bookkeeping (bExecuting,
			 * SharedPromise/SharedFuture, ReleaseSource() on a cancel) is finalized - but that doesn't
			 * cover the asset/scene FImportResult handles reaching EStatus::Done: on a cancel,
			 * CancelTask()'s cleanup finalizes those on the game thread once DoTranslate() has returned,
			 * with no ordering relative to this Callback. A Callback that needs the final
			 * GetStatus()/results can't rely on this call alone.
			 * Requires this FTaskTranslator to be owned by a TSharedPtr/TSharedRef (as it always is when
			 * queued through FInterchangeTaskSystem::AddTask()) - calls AsShared() internally, which
			 * asserts on a stack-allocated instance such as the synchronous-only FTaskTranslator used
			 * directly in UInterchangeManager.cpp. Never call this on one of those.
			 * Editor-only: a translator derived from UInterchangeCancellableTranslator still works via
			 * plain Execute() outside the editor, just without the ability to be cancelled mid-flight.
			 * If a cancel went through CancelTask(), this task's bookkeeping isn't cleared until
			 * CancelTask()'s cleanup task finishes, asynchronously, some time after Callback() fires here -
			 * calling CancellableExecute()/Execute() again on this same task right after can transiently
			 * see "already running" until that cleanup completes. No signal for when it's safe to retry
			 * other than trying again.
			 * @return A future that CancelTask() can wait on - only valid on the asynchronous path; every
			 * other path returns a default-constructed, not-yet-valid TSharedFuture<void>.
			 * @param  Callback : Lambda called once the translation's outcome is final.
			 */
			UE_API TSharedFuture<void> CancellableExecute(TFunction<void(void)> Callback);

			/**
			 * Best-effort request to cancel this task's in-flight translation:
			 *   - swaps out the node container so the running Translate() can be abandoned safely,
			 *   - signals RequestCancel() on the translator,
			 *   - installs fresh asset/scene results on the import for the next translation,
			 *   - and schedules cleanup once the dedicated thread running DoTranslate() (started by
			 *     UInterchangeCancellableTranslator::CancellableTranslate()) actually returns. Only then
			 *     are the previous asset/scene results set to Done, so their observers never see results
			 *     added after Done. That SetDone() runs outside the import's completion task graph, so
			 *     FImportResult::WaitUntilDone() on a previous result can return while it is still
			 *     InProgress, and its OnDone() fires afterwards.
			 * Does not wait for an in-flight asynchronous (cancellable) translation to finish - it signals
			 * the cancel and returns, though the call itself can briefly block (a GC pass via
			 * FGCScopeGuard when called off the game thread, and FImportAsyncHelper's node container and
			 * results locks). If the translator is
			 * currently running synchronously (via Execute() or CancellableExecute()'s synchronous
			 * fallback), synchronous work can't be interrupted, so this returns false immediately rather
			 * than waiting for it to finish.
			 * Returning is not a guarantee that the translation - or its effect on the rest of the engine -
			 * has actually stopped: DoTranslate() keeps running on its own dedicated thread until it
			 * returns on its own (cancellation here is cooperative, not forceful), still holding an
			 * FGCScopeGuard for that whole time off the game thread.
			 * Editor-only - see CancellableExecute().
			 * @returns true if the cancel was properly signaled, false otherwise
			 */
			UE_API virtual bool CancelTask();

			/**
			 * Returns true if the task's translator derived from UInterchangeCancellableTranslator
			 * and the AsyncHelper can be used asynchronously.
			 * @note : Call this method prior to call CancellableExecute, otherwise the call will be blocking
			 */
			UE_API bool SupportsCancellation() const;
#endif //WITH_EDITOR

		private:
			TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> GetValidAsyncHelper();

			void ExecuteTranslation();
		};
	} //ns Interchange
} //ns UE

#undef UE_API
