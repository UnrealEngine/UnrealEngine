// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Tasks/InterchangeTaskTranslator.h"

#include "Async/Async.h"
#include "InterchangeEngineLogPrivate.h"
#include "InterchangeManager.h"
#include "InterchangeSourceData.h"
#include "InterchangeTaskSystem.h"
#include "InterchangeTranslatorBase.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeTryLock.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Stats/Stats.h"
#include "Templates/SharedPointer.h"
#include "UObject/GarbageCollection.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_EDITOR
namespace UE::Interchange::Private
{
	// Only used by FTaskTranslator::CancelTask() (editor-only). Installs a fresh asset/scene result pair on
	// AsyncHelper for the next translation and returns the previous pair through the same parameters.
	// Doesn't finalize the previous pair - that's left to the caller, once the cancelled translation has
	// actually stopped writing into it. Doesn't move their OnObjectDone/OnImportDone delegates onto the new
	// pair either: FImportResult::DoneCallback is private with no API to move it, so splitting the public
	// delegates off alone would drop part of a single logical completion notification.
	void ReplaceResults(const TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>& AsyncHelper, FAssetImportResultPtr& OutPreviousAssetImportResult, FSceneImportResultPtr& OutPreviousSceneImportResult)
	{
		FAssetImportResultRef AssetImportResult = MakeShared<FImportResult>();
		AssetImportResult->SetAsyncHelper(AsyncHelper);
		AssetImportResult->SetInProgress();

		FSceneImportResultRef SceneImportResult = MakeShared<FImportResult>();
		SceneImportResult->SetAsyncHelper(AsyncHelper);
		SceneImportResult->SetInProgress();

		AsyncHelper->SwapImportResults(AssetImportResult, SceneImportResult);

		OutPreviousAssetImportResult = AssetImportResult;
		OutPreviousSceneImportResult = SceneImportResult;
	}
}
#endif //WITH_EDITOR

namespace UE::Interchange
{
	void FTaskTranslator::Execute()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Interchange::FTaskTranslator::Execute)
#if INTERCHANGE_TRACE_ASYNCHRONOUS_TASK_ENABLED
			INTERCHANGE_TRACE_ASYNCHRONOUS_TASK(TaskTranslator)
#endif

		FScopeLock CancelScopeLock(&CancelLock);

		if (bExecuting.exchange(true))
		{
			UE_LOGF(LogInterchangeEngine, Warning, "FTaskTranslator is already executing. Aborting");
			return;
		}

		bSynchronousTranslationInProgress = true;
		ExecuteTranslation();
		bSynchronousTranslationInProgress = false;

		bExecuting.store(false);
	}

	void FTaskTranslator::ExecuteTranslation()
	{
		// Block GC before any UObject access below
		TOptional<FGCScopeGuard> GCScopeGuard;
		if (!IsInGameThread())
		{
			GCScopeGuard.Emplace();
		}

		TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper = GetValidAsyncHelper();
		if (!AsyncHelper)
		{
			return;
		}

		//Verify if the task was cancel
		if (AsyncHelper->bCancel)
		{
			return;
		}

		UInterchangeTranslatorBase* Translator = AsyncHelper->Translators[SourceIndex];
		Translator->SetResultsContainer(AsyncHelper->GetAssetImportResultsContainer());

		UInterchangeBaseNodeContainer* BaseNodeContainer = nullptr;
		{
			FScopeLock ScopeLock(&AsyncHelper->GetBaseNodeContainerLock(SourceIndex));
			BaseNodeContainer = AsyncHelper->BaseNodeContainers[SourceIndex].Get();
			BaseNodeContainer->Reset();
		}

		Translator->Translate(*BaseNodeContainer);
	}

