// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/FeedbackContext.h"

#include "Async/SharedMutex.h"
#include "CoreTypes.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "Logging/StructuredLog.h"
#include "Misc/App.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/OutputDeviceConsole.h"
#include "Misc/OutputDeviceHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/SlowTask.h"
#include "Misc/StringBuilder.h"
#include "Templates/Function.h"
#include "Templates/NoDestroy.h"

#include <atomic>

FFeedbackContext::FFeedbackContext()
{
	OwnState.ScopeStack = MakeShared<FSlowTaskStack>();
}

FFeedbackContext::~FFeedbackContext()
{
	const int32 NumOpenTasks = OwnState.ScopeStack->Num();
	const int32 NumLegacyTasks = OwnState.LegacyAPIScopes.Num();
	if (!ensureMsgf(NumOpenTasks == 0 && NumLegacyTasks == 0,
		TEXT("A feedback context is being destroyed with %d slow tasks open, and %d without a call to EndSlowTask"),
		NumOpenTasks, NumLegacyTasks))
	{
		EndOpenSlowTasks();
	}
}

void FFeedbackContext::EndOpenSlowTasks()
{
	// The stack may be held for longer than this exists, and a task in it refers to this.
	// Ending a task takes it out of the stack and leaves it with nothing to do with this when it is destroyed.
	FSlowTaskStack& Stack = *OwnState.ScopeStack;
	while (!Stack.IsEmpty())
	{
		Stack.Last()->Destroy();
	}
}

void FFeedbackContext::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category)
{
	Verbosity = ResolveVerbosity(Verbosity);
	if (IsRunningCommandlet())
	{
		if (Verbosity == ELogVerbosity::Error || Verbosity == ELogVerbosity::Warning)
		{
			AddToHistory(V, Verbosity, Category, -1.0);
		}
		if (GLogConsole && !GLog->IsRedirectingTo(GLogConsole))
		{
			GLogConsole->Serialize(V, Verbosity, Category);
		}
	}
	if (!GLog->IsRedirectingTo(this))
	{
		GLog->Serialize(V, Verbosity, Category);
	}
}

void FFeedbackContext::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time)
{
	Verbosity = ResolveVerbosity(Verbosity);
	if (IsRunningCommandlet())
	{
		if (Verbosity == ELogVerbosity::Error || Verbosity == ELogVerbosity::Warning)
		{
			AddToHistory(V, Verbosity, Category, Time);
		}
		if (GLogConsole && !GLog->IsRedirectingTo(GLogConsole))
		{
			GLogConsole->Serialize(V, Verbosity, Category, Time);
		}
	}
	if (!GLog->IsRedirectingTo(this))
	{
		GLog->Serialize(V, Verbosity, Category, Time);
	}
}

void FFeedbackContext::SerializeRecord(const UE::FLogRecord& Record)
{
	ELogVerbosity::Type Verbosity = ResolveVerbosity(Record.GetVerbosity());
	TOptional<UE::FLogRecord> RecordOverride;
	if (Record.GetVerbosity() != Verbosity)
	{
		RecordOverride = Record;
		RecordOverride->SetVerbosity(Verbosity);
	}
	if (IsRunningCommandlet())
	{
		if (Verbosity == ELogVerbosity::Error || Verbosity == ELogVerbosity::Warning)
		{
			AddRecordToHistory(RecordOverride.Get(Record));
		}
		if (GLogConsole && !GLog->IsRedirectingTo(GLogConsole))
		{
			GLogConsole->SerializeRecord(RecordOverride.Get(Record));
		}
	}
	if (!GLog->IsRedirectingTo(this))
	{
		GLog->SerializeRecord(RecordOverride.Get(Record));
	}
}

