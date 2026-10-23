// Copyright Epic Games, Inc. All Rights Reserved.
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
	// Only used by FTaskTranslator::CancelTask() (editor-only). Doesn't finalize the old
	// AssetImportResult/SceneImportResult - that's left to the caller, once AsyncHelperLock, CancelLock
	// and the GC guard are all released. Doesn't move their OnObjectDone/OnImportDone delegates onto
	// these new ones either: FImportResult::DoneCallback is private with no API to move it, so splitting
	// the public delegates off alone would drop part of a single logical completion notification. These
	// new objects exist only to keep AssetImportResult/SceneImportResult non-null for code that
	// dereferences them unconditionally (see #interchange_sync_todo, UE-404942).
	void ReplaceResults(TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>& AsyncHelper)
	{
		AsyncHelper->AssetImportResult = MakeShared<FImportResult>();
		AsyncHelper->AssetImportResult->SetAsyncHelper(AsyncHelper);

		AsyncHelper->SceneImportResult = MakeShared<FImportResult>();
		AsyncHelper->SceneImportResult->SetAsyncHelper(AsyncHelper);

		AsyncHelper->AssetImportResult->SetInProgress();
		AsyncHelper->SceneImportResult->SetInProgress();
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
		Translator->SetResultsContainer(AsyncHelper->AssetImportResult->GetResults());

		UInterchangeBaseNodeContainer* BaseNodeContainer = nullptr;
		{
			FScopeLock ScopeLock(&AsyncHelperLock);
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

		Translator->SetResultsContainer(AsyncHelper->AssetImportResult->GetResults());

		UInterchangeBaseNodeContainer* BaseNodeContainer = nullptr;
		{
			FScopeLock ScopeLock(&AsyncHelperLock);
			BaseNodeContainer = AsyncHelper->BaseNodeContainers[this->SourceIndex].Get();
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
			// Scoped to end before SetDone() below (which runs arbitrary external callback code):
			// FScopeTryLock has no manual Unlock(), so the block ends here instead.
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

			// Claim this cancellation before SetDone() below runs arbitrary user code: both CancelLock and
			// AsyncHelperLock are recursive, so a reentrant CancelTask() from inside that callback would
			// otherwise sail past the IsCancelRequested()/bCancelCleanupPending check that already ran.
			bCancelCleanupPending = true;

			// Take hold on the BaseContainer, the translator task and the translator.
			FScopeLock ScopeLock(&AsyncHelperLock);

			CachedBaseContainer = AsyncHelper->BaseNodeContainers[SourceIndex].Get();
			CachedBaseContainer->AddToRoot();

			// Recreate the AsyncHelper's BaseNodeContainer since the task has taken ownership of it
			AsyncHelper->BaseNodeContainers[SourceIndex] = TStrongObjectPtr<UInterchangeBaseNodeContainer>(NewObject<UInterchangeBaseNodeContainer>(GetTransientPackage(), NAME_None));

			// #interchange_sync_todo (UE-404942): AssetImportResult/SceneImportResult are null between
			// this MoveTemp and ReplaceResults() below, a window AsyncHelperLock doesn't protect against
			// sibling FTaskTranslators of this same import.
			CachedAssetImportResult = MoveTemp(AsyncHelper->AssetImportResult);
			CachedSceneImportResult = MoveTemp(AsyncHelper->SceneImportResult);

			Private::ReplaceResults(AsyncHelper);

			// Still under CancelLock, atomically with bCancelCleanupPending above: CancellableExecute()'s
			// completion continuation takes the same lock and decides both whether to call ReleaseSource()
			// (from IsCancelRequested()) and who finishes the bookkeeping (from bCancelCleanupPending). If
			// those became visible to it at different times, a DoTranslate() finishing in the gap could be
			// seen as neither cancelled nor pending cleanup, and ReleaseSource() would never run.
			Translator->RequestCancel();
		}

		// CancelLock and AsyncHelperLock are both released now that the block above has ended; drop the GC
		// guard too before running external code below.
		GCScopeGuard.Reset();

		// Finalizing the original result objects fires their DoneCallback and remaining delegates, and
		// flips their status out of InProgress - a caller waiting on OnDone()/GetStatus() would otherwise
		// hang once this translation is cancelled. Must run on the game thread: SetDone()'s non-game-
		// thread branch is gated by an ensure() that's unconditionally false, so a non-game-thread
		// CancelTask() (supported here) dispatches instead.
		// Known gap, not fixed here: the translator still holds this same results container (see
		// SetResultsContainer() above) and DoTranslate() keeps running, cooperatively, until
		// FutureToWaitOn.Wait() below completes - so a completion observer reacting to SetDone() here can
		// see results still being appended after "done" fires.
		if (IsInGameThread())
		{
			CachedAssetImportResult->SetDone();
			CachedSceneImportResult->SetDone();
		}
		else
		{
			AsyncTask(ENamedThreads::GameThread, [CachedAssetImportResult, CachedSceneImportResult]()
				{
					CachedAssetImportResult->SetDone();
					CachedSceneImportResult->SetDone();
				});
		}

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
			bool bTaskContextIsValid = AsyncHelper->Translators.IsValidIndex(SourceIndex) && AsyncHelper->BaseNodeContainers.IsValidIndex(SourceIndex);
			if (!bTaskContextIsValid)
			{
				return TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>();
			}

			bTaskContextIsValid &= AsyncHelper->Translators[SourceIndex] != nullptr && AsyncHelper->Translators[SourceIndex]->SourceData != nullptr;
			bTaskContextIsValid &= AsyncHelper->BaseNodeContainers[SourceIndex].IsValid();
			// #interchange_sync_todo (UE-404942): unconditional dereference - AssetImportResult can be
			// transiently null while a sibling FTaskTranslator's CancelTask() is between MoveTemp()-ing
			// it out and ReplaceResults() replacing it.
			bTaskContextIsValid &= AsyncHelper->AssetImportResult->GetResults() != nullptr;

			return bTaskContextIsValid ? AsyncHelper : TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>();
		}

		return TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe>();
	}

#if WITH_EDITOR
	bool FTaskTranslator::CanCancelTask() const
	{
		if (TSharedPtr<FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper = WeakAsyncHelper.Pin())
		{
			// Must match CancelTask()'s own preconditions - bExecuting (a translation is actually
			// running), !bRunSynchronous (CancelTask() can never succeed against a synchronous
			// translation, since ExecuteTranslation() holds CancelLock for the whole call), not already
			// cancelled or cancelling, and not already cancelled at the import level - or reporting true
			// here would offer a cancel that cannot work. Omits CancelTask()'s lock-acquisition checks
			// (TryLock, bSynchronousTranslationInProgress), which are inherently transient.
			if (!bExecuting.load() || bCancelCleanupPending || AsyncHelper->bRunSynchronous || AsyncHelper->bCancel || !AsyncHelper->Translators.IsValidIndex(SourceIndex))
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