#if WITH_EDITOR
	TSharedFuture<void> FTaskTranslator::CancellableExecute(TFunction<void(void)> Callback)
	{
		// Held from entry through every synchronous path's full duration, so CancelTask()'s TryLock
		// correctly fails against it; explicitly unlocked below on the async path once setup is done.
		FScopeLock CancelScopeLock(&CancelLock);

		if (bExecuting.exchange(true))
		{
			UE_LOGF(LogInterchangeEngine, Warning, "A translation is already running. Aborting...");
			// Callback() must run outside CancelLock - see the comment where it's called on the async path.
			CancelScopeLock.Unlock();
			Callback();
			return TSharedFuture<void>();
		}

		SharedPromise = MakeShared<TPromise<void>>();
		SharedFuture = SharedPromise->GetFuture().Share();

		// A *copy*, not a reference through the member: CancelLock is released below before the translate
		// is dispatched, so a reentrant CancellableExecute() on another thread could reassign SharedFuture
		// before this function reaches its own return.
		TSharedFuture<void> LocalFuture = SharedFuture;

		// Block GC before any UObject access below - this function can run off the game thread.
		TOptional<FGCScopeGuard> GCScopeGuard;
		if (!IsInGameThread())
		{
			GCScopeGuard.Emplace();
		}

		TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper = GetValidAsyncHelper();
		if (!AsyncHelper)
		{
			// Must fulfill the promise before it's destroyed/overwritten - TPromise::~TPromise() asserts
			// if it was never given a value.
			SharedPromise->SetValue();
			SharedPromise.Reset();
			bExecuting.store(false);
			// Callback() must run outside both CancelLock and the GC guard - see the comment where it's
			// called on the async path.
			GCScopeGuard.Reset();
			CancelScopeLock.Unlock();
			Callback();
			return TSharedFuture<void>();
		}

		UInterchangeCancellableTranslator* Translator = Cast<UInterchangeCancellableTranslator>(AsyncHelper->Translators[SourceIndex].Get());

		if (AsyncHelper->bRunSynchronous || !Translator)
		{
			SharedPromise->SetValue();
			SharedPromise.Reset();

			// Release the GC guard taken above before calling ExecuteTranslation(), which takes its own -
			// no reason to hold two where one does the job.
			GCScopeGuard.Reset();

			bSynchronousTranslationInProgress = true;
			ExecuteTranslation();
			bSynchronousTranslationInProgress = false;
			bExecuting.store(false);

			// Callback() must run outside CancelLock - see the comment where it's called on the async path.
			CancelScopeLock.Unlock();
			Callback();

			return TSharedFuture<void>();
		}

		//Verify if the task (or the whole import) was cancelled before we even get to dispatch the
		//async translate - ExecuteTranslation() above already checks this for the synchronous path.
		if (AsyncHelper->bCancel)
		{
			// Must fulfill the promise before it's destroyed - TPromise::~TPromise() asserts if it was
			// never given a value.
			SharedPromise->SetValue();
			SharedPromise.Reset();
			bExecuting.store(false);
			// Callback() must run outside both CancelLock and the GC guard - see the comment where it's
			// called on the async path.
			GCScopeGuard.Reset();
			CancelScopeLock.Unlock();
			Callback();
			return TSharedFuture<void>();
		}

		Translator->SetResultsContainer(AsyncHelper->GetAssetImportResultsContainer());

		UInterchangeBaseNodeContainer* BaseNodeContainer = nullptr;
		{
			FScopeLock ScopeLock(&AsyncHelper->GetBaseNodeContainerLock(SourceIndex));
			BaseNodeContainer = AsyncHelper->BaseNodeContainers[SourceIndex].Get();
			BaseNodeContainer->Reset();
		}

		// Release CancelLock and the GC guard before dispatching: TFuture::Then() below can run its
		// continuation inline, on this thread, if the future is already complete by the time it's
		// attached - and that continuation relies on running outside both. Everything CancelTask() needs
		// synchronized with (bExecuting, SharedPromise, SharedFuture) was already finalized under
		// CancelLock above.
		CancelScopeLock.Unlock();
		GCScopeGuard.Reset();

		TFuture<bool> InternalFuture = Translator->CancellableTranslate(*BaseNodeContainer);

		// Strong self-reference, not weak: this continuation must fulfill SharedPromise unconditionally,
		// or TPromise::~TPromise() asserts and CancelTask()'s cleanup task hangs forever waiting on a
		// copy of SharedFuture that will never resolve. The translator is reached weakly below only as
		// defense in depth - FImportAsyncHelper::AddReferencedObjects keeps it referenced for as long as
		// a translation can be in flight.
		TSharedRef<FTaskTranslator, ESPMode::ThreadSafe> StrongSelf = AsShared();
		TWeakObjectPtr<UInterchangeCancellableTranslator> WeakTranslator(Translator);

		InternalFuture.Then([StrongSelf, WeakTranslator, Callback](TFuture<bool>) mutable
			{
				bool bWasCancelled = false;

				// Set below, under CancelLock and the GC guard, but only acted on once both are released:
				// ReleaseSource() can involve a real wait, so it must not run while either is held.
				UInterchangeCancellableTranslator* TranslatorToReleaseSourceOn = nullptr;

				{
					TOptional<FGCScopeGuard> PeekGCScopeGuard;
					if (!IsInGameThread())
					{
						PeekGCScopeGuard.Emplace();
					}

					UInterchangeCancellableTranslator* PinnedTranslator = WeakTranslator.Get();

					// Serialize against CancelTask(): whichever of the two gets CancelLock first decides
					// the outcome the other observes, instead of racing on bExecuting alone. Only a peek -
					// SharedPromise isn't fulfilled and bExecuting isn't cleared here; see below for why
					// that's deferred.
					FScopeLock PeekScopeLock(&StrongSelf->CancelLock);

					bWasCancelled = !PinnedTranslator || PinnedTranslator->IsCancelRequested();
					if (PinnedTranslator && bWasCancelled)
					{
						TranslatorToReleaseSourceOn = PinnedTranslator;
					}
				}

				// Deliberately before SharedPromise->SetValue() below, which is what lets a new
				// translation start on this same task: running ReleaseSource() first orders it before
				// anything that could start tearing down this source again.
				if (TranslatorToReleaseSourceOn)
				{
					TranslatorToReleaseSourceOn->ReleaseSource();
				}

				{
					TOptional<FGCScopeGuard> FinishGCScopeGuard;
					if (!IsInGameThread())
					{
						FinishGCScopeGuard.Emplace();
					}

					UInterchangeCancellableTranslator* PinnedTranslator = WeakTranslator.Get();

					FScopeLock FinishScopeLock(&StrongSelf->CancelLock);

					StrongSelf->SharedPromise->SetValue();

					// Only defer clearing bExecuting when CancelTask() has scheduled a cleanup task to do
					// it instead - that task also resets SharedPromise/the cancel flag, so a new
					// CancellableExecute() mustn't race it. Otherwise this is the only chance to clear it.
					if (!StrongSelf->bCancelCleanupPending)
					{
						// Re-checks IsCancelRequested() rather than reusing the bWasCancelled snapshot from
						// the peek above: RequestCancel() takes no lock, so a direct call (bypassing
						// CancelTask()) can land in the gap between them, and the stale snapshot would miss
						// it, leaving the translator "cancelled" forever with no cleanup task left to reset
						// it. Known, narrow gap: a RequestCancel() landing between this read and
						// bExecuting.store(false) below is still missed the same way; closing it needs
						// giving RequestCancel() a lock, which would reintroduce the blocking it avoids.
						if (PinnedTranslator && PinnedTranslator->IsCancelRequested())
						{
							PinnedTranslator->ResetCancelRequest();
						}

						StrongSelf->bExecuting.store(false);
					}
				}

				// Fired last, once the future is ready and the cancelled-vs-completed outcome is final,
				// and outside both CancelLock and the GC guard so downstream work Callback() kicks off
				// can't block on either.
				Callback();
			});

		return LocalFuture;
	}

	bool FTaskTranslator::CancelTask()
	{
		if (!bExecuting.load())
		{
			UE_LOGF(LogInterchangeEngine, Warning, "No cancellable translation is running. Aborting...");
			return false;
		}

		// Block GC before CancelLock, not after, matching CancellableExecute()'s completion continuation's
		// order: taking them in opposite orders on the two paths would deadlock each other against a
		// concurrent GC pass. Cheap to hold for the whole function - CancelTask() itself never blocks
		// once it gets this guard.
		TOptional<FGCScopeGuard> GCScopeGuard;
		if (!IsInGameThread())
		{
			GCScopeGuard.Emplace();
		}

		UInterchangeBaseNodeContainer* CachedBaseContainer = nullptr;
		FAssetImportResultPtr CachedAssetImportResult;
		FSceneImportResultPtr CachedSceneImportResult;
		UInterchangeCancellableTranslator* Translator = nullptr;

		{
			// TryLock, not a blocking FScopeLock: Execute()/the synchronous fallback hold CancelLock for
			// their entire translation, and this call must fail immediately rather than stall the caller
			// for however long that takes. FCriticalSection is recursive though, so a same-thread
			// reentrant CancelTask() call would make TryLock succeed instead - the
			// bSynchronousTranslationInProgress check right after catches that case instead.
			FScopeTryLock TaskScopeLock(&CancelLock);
			if (!TaskScopeLock.IsLocked())
			{
				UE_LOGF(LogInterchangeEngine, Warning, "A translation is currently synchronous or finishing up and cannot be cancelled right now.");
				return false;
			}

			if (bSynchronousTranslationInProgress)
			{
				UE_LOGF(LogInterchangeEngine, Warning, "A translation is currently synchronous and cannot be cancelled right now.");
				return false;
			}

			// Re-check now that we hold CancelLock: the translation may have finished (and cleared
			// bExecuting) while we were acquiring the lock - Execute() and the CancellableExecute()
			// completion handler both finalize bExecuting under this same lock.
			if (!bExecuting.load())
			{
				UE_LOGF(LogInterchangeEngine, Warning, "No cancellable translation is running. Aborting...");
				return false;
			}

			TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper = GetValidAsyncHelper();
			if (!AsyncHelper)
			{
				return false;
			}

			Translator = Cast<UInterchangeCancellableTranslator>(AsyncHelper->Translators[SourceIndex].Get());

			if (!Translator)
			{
				UE_LOGF(LogInterchangeEngine, Warning, "Translator does not support cancellation.");
				return false;
			}

			// bCancelCleanupPending covers the window after a previous cancel's cleanup task has already
			// reset the translator's own flag (ResetCancelRequest()) but hasn't yet finished resetting this
			// task's own SharedPromise/bExecuting - IsCancelRequested() alone goes false too early for that
			// window, which would otherwise let a second CancelTask() act on an already-finished cancellation.
			if (Translator->IsCancelRequested() || bCancelCleanupPending)
			{
				UE_LOGF(LogInterchangeEngine, Warning, "Task is already cancelling.");
				return false;
			}

			//Verify if the task was cancel
			if (AsyncHelper->bCancel)
			{
				return false;
			}

			// Claim this cancellation now rather than later: CancelLock is recursive, so a reentrant
			// CancelTask() on this thread would otherwise sail past the IsCancelRequested()/
			// bCancelCleanupPending check that already ran.
			bCancelCleanupPending = true;

			{
				FScopeLock BaseNodeContainerScopeLock(&AsyncHelper->GetBaseNodeContainerLock(SourceIndex));

				CachedBaseContainer = AsyncHelper->BaseNodeContainers[SourceIndex].Get();
				CachedBaseContainer->AddToRoot();

				// Recreate the AsyncHelper's BaseNodeContainer since the task has taken ownership of it
				AsyncHelper->BaseNodeContainers[SourceIndex] = TStrongObjectPtr<UInterchangeBaseNodeContainer>(NewObject<UInterchangeBaseNodeContainer>(GetTransientPackage(), NAME_None));
			}

			Private::ReplaceResults(AsyncHelper, CachedAssetImportResult, CachedSceneImportResult);

			// Still under CancelLock, atomically with bCancelCleanupPending above: CancellableExecute()'s
			// completion continuation takes the same lock and decides both whether to call ReleaseSource()
			// (from IsCancelRequested()) and who finishes the bookkeeping (from bCancelCleanupPending). If
			// those became visible to it at different times, a DoTranslate() finishing in the gap could be
			// seen as neither cancelled nor pending cleanup, and ReleaseSource() would never run.
			Translator->RequestCancel();
		}

		GCScopeGuard.Reset();

		// Weak references for FTaskTranslator/the translator: this cleanup task runs after CancelTask()
		// has returned, and nothing guarantees either is still around by then.
		// FutureToWaitOn is a deliberate exception - a *copy* of SharedFuture, not reached through
		// PinnedSelf: the queued translate still holds BaseNodeContainer by reference, so waiting for it
		// to finish must not depend on FTaskTranslator's own lifetime, or a task destroyed first would
		// let this cleanup free/GC the container while that translate might still be running.
		TSharedFuture<void> FutureToWaitOn = SharedFuture;
		TWeakPtr<FTaskTranslator, ESPMode::ThreadSafe> WeakSelf = AsWeak();
		TWeakObjectPtr<UInterchangeCancellableTranslator> WeakTranslator(Translator);

		// A dedicated thread, not AsyncTask()'s shared TaskGraph pool: FutureToWaitOn.Wait() below can
		// block for as long as the cancelled DoTranslate() keeps running (cooperative cancellation can't
		// bound that), and an unbounded wait has no business holding a worker shared with the rest of the
		// engine. The returned future is intentionally discarded - this cleanup is fire-and-forget.
		Async(EAsyncExecution::Thread, [FutureToWaitOn, WeakSelf, WeakTranslator, CachedBaseContainer, CachedAssetImportResult, CachedSceneImportResult]() mutable
			{
				FutureToWaitOn.Wait();

				{
					// Scoped tightly around the translator access, not held for the rest of this cleanup,
					// which doesn't touch any UObject.
					TOptional<FGCScopeGuard> ResetGCScopeGuard;
					if (!IsInGameThread())
					{
						ResetGCScopeGuard.Emplace();
					}

					// Independent of FTaskTranslator's own lifetime - otherwise a translator that outlives
					// this task would be left permanently "cancelled".
					if (UInterchangeCancellableTranslator* PinnedTranslator = WeakTranslator.Get())
					{
						PinnedTranslator->ResetCancelRequest();
					}
				}

				if (TSharedPtr<FTaskTranslator, ESPMode::ThreadSafe> PinnedSelf = WeakSelf.Pin())
				{
					// Only now is it safe for a new CancellableExecute() to reassign SharedPromise/
					// SharedFuture and start a new translation.
					FScopeLock ScopeLock(&PinnedSelf->CancelLock);
					PinnedSelf->SharedPromise.Reset();
					PinnedSelf->bExecuting.store(false);
					PinnedSelf->bCancelCleanupPending = false;
				}

				// FImportResult is an FGCObject; destroying the last reference runs
				// UGCObjectReferencer::RemoveObject(), which check()s that no GC marking pass is in
				// progress - unsafe on this worker thread with no GC guard held, so the reset is
				// dispatched to the game thread, where GC itself runs, instead. Moved into this closure,
				// not copied: the outer lambda's own copies must be gone before it returns, or whichever
				// of the two closures' teardowns drops the last reference could still be this one.
				AsyncTask(ENamedThreads::GameThread, [CachedBaseContainer, CachedAssetImportResult = MoveTemp(CachedAssetImportResult), CachedSceneImportResult = MoveTemp(CachedSceneImportResult)]() mutable
					{
						// Finalized only now, once the cancelled DoTranslate() has returned: the translator
						// writes into these results through the container cached by SetResultsContainer(), so
						// finalizing them any earlier would let observers of OnDone()/GetStatus() see results
						// still being added after "done". Game thread only: SetDone()'s off-game-thread branch
						// is gated by an ensure() that's unconditionally false.
						// Not part of GetCompletionTaskGraphEvent(), so WaitUntilDone() on these results can
						// return before this runs. Accepted: closing the dialog already waits for the cancelled
						// translation, which leaves only the ordering of two game thread tasks.
						CachedAssetImportResult->SetDone();
						CachedSceneImportResult->SetDone();

						CachedAssetImportResult.Reset();
						CachedSceneImportResult.Reset();

						CachedBaseContainer->RemoveFromRoot();
						CachedBaseContainer->MarkAsGarbage();
					});
			});

		return true;
	}