ELogVerbosity::Type FFeedbackContext::ResolveVerbosity(ELogVerbosity::Type Verbosity) const
{
	// The flags of GWarn apply to a context in use through it, as well as its own.
	const FFeedbackContext& Owner = GetState().Owner;
	if (Verbosity == ELogVerbosity::Error && (TreatErrorsAsWarnings || Owner.TreatErrorsAsWarnings))
	{
		// Only override the verbosity of errors if we are not currently handling a fatal failure.
		// Some of the codepaths invoked when handling critical/fatal errors might involve logging
		// the failure as an error along with some additional information, and we don't want to
		// suppress fatal failures.
		if (!GIsCriticalError)
		{
			return ELogVerbosity::Warning;
		}
	}
	if (Verbosity == ELogVerbosity::Warning && (TreatWarningsAsErrors || Owner.TreatWarningsAsErrors))
	{
		return ELogVerbosity::Error;
	}
	return Verbosity;
}

void FFeedbackContext::FormatLine(FStringBuilderBase& Out, const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time, ELogVerbosity::Type* OutVerbosity) const
{
	Verbosity = ResolveVerbosity(Verbosity);
	if (OutVerbosity)
	{
		*OutVerbosity = Verbosity;
	}
	if (FContextSupplier* Context = GetContext())
	{
		Out.Append(Context->GetContext()).Append(TEXTVIEW(" : "));
	}
	FOutputDeviceHelper::AppendFormatLogLine(Out, Verbosity, Category, V);
}

void FFeedbackContext::FormatRecordLine(FStringBuilderBase& Out, const UE::FLogRecord& Record, ELogVerbosity::Type* OutVerbosity) const
{
	ELogVerbosity::Type Verbosity = ResolveVerbosity(Record.GetVerbosity());
	if (OutVerbosity)
	{
		*OutVerbosity = Verbosity;
	}
	if (FContextSupplier* Context = GetContext())
	{
		Out.Append(Context->GetContext()).Append(TEXTVIEW(" : "));
	}
	FOutputDeviceHelper::AppendFormatLogLine(Out, Verbosity, Record.GetCategoryName());
	Record.FormatMessageTo(Out);
}

void FFeedbackContext::AddToHistory(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time)
{
	if (GIsCriticalError)
	{
		// Turn off the storing of Errors and Warnings when GIsCriticalError is true.
		// In a critical error (e.g. crash handling), it might be the case that Malloc is returning bad data,
		// so we want to avoid dynamic allocation (such as the construction of strings below) as much as possible.
		return;
	}
	TStringBuilder<512> Line;
	FormatLine(Line, V, Verbosity, Category, Time, &Verbosity);
	if (Verbosity == ELogVerbosity::Error)
	{
		AddError(FString(Line));
	}
	else
	{
		AddWarning(FString(Line));
	}
}

void FFeedbackContext::AddRecordToHistory(const UE::FLogRecord& Record)
{
	TStringBuilder<512> Line;
	ELogVerbosity::Type Verbosity;
	FormatRecordLine(Line, Record, &Verbosity);
	if (Verbosity == ELogVerbosity::Warning)
	{
		AddWarning(FString(Line));
	}
	else if (Verbosity == ELogVerbosity::Error)
	{
		AddError(FString(Line));
	}
}

bool FFeedbackContext::YesNof(const FText& Question)
{
	if (!GIsSilent && !FApp::IsUnattended())
	{
		FPlatformMisc::LowLevelOutputDebugString(*Question.ToString());
	}
	return false;
}

void FFeedbackContext::RequestUpdateUI(bool bForceUpdate)
{
	// Only update a maximum of 5 times a second
	static double MinUpdateTimeS = 0.2;

	static double LastUIUpdateTime = FPlatformTime::Seconds();
	const double CurrentTime = FPlatformTime::Seconds();

	if (bForceUpdate || CurrentTime - LastUIUpdateTime > MinUpdateTimeS)
	{
		LastUIUpdateTime = CurrentTime;
		UpdateUI();
	}
}

void FFeedbackContext::UpdateUI()
{
	ensure(IsInGameThread());

	FState& State = GetState();
	if (const FSlowTaskStack& Stack = *State.ScopeStack; Stack.Num() != 0)
	{
		// The context which owns the state is the one which shows its tasks.
		State.Owner.ProgressReported(Stack.GetProgressFraction(0), Stack[0]->GetCurrentMessage());
	}
}

void FFeedbackContext::StartSlowTask( const FText& Task, bool bShowCancelButton )
{
	// A context in use through GWarn is called by it, once it has recorded the task and told its subscribers.
	if (FState& State = GetState(); &State == &OwnState)
	{
		State.TaskName = Task;
		State.TaskGuid = FGuid::NewGuid();
		State.TaskStartTime = FPlatformTime::Seconds();
		GIsSlowTask = true;
		State.StartSlowTaskEvent.Broadcast(State.TaskName);
		State.StartSlowTaskWithGuidEvent.Broadcast(State.TaskGuid, State.TaskName);
	}
}

void FFeedbackContext::FinalizeSlowTask( )
{
	// A context in use through GWarn is called by it, which tells its subscribers once the context has returned.
	if (FState& State = GetState(); &State == &OwnState)
	{
		const double TaskDuration = FPlatformTime::Seconds() - State.TaskStartTime;
		State.FinalizeSlowTaskEvent.Broadcast(State.TaskName, TaskDuration);
		State.FinalizeSlowTaskWithGuidEvent.Broadcast(State.TaskGuid, State.TaskName);
		GIsSlowTask = false;
	}
}

/**** Begin legacy API ****/
void FFeedbackContext::BeginSlowTask( const FText& Task, bool ShowProgressDialog, bool bShowCancelButton )
{
	ensure(IsInGameThread());

	FState& State = GetState();
	TUniquePtr<FSlowTask> NewScope(new FSlowTask(0, Task, true, State.Owner));
	if (ShowProgressDialog)
	{
		NewScope->MakeDialogDelayed(3.0f, bShowCancelButton);
	}

	NewScope->Initialize();
	State.LegacyAPIScopes.Add(MoveTemp(NewScope));
}

void FFeedbackContext::UpdateProgress( int32 Numerator, int32 Denominator )
{
	ensure(IsInGameThread());

	FState& State = GetState();
	if (State.LegacyAPIScopes.Num() != 0)
	{
		FSlowTask& Task = *State.LegacyAPIScopes.Last();
		Task.TotalAmountOfWork = (float)Denominator;
		Task.CompletedWork = (float)Numerator;
		Task.CurrentFrameScope = (float)(Denominator - Numerator);
		Task.TickProgress();
	}
}

void FFeedbackContext::StatusUpdate( int32 Numerator, int32 Denominator, const FText& StatusText )
{
	ensure(IsInGameThread());

	FState& State = GetState();
	if (State.LegacyAPIScopes.Num() != 0)
	{
		if (Numerator > 0 && Denominator > 0)
		{
			UpdateProgress(Numerator, Denominator);
		}
		State.LegacyAPIScopes.Last()->FrameMessage = StatusText;
		RequestUpdateUI();
	}
}

void FFeedbackContext::StatusForceUpdate( int32 Numerator, int32 Denominator, const FText& StatusText )
{
	ensure(IsInGameThread());

	FState& State = GetState();
	if (State.LegacyAPIScopes.Num() != 0)
	{
		UpdateProgress(Numerator, Denominator);
		State.LegacyAPIScopes.Last()->FrameMessage = StatusText;
		UpdateUI();
	}
}

void FFeedbackContext::EndSlowTask()
{
	ensure(IsInGameThread());

	FState& State = GetState();
	check(State.LegacyAPIScopes.Num() != 0);
	State.LegacyAPIScopes.Last()->Destroy();
	State.LegacyAPIScopes.Pop();
}
/**** End legacy API ****/

bool FFeedbackContext::IsPlayingInEditor() const
{
	return GIsPlayInEditorWorld;
}

void FFeedbackContext::ProgressReported( const float TotalProgressInterp, FText DisplayMessage )
{
	if (TotalProgressInterp > 0)
	{
		FCoreDelegates::ApplicationHeartbeat.Broadcast();
	}
}