#endif //WITH_EDITOR

	TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> FTaskTranslator::GetValidAsyncHelper()
	{
		if (TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper = WeakAsyncHelper.Pin())
		{
			if (!AsyncHelper->Translators.IsValidIndex(SourceIndex))
			{
				return TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>();
			}

			bool bTaskContextIsValid = AsyncHelper->Translators[SourceIndex] != nullptr && AsyncHelper->Translators[SourceIndex]->SourceData != nullptr;
			bTaskContextIsValid &= AsyncHelper->IsBaseNodeContainerValid(SourceIndex);
			bTaskContextIsValid &= AsyncHelper->HasValidAssetImportResults();

			return bTaskContextIsValid ? AsyncHelper : TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>();
		}

		return TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>();
	}

#if WITH_EDITOR
	bool FTaskTranslator::SupportsCancellation() const
	{
		if (TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper = WeakAsyncHelper.Pin())
		{
			// Must match CancelTask()'s own preconditions - bExecuting (a translation is actually
			// running), !bRunSynchronous (CancelTask() can never succeed against a synchronous
			// translation, since ExecuteTranslation() holds CancelLock for the whole call), not already
			// cancelled or cancelling, and not already cancelled at the import level - or reporting true
			// here would offer a cancel that cannot work. Omits CancelTask()'s lock-acquisition checks
			// (TryLock, bSynchronousTranslationInProgress), which are inherently transient.
			if (AsyncHelper->bRunSynchronous || AsyncHelper->bCancel || !AsyncHelper->Translators.IsValidIndex(SourceIndex))
			{
				return false;
			}

			UInterchangeCancellableTranslator* Translator = Cast<UInterchangeCancellableTranslator>(AsyncHelper->Translators[SourceIndex].Get());
			return Translator != nullptr && !Translator->IsCancelRequested();
		}

		return false;
	}
#endif //WITH_EDITOR

}