namespace UE::Core::Private
{

/** What every thread shares. The context is read without the lock by the conversion of GWarn to a pointer. */
struct FFeedbackContextGlobalState
{
	/** Held shared while a context is written to, and exclusively to replace a context, of every thread or of one. */
	FSharedMutex Mutex;
	/** The context of the innermost scope for every thread, or the one assigned to GWarn when there is none. */
	std::atomic<FFeedbackContext*> Context = nullptr;
	/** The innermost scope for every thread. */
	FFeedbackContextScope* Innermost = nullptr;
};

/** Written by its thread only, with the lock held exclusively, so its thread reads it without the lock. */
struct FFeedbackContextThreadState
{
	/** The context of the thread while it has a scope, which may be null. */
	FFeedbackContext* Context = nullptr;
	/** The innermost scope of the thread. */
	FFeedbackContextScope* Innermost = nullptr;
	/** How many calls into a context the thread is in. The outermost one holds the lock. */
	int32 CallDepth = 0;
};

static constinit FFeedbackContextGlobalState GFeedbackContextState;
static thread_local constinit FFeedbackContextThreadState GFeedbackContextThreadState;

struct FFeedbackContextRouterState
{
	/** Holds the lock shared for a call, once however deeply the thread nests them, as the lock is not recursive. */
	class FCallScope
	{
	public:
		explicit FCallScope(FFeedbackContextThreadState& InThreadState)
			: ThreadState(InThreadState)
		{
			if (ThreadState.CallDepth++ == 0)
			{
				GFeedbackContextState.Mutex.LockShared();
			}
		}

		~FCallScope()
		{
			if (--ThreadState.CallDepth == 0)
			{
				GFeedbackContextState.Mutex.UnlockShared();
			}
		}

	private:
		FFeedbackContextThreadState& ThreadState;
	};

	class FReplaceScope
	{
	public:
		explicit FReplaceScope(const FFeedbackContextThreadState& ThreadState)
		{
			// The lock cannot be upgraded, and the context being replaced is in use further up this call stack.
			checkf(ThreadState.CallDepth == 0,
				TEXT("The feedback context cannot be replaced from within a line written to it."));
			GFeedbackContextState.Mutex.Lock();
		}

		~FReplaceScope()
		{
			GFeedbackContextState.Mutex.Unlock();
		}
	};

	AUTORTFM_OPEN static FFeedbackContextRouter& GetRouter()
	{
		// Threads may log for as long as the process exists.
		static TNoDestroy<FFeedbackContextRouter> Router{FFeedbackContextRouter::FPrivateToken{}};
		return *Router;
	}

	static FFeedbackContext* GetCurrent(const FFeedbackContextThreadState& ThreadState)
	{
		return ThreadState.Innermost
			? ThreadState.Context
			: GFeedbackContextState.Context.load(std::memory_order_acquire);
	}

	static FFeedbackContext* Get()
	{
		return GetCurrent(GFeedbackContextThreadState);
	}

	/** Makes Context use the state of GWarn in place of its own. Called with the lock held exclusively. */
	static void UseRouterState(FFeedbackContext& Context)
	{
		Context.CurrentState.store(&GetRouter().OwnState, std::memory_order_relaxed);
	}

	static void Set(FFeedbackContext* Context)
	{
		checkf(Context != &GetRouter(),
			TEXT("GWarn cannot be assigned to itself: assign the pointer it converts to, not its address."));
		FFeedbackContextThreadState& ThreadState = GFeedbackContextThreadState;
		FReplaceScope Lock(ThreadState);
		if (Context)
		{
			Context->bAssignedToGWarn = true;
			UseRouterState(*Context);
		}
		if (ThreadState.Innermost)
		{
			ThreadState.Context = Context;
		}
		else
		{
			GFeedbackContextState.Context.store(Context, std::memory_order_release);
		}
	}

	/**
	 * Calls Visit with every context the calling thread may use, from the one in use outwards, and the scope which
	 * holds it, which is null for the context assigned to GWarn outside of any scope. The context of a scope is the one
	 * the scope installed unless GWarn was assigned since. Stops when Visit returns false. Called with the lock held.
	 */
	template <typename VisitType>
	static void VisitContexts(const FFeedbackContextThreadState& ThreadState, VisitType&& Visit)
	{
		FFeedbackContext* Context = ThreadState.Context;
		for (const FFeedbackContextScope* Scope = ThreadState.Innermost; Scope; Scope = Scope->Outer)
		{
			if (!Visit(Scope, Context))
			{
				return;
			}
			Context = Scope->Replaced;
		}
		Context = GFeedbackContextState.Context.load(std::memory_order_acquire);
		for (const FFeedbackContextScope* Scope = GFeedbackContextState.Innermost; Scope; Scope = Scope->Outer)
		{
			if (!Visit(Scope, Context))
			{
				return;
			}
			Context = Scope->Replaced;
		}
		Visit(nullptr, Context);
	}

	/**
	 * The context beneath Above, or the one in use when Above is not; null for none. Called with the lock held.
	 *
	 * Above is found by the scope which installed it too: code which assigns GWarn over the context of a scope,
	 * and passes lines on to the context it saved, has to reach what is beneath the scope and not itself.
	 */
	static FFeedbackContext* GetBeneath(const FFeedbackContextThreadState& ThreadState, const FFeedbackContext* Above)
	{
		bool bFound = false;
		FFeedbackContext* Beneath = nullptr;
		VisitContexts(ThreadState,
			[Above, &bFound, &Beneath](const FFeedbackContextScope* Scope, FFeedbackContext* Context)
			{
				if (bFound)
				{
					Beneath = Context;
					return false;
				}
				bFound = Context == Above || (Scope && Scope->Installed == Above);
				return true;
			});
		return bFound ? Beneath : GetCurrent(ThreadState);
	}

	/**
	 * Calls Function with the context in use for the calling thread, or with the one beneath Above when it is given,
	 * and with GLog when there is no such context.
	 */
	AUTORTFM_OPEN static void Write(const FFeedbackContext* Above, TFunctionRef<void (FOutputDevice& Device)> Function)
	{
		{
			FFeedbackContextThreadState& ThreadState = GFeedbackContextThreadState;
			FCallScope Lock(ThreadState);
			if (FFeedbackContext* const Context = Above ? GetBeneath(ThreadState, Above) : GetCurrent(ThreadState))
			{
				Function(*Context);
				return;
			}
		}

		// Called without the lock, which only keeps a context from being replaced.
		Function(*GLog);
	}

	/**
	 * The innermost context which replaces interaction, or null, which is also what a scope that replaces interaction
	 * with no context gives. It is called after the lock is released.
	 */
	AUTORTFM_OPEN static FFeedbackContext* GetInteraction()
	{
		FFeedbackContextThreadState& ThreadState = GFeedbackContextThreadState;
		FCallScope Lock(ThreadState);
		FFeedbackContext* Interaction = nullptr;
		VisitContexts(ThreadState, [&Interaction](const FFeedbackContextScope* Scope, FFeedbackContext* Context)
			{
				// A context assigned to GWarn replaces interaction, including one assigned over the context of a scope.
				const bool bAssignedToGWarn = !Scope || Context != Scope->Installed;
				const bool bScopeReplacesInteraction =
					Scope && Scope->Replace == EFeedbackContextReplace::OutputAndInteraction;
				if (bScopeReplacesInteraction || (Context && bAssignedToGWarn))
				{
					Interaction = Context;
					return false;
				}
				return true;
			});
		return Interaction;
	}

	static void Push(FFeedbackContextScope& NewScope, FFeedbackContext* Context)
	{
		checkf(Context != &GetRouter(),
			TEXT("GWarn cannot be put in use by a scope: it is what the scope applies to."));
		FFeedbackContextThreadState& ThreadState = GFeedbackContextThreadState;
		FReplaceScope Lock(ThreadState);
		NewScope.Installed = Context;
		if (Context)
		{
			// What is beneath a context is found by looking for the context, which has to be there once.
			checkf(!Context->bInUseByScope,
				TEXT("A feedback context can only be in use by one FFeedbackContextScope at a time."));
			Context->bInUseByScope = true;
			UseRouterState(*Context);
		}
		if (NewScope.Threads == EFeedbackContextThreads::Calling)
		{
			NewScope.Outer = ThreadState.Innermost;
			NewScope.Replaced = NewScope.Outer ? ThreadState.Context : nullptr;
			ThreadState.Innermost = &NewScope;
			ThreadState.Context = Context;
		}
		else
		{
			NewScope.Outer = GFeedbackContextState.Innermost;
			NewScope.Replaced = GFeedbackContextState.Context.load(std::memory_order_relaxed);
			GFeedbackContextState.Innermost = &NewScope;
			GFeedbackContextState.Context.store(Context, std::memory_order_release);
		}
		if (NewScope.Outer)
		{
			NewScope.Outer->Inner = &NewScope;
		}
	}

	/** @return Whether the context the scope installed was still in use, or the scope was not the innermost. */
	static bool Pop(FFeedbackContextScope& OldScope)
	{
		FFeedbackContextThreadState& ThreadState = GFeedbackContextThreadState;
		const bool bCallingThread = OldScope.Threads == EFeedbackContextThreads::Calling;
		checkf(!bCallingThread || OldScope.ThreadId == FPlatformTLS::GetCurrentThreadId(),
			TEXT("A feedback context scope for the calling thread must be destroyed by the thread which created it."));

		FReplaceScope Lock(ThreadState);
		bool bInstalledWasInUse = true;
		if (OldScope.Inner)
		{
			// Not the innermost: the scope made after this one now replaces what this one did.
			OldScope.Inner->Replaced = OldScope.Replaced;
			OldScope.Inner->Outer = OldScope.Outer;
		}
		else if (bCallingThread)
		{
			bInstalledWasInUse = ThreadState.Context == OldScope.Installed;
			ThreadState.Innermost = OldScope.Outer;
			ThreadState.Context = OldScope.Replaced;
		}
		else
		{
			bInstalledWasInUse = GFeedbackContextState.Context.load(std::memory_order_relaxed) == OldScope.Installed;
			GFeedbackContextState.Innermost = OldScope.Outer;
			GFeedbackContextState.Context.store(OldScope.Replaced, std::memory_order_release);
		}
		if (OldScope.Outer)
		{
			OldScope.Outer->Inner = OldScope.Inner;
		}
		if (FFeedbackContext* const Installed = OldScope.Installed)
		{
			Installed->bInUseByScope = false;
			if (!Installed->bAssignedToGWarn)
			{
				Installed->CurrentState.store(&Installed->OwnState, std::memory_order_relaxed);
			}
		}
		return bInstalledWasInUse;
	}
};

FGlobalWarnAdapter& FGlobalWarnAdapter::operator=(FFeedbackContext* Context)
{
	FFeedbackContextRouterState::Set(Context);
	return *this;
}

FGlobalWarnAdapter::operator FFeedbackContext*() const
{
	return FFeedbackContextRouterState::Get();
}

FGlobalWarnAdapter::operator UE::FFeedbackContextRouter&() const
{
	return FFeedbackContextRouterState::GetRouter();
}

FFeedbackContext& FGlobalWarnAdapter::operator*() const
{
	return FFeedbackContextRouterState::GetRouter();
}

} // UE::Core::Private

const FSlowTaskStack& FFeedbackContext::GetScopeStack() const
{
	return *GetState().ScopeStack;
}

namespace UE
{

using Core::Private::FFeedbackContextRouterState;

void FFeedbackContextRouter::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category)
{
	FFeedbackContextRouterState::Write(nullptr, [V, Verbosity, &Category](FOutputDevice& Device)
	{
		Device.Serialize(V, Verbosity, Category);
	});
}

void FFeedbackContextRouter::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time)
{
	FFeedbackContextRouterState::Write(nullptr, [V, Verbosity, &Category, Time](FOutputDevice& Device)
	{
		Device.Serialize(V, Verbosity, Category, Time);
	});
}

void FFeedbackContextRouter::SerializeRecord(const UE::FLogRecord& Record)
{
	FFeedbackContextRouterState::Write(nullptr, [&Record](FOutputDevice& Device)
	{
		Device.SerializeRecord(Record);
	});
}

void FFeedbackContextRouter::Flush()
{
	FFeedbackContextRouterState::Write(nullptr, [](FOutputDevice& Device)
	{
		Device.Flush();
	});
}

bool FFeedbackContextRouter::YesNof(const FText& Question)
{
	FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction();
	return Interaction ? Interaction->YesNof(Question) : FFeedbackContext::YesNof(Question);
}

bool FFeedbackContextRouter::ReceivedUserCancel()
{
	FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction();
	return Interaction ? Interaction->ReceivedUserCancel() : FFeedbackContext::ReceivedUserCancel();
}

FContextSupplier* FFeedbackContextRouter::GetContext() const
{
	const FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction();
	return Interaction ? Interaction->GetContext() : FFeedbackContext::GetContext();
}

void FFeedbackContextRouter::SetContext(FContextSupplier* InContext)
{
	if (FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction())
	{
		Interaction->SetContext(InContext);
	}
}

TWeakPtr<SBuildProgressWidget> FFeedbackContextRouter::ShowBuildProgressWindow()
{
	FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction();
	return Interaction ? Interaction->ShowBuildProgressWindow() : FFeedbackContext::ShowBuildProgressWindow();
}

void FFeedbackContextRouter::CloseBuildProgressWindow()
{
	if (FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction())
	{
		Interaction->CloseBuildProgressWindow();
	}
}

void FFeedbackContextRouter::StartSlowTask(const FText& Task, bool bShowCancelButton)
{
	// The task is recorded, and the subscribers of GWarn are told, before the context shows it
	// What it runs while it does may ask GWarn about the task.
	FFeedbackContext::StartSlowTask(Task, bShowCancelButton);
	if (FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction())
	{
		Interaction->StartSlowTask(Task, bShowCancelButton);
	}
}

void FFeedbackContextRouter::FinalizeSlowTask()
{
	// The reverse of StartSlowTask: the subscribers of GWarn are told once the context no longer shows the task.
	if (FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction())
	{
		Interaction->FinalizeSlowTask();
	}
	FFeedbackContext::FinalizeSlowTask();
}

void FFeedbackContextRouter::ProgressReported(const float TotalProgressInterp, FText DisplayMessage)
{
	// Unlike the start and the end of a task, GWarn keeps nothing about its progress.
	// The context which shows the task takes the place of the default behavior.
	if (FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction())
	{
		Interaction->ProgressReported(TotalProgressInterp, MoveTemp(DisplayMessage));
	}
	else
	{
		FFeedbackContext::ProgressReported(TotalProgressInterp, MoveTemp(DisplayMessage));
	}
}

bool FFeedbackContextRouter::IsPlayingInEditor() const
{
	const FFeedbackContext* const Interaction = FFeedbackContextRouterState::GetInteraction();
	return Interaction ? Interaction->IsPlayingInEditor() : FFeedbackContext::IsPlayingInEditor();
}

void FOutputDeviceBeneathFeedbackContext::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category)
{
	FFeedbackContextRouterState::Write(Context, [V, Verbosity, &Category](FOutputDevice& Device)
	{
		Device.Serialize(V, Verbosity, Category);
	});
}

void FOutputDeviceBeneathFeedbackContext::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time)
{
	FFeedbackContextRouterState::Write(Context, [V, Verbosity, &Category, Time](FOutputDevice& Device)
	{
		Device.Serialize(V, Verbosity, Category, Time);
	});
}

void FOutputDeviceBeneathFeedbackContext::SerializeRecord(const UE::FLogRecord& Record)
{
	FFeedbackContextRouterState::Write(Context, [&Record](FOutputDevice& Device)
	{
		Device.SerializeRecord(Record);
	});
}

void FOutputDeviceBeneathFeedbackContext::Flush()
{
	FFeedbackContextRouterState::Write(Context, [](FOutputDevice& Device)
	{
		Device.Flush();
	});
}

FFeedbackContextScope::FFeedbackContextScope(FFeedbackContext* Context, EFeedbackContextThreads InThreads, EFeedbackContextReplace InReplace)
	: ThreadId(FPlatformTLS::GetCurrentThreadId())
	, Threads(InThreads)
	, Replace(InReplace)
{
	FFeedbackContextRouterState::Push(*this, Context);
}

FFeedbackContextScope::~FFeedbackContextScope()
{
	// Checked without the lock, as reporting it logs. Nothing is left to handle.
	// The context which the scope replaced is in use again, in place of the one which was assigned.
	const bool bInstalledWasInUse = FFeedbackContextRouterState::Pop(*this);
	ensureMsgf(bInstalledWasInUse,
		TEXT("GWarn was assigned while a feedback context scope existed, and not restored before the scope ended."));
}

} // UE
