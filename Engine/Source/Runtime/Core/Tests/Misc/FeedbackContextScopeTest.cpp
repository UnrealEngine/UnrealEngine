// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Misc/FeedbackContext.h"

#include "Async/Async.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/SlowTaskStack.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "TestHarness.h"
#include "Tests/EnsureScope.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogFeedbackContextScopeTest, Log, All);

namespace UE::FeedbackContextScopeTest
{

/** Contexts which were destroyed while a thread was in a call to them */
static std::atomic<int32> GNumDestroyedInUse = 0;

/** Counts the lines it is given, and keeps them out of the log */
class FCountingContext : public FFeedbackContext
{
public:
	virtual ~FCountingContext() override
	{
		if (NumCallsInProgress.load() != 0)
		{
			GNumDestroyedInUse.fetch_add(1);
		}
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		Count();
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category, double Time) override
	{
		Count();
	}

	virtual void SerializeRecord(const UE::FLogRecord& Record) override
	{
		Count();
	}

	int32 GetCount() const
	{
		return NumLines.load();
	}

	/** Makes every call take long enough for another thread to try to replace the context during it */
	bool bYieldInCall = false;

private:
	void Count()
	{
		NumCallsInProgress.fetch_add(1);
		NumLines.fetch_add(1);
		if (bYieldInCall)
		{
			FPlatformProcess::YieldThread();
		}
		NumCallsInProgress.fetch_sub(1);
	}

	std::atomic<int32> NumLines = 0;
	std::atomic<int32> NumCallsInProgress = 0;
};

/** Counts the lines it is given, then passes them on to what it stands in front of */
class FForwardingContext final : public FCountingContext
{
public:
	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		FCountingContext::Serialize(Message, Verbosity, Category);
		Beneath.Serialize(Message, Verbosity, Category);
	}

	virtual void SerializeRecord(const UE::FLogRecord& Record) override
	{
		FCountingContext::SerializeRecord(Record);
		Beneath.SerializeRecord(Record);
	}

private:
	UE::FOutputDeviceBeneathFeedbackContext Beneath{*this};
};

/** Counts the lines it is given, then passes them on to the context it was given, as code which assigns GWarn does */
class FLegacyForwardingContext final : public FCountingContext
{
public:
	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		FCountingContext::Serialize(Message, Verbosity, Category);
		Saved->Serialize(Message, Verbosity, Category);
	}

	virtual void SerializeRecord(const UE::FLogRecord& Record) override
	{
		FCountingContext::SerializeRecord(Record);
		Saved->SerializeRecord(Record);
	}

	FFeedbackContext* Saved = nullptr;
};

/** Says the user cancelled, to tell which context interaction goes to */
class FCancellingContext final : public FCountingContext
{
public:
	virtual bool ReceivedUserCancel() override
	{
		return true;
	}
};

/** Writes a line to GWarn from the calling thread */
static void Write()
{
	GWarn->Serialize(TEXT("Written to GWarn"), ELogVerbosity::Display, NAME_None);
}

static void WriteOnOtherThread()
{
	Async(EAsyncExecution::Thread, [] { Write(); }).Wait();
}

/** What GWarn converts to on a thread other than the calling one */
static FFeedbackContext* GetWarnOnOtherThread()
{
	FFeedbackContext* Warn = nullptr;
	Async(EAsyncExecution::Thread, [&Warn] { Warn = GWarn; }).Wait();
	return Warn;
}

} // namespace UE::FeedbackContextScopeTest

TEST_CASE("Core::Misc::FeedbackContextScope::Global")
{
	using namespace UE::FeedbackContextScopeTest;

	FFeedbackContext* const Original = GWarn;
	{
		FCountingContext Context;
		UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

		CHECK(GWarn == &Context);
		CHECK(GetWarnOnOtherThread() == &Context);

		Write();
		CHECK(Context.GetCount() == 1);
		WriteOnOtherThread();
		CHECK(Context.GetCount() == 2);

		UE_LOGF(LogFeedbackContextScopeTest, Warning, "Counted by the scope");
		CHECK(Context.GetCount() == 3);

		// Lines below Display do not go to the feedback context
		UE_LOGF(LogFeedbackContextScopeTest, Verbose, "Not counted by the scope");
		CHECK(Context.GetCount() == 3);

		// GWarn is the router, however it is used, and not the context in use
		FOutputDevice& Device = GWarn;
		Device.Log(TEXT("Written to GWarn as an output device"));
		CHECK(Context.GetCount() == 4);
		CHECK(static_cast<FFeedbackContext*>(&*GWarn) != &Context);
		CHECK(&Device == static_cast<FOutputDevice*>(&*GWarn));
	}
	CHECK(GWarn == Original);
}

TEST_CASE("Core::Misc::FeedbackContextScope::Thread")
{
	using namespace UE::FeedbackContextScopeTest;

	FFeedbackContext* const Original = GWarn;
	{
		FCountingContext ThreadContext;
		UE::FFeedbackContextScope ThreadScope(&ThreadContext, UE::EFeedbackContextThreads::Calling, UE::EFeedbackContextReplace::Output);

		CHECK(GWarn == &ThreadContext);
		CHECK(GetWarnOnOtherThread() == Original);

		{
			// A scope for every thread made later is used by the other threads, and is beneath the scope of the thread
			FCountingContext GlobalContext;
			UE::FFeedbackContextScope GlobalScope(&GlobalContext, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

			CHECK(GWarn == &ThreadContext);
			CHECK(GetWarnOnOtherThread() == &GlobalContext);

			Write();
			CHECK(ThreadContext.GetCount() == 1);
			CHECK(GlobalContext.GetCount() == 0);

			WriteOnOtherThread();
			CHECK(ThreadContext.GetCount() == 1);
			CHECK(GlobalContext.GetCount() == 1);

			UE::FOutputDeviceBeneathFeedbackContext BeneathThread(ThreadContext);
			BeneathThread.Log(TEXT("Written beneath the thread context"));
			CHECK(ThreadContext.GetCount() == 1);
			CHECK(GlobalContext.GetCount() == 2);

			{
				FCountingContext InnerThreadContext;
				UE::FFeedbackContextScope InnerThreadScope(&InnerThreadContext, UE::EFeedbackContextThreads::Calling, UE::EFeedbackContextReplace::Output);
				CHECK(GWarn == &InnerThreadContext);

				UE::FOutputDeviceBeneathFeedbackContext BeneathInner(InnerThreadContext);
				BeneathInner.Log(TEXT("Written beneath the inner thread context"));
				CHECK(InnerThreadContext.GetCount() == 0);
				CHECK(ThreadContext.GetCount() == 2);
			}
			CHECK(GWarn == &ThreadContext);
		}
	}
	CHECK(GWarn == Original);
}

TEST_CASE("Core::Misc::FeedbackContextScope::DestroyedInAnyOrder")
{
	using namespace UE::FeedbackContextScopeTest;

	UE::EFeedbackContextThreads Threads = UE::EFeedbackContextThreads::All;
	SECTION("Global")
	{
	}
	SECTION("Thread")
	{
		Threads = UE::EFeedbackContextThreads::Calling;
	}

	FFeedbackContext* const Original = GWarn;
	{
		FCountingContext Sink;
		UE::FFeedbackContextScope SinkScope(&Sink, Threads, UE::EFeedbackContextReplace::Output);

		FCountingContext Contexts[3];
		TOptional<UE::FFeedbackContextScope> Scopes[3];
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Scopes[Index].Emplace(&Contexts[Index], Threads, UE::EFeedbackContextReplace::Output);
		}
		UE::FOutputDeviceBeneathFeedbackContext BeneathLast(Contexts[2]);

		CHECK(GWarn == &Contexts[2]);
		BeneathLast.Log(TEXT("Written beneath the last context"));
		CHECK(Contexts[1].GetCount() == 1);

		// What is beneath the scope made after the one which is destroyed is what was beneath that one
		Scopes[1].Reset();
		CHECK(GWarn == &Contexts[2]);
		BeneathLast.Log(TEXT("Written beneath the last context"));
		CHECK(Contexts[1].GetCount() == 1);
		CHECK(Contexts[0].GetCount() == 1);

		Scopes[0].Reset();
		CHECK(GWarn == &Contexts[2]);
		BeneathLast.Log(TEXT("Written beneath the last context"));
		CHECK(Contexts[0].GetCount() == 1);
		CHECK(Sink.GetCount() == 1);

		Scopes[2].Reset();
		CHECK(GWarn == &Sink);

		// A context which is not in use writes to the one which is
		BeneathLast.Log(TEXT("Written by a context which is not in use"));
		CHECK(Sink.GetCount() == 2);
		CHECK(Contexts[2].GetCount() == 0);
	}
	CHECK(GWarn == Original);
}

TEST_CASE("Core::Misc::FeedbackContextScope::Null")
{
	using namespace UE::FeedbackContextScopeTest;

	UE::EFeedbackContextThreads Threads = UE::EFeedbackContextThreads::All;
	SECTION("Global")
	{
	}
	SECTION("Thread")
	{
		Threads = UE::EFeedbackContextThreads::Calling;
	}

	FCountingContext Outer;
	UE::FFeedbackContextScope OuterScope(&Outer, Threads, UE::EFeedbackContextReplace::Output);
	{
		UE::FFeedbackContextScope NoContext(nullptr, Threads, UE::EFeedbackContextReplace::Output);
		CHECK(GWarn == nullptr);
		CHECK_FALSE(GWarn);

		// Goes to GLog instead
		UE_LOGF(LogFeedbackContextScopeTest, Display, "Logged without a feedback context");
		GWarn->Log(TEXT("Written without a feedback context"));
		CHECK(Outer.GetCount() == 0);
	}
	CHECK(GWarn == &Outer);
}

TEST_CASE("Core::Misc::FeedbackContextScope::WritesNest")
{
	using namespace UE::FeedbackContextScopeTest;

	/** Logs a warning of its own, and writes to GWarn, for the first line it is given */
	class FLoggingContext final : public FCountingContext
	{
	public:
		virtual void SerializeRecord(const UE::FLogRecord& Record) override
		{
			FCountingContext::SerializeRecord(Record);
			if (GetCount() == 1)
			{
				UE_LOGF(LogFeedbackContextScopeTest, Warning, "Logged from within the feedback context");
				Write();
			}
		}
	};

	FLoggingContext Context;
	UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
	UE_LOGF(LogFeedbackContextScopeTest, Warning, "Logged to the feedback context");
	CHECK(Context.GetCount() == 3);
}

TEST_CASE("Core::Misc::FeedbackContextScope::Beneath")
{
	using namespace UE::FeedbackContextScopeTest;

	FCountingContext Sink;
	UE::FFeedbackContextScope SinkScope(&Sink, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

	FForwardingContext Global;
	UE::FFeedbackContextScope GlobalScope(&Global, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
	FForwardingContext Thread;
	UE::FFeedbackContextScope ThreadScope(&Thread, UE::EFeedbackContextThreads::Calling, UE::EFeedbackContextReplace::Output);

	// Through the context of the thread, then the global one, to the sink
	UE_LOGF(LogFeedbackContextScopeTest, Warning, "Logged to the context of the thread");
	CHECK(Thread.GetCount() == 1);
	CHECK(Global.GetCount() == 1);
	CHECK(Sink.GetCount() == 1);

	WriteOnOtherThread();
	CHECK(Thread.GetCount() == 1);
	CHECK(Global.GetCount() == 2);
	CHECK(Sink.GetCount() == 2);
}

TEST_CASE("Core::Misc::FeedbackContextScope::BeneathAContextWhichGWarnWasAssignedOver")
{
	using namespace UE::FeedbackContextScopeTest;

	FCountingContext Sink;
	UE::FFeedbackContextScope SinkScope(&Sink, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
	FForwardingContext Filter;
	UE::FFeedbackContextScope FilterScope(&Filter, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

	// The context which is assigned passes lines on to the one it replaced, which still writes beneath its scope
	FLegacyForwardingContext Assigned;
	Assigned.Saved = GWarn;
	REQUIRE(Assigned.Saved == &Filter);
	GWarn = &Assigned;

	Write();
	CHECK(Assigned.GetCount() == 1);
	CHECK(Filter.GetCount() == 1);
	CHECK(Sink.GetCount() == 1);

	GWarn = Assigned.Saved;
	Write();
	CHECK(Assigned.GetCount() == 1);
	CHECK(Filter.GetCount() == 2);
	CHECK(Sink.GetCount() == 2);
}

TEST_CASE("Core::Misc::FeedbackContextScope::AssigningGWarn")
{
	using namespace UE::FeedbackContextScopeTest;

	FFeedbackContext* const Original = GWarn;
	FCountingContext Assigned;

	SECTION("Without a scope")
	{
		GWarn = &Assigned;
		CHECK(GWarn == &Assigned);
		CHECK(GetWarnOnOtherThread() == &Assigned);
		Write();
		CHECK(Assigned.GetCount() == 1);
		GWarn = Original;
	}

	SECTION("Replaces the context of the innermost scope for every thread")
	{
		FCountingContext Sink;
		UE::FFeedbackContextScope SinkScope(&Sink, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
		FCountingContext Context;
		UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

		FFeedbackContext* const Saved = GWarn;
		GWarn = &Assigned;
		CHECK(GWarn == &Assigned);
		CHECK(GetWarnOnOtherThread() == &Assigned);
		WriteOnOtherThread();
		CHECK(Assigned.GetCount() == 1);
		CHECK(Context.GetCount() == 0);

		// It stands where the context of the scope did
		UE::FOutputDeviceBeneathFeedbackContext BeneathAssigned(Assigned);
		BeneathAssigned.Log(TEXT("Written beneath the assigned context"));
		CHECK(Sink.GetCount() == 1);

		GWarn = Saved;
		CHECK(GWarn == &Context);
	}

	SECTION("Replaces the context of the innermost scope of the thread, for its thread")
	{
		FCountingContext Context;
		UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::Calling, UE::EFeedbackContextReplace::Output);
		FFeedbackContext* const Saved = GWarn;
		GWarn = &Assigned;
		CHECK(GWarn == &Assigned);
		CHECK(GetWarnOnOtherThread() == Original);
		Write();
		CHECK(Assigned.GetCount() == 1);
		GWarn = Saved;
		CHECK(GWarn == &Context);
	}

	CHECK(GWarn == Original);
}

TEST_CASE("Core::Misc::FeedbackContextScope::Interaction")
{
	using namespace UE::FeedbackContextScopeTest;

	FFeedbackContext* const Original = GWarn;
	const bool bOriginalCancel = GWarn->ReceivedUserCancel();
	FCancellingContext Context;

	SECTION("A scope takes the lines only")
	{
		UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
		CHECK(GWarn->ReceivedUserCancel() == bOriginalCancel);
		Write();
		CHECK(Context.GetCount() == 1);
	}

	SECTION("A scope which replaces interaction")
	{
		UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::OutputAndInteraction);
		CHECK(GWarn->ReceivedUserCancel());
		{
			// A scope made after it which only takes the lines is passed over
			FCountingContext Lines;
			UE::FFeedbackContextScope LinesScope(&Lines, UE::EFeedbackContextThreads::Calling, UE::EFeedbackContextReplace::Output);
			CHECK(GWarn->ReceivedUserCancel());
			Write();
			CHECK(Lines.GetCount() == 1);
			CHECK(Context.GetCount() == 0);
		}
	}

	SECTION("A scope which replaces interaction with no context")
	{
		UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::OutputAndInteraction);
		CHECK(GWarn->ReceivedUserCancel());
		{
			UE::FFeedbackContextScope NullScope(nullptr, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::OutputAndInteraction);
			CHECK_FALSE(GWarn->ReceivedUserCancel());
		}
		CHECK(GWarn->ReceivedUserCancel());
	}

	SECTION("A context assigned to GWarn replaces interaction")
	{
		GWarn = &Context;
		CHECK(GWarn->ReceivedUserCancel());
		GWarn = Original;
	}

	CHECK(GWarn->ReceivedUserCancel() == bOriginalCancel);
}

TEST_CASE("Core::Misc::FeedbackContextScope::StateStaysWithGWarn")
{
	using namespace UE::FeedbackContextScopeTest;

	/** Keeps the warnings it is given in the history, as the contexts of the platforms do, and reports how it resolved them */
	class FHistoryContext final : public FFeedbackContext
	{
	public:
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			LastVerbosity = ResolveVerbosity(Verbosity);
			AddWarning(FString(Message));
		}

		// Any thread may log while this is in use for every thread
		std::atomic<ELogVerbosity::Type> LastVerbosity = ELogVerbosity::NoLogging;
	};

	FHistoryContext Context;
	const int32 NumWarningsBefore = GWarn->GetNumWarnings();
	const int32 NumTasksBefore = GWarn->GetScopeStack().Num();
	CHECK(Context.GetNumWarnings() == 0);

	{
		UE::FFeedbackContextScope Scope(&Context, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

		// The history a context in use adds to and reads is the one of GWarn
		GWarn->Serialize(TEXT("FeedbackContextScope test: kept in the history of GWarn"), ELogVerbosity::Warning, NAME_None);
		CHECK(GWarn->GetNumWarnings() == NumWarningsBefore + 1);
		CHECK(Context.GetNumWarnings() == NumWarningsBefore + 1);
		CHECK(Context.LastVerbosity.load() == (GWarn->TreatWarningsAsErrors ? ELogVerbosity::Error : ELogVerbosity::Warning));

		// So are the flags
		{
			TGuardValue<bool> TreatWarningsAsErrors(GWarn->TreatWarningsAsErrors, true);
			TGuardValue<bool> TreatErrorsAsWarnings(GWarn->TreatErrorsAsWarnings, false);
			GWarn->Serialize(TEXT("FeedbackContextScope test: resolved with the flags of GWarn"), ELogVerbosity::Warning, NAME_None);
			CHECK(Context.LastVerbosity.load() == ELogVerbosity::Error);
		}

		// And the slow tasks, whichever context they are given
		{
			FScopedSlowTask Task(1.0f);
			FScopedSlowTask TaskOfContext(1.0f, FText(), true, Context);
			const int32 NumTasks = IsInGameThread() ? 2 : 0;
			CHECK(GWarn->GetScopeStack().Num() == NumTasksBefore + NumTasks);
			CHECK(Context.GetScopeStack().Num() == NumTasksBefore + NumTasks);
		}
		CHECK(GWarn->GetScopeStack().Num() == NumTasksBefore);
	}

	// They stay once the context is no longer in use, when it has its own again
	CHECK(GWarn->GetNumWarnings() == NumWarningsBefore + 2);
	CHECK(Context.GetNumWarnings() == 0);
	CHECK(Context.GetScopeStack().Num() == 0);
}

TEST_CASE("Core::Misc::FeedbackContextScope::SlowTasksEndWithTheirContext")
{
	/** Gives out its stack of slow tasks, as the editor does to the window which shows them */
	class FStackContext final : public FFeedbackContext
	{
	public:
		TSharedPtr<FSlowTaskStack> ShareScopeStack() const
		{
			return GetScopeStackSharedPtr();
		}
	};

	// Slow tasks are only enabled on the game thread
	if (!IsInGameThread())
	{
		return;
	}

	TOptional<FStackContext> Context(InPlace);
	const TSharedPtr<FSlowTaskStack> Stack = Context->ShareScopeStack();
	REQUIRE(Stack.IsValid());
	CHECK(&Context->GetScopeStack() == Stack.Get());

	TOptional<FScopedSlowTask> Outer(InPlace, 1.0f, FText(), true, *Context);
	TOptional<FScopedSlowTask> Inner(InPlace, 1.0f, FText(), true, *Context);
	CHECK(Stack->Num() == 2);

	// A context destroyed with tasks open ends them, which leaves none in a stack held for longer than it exists
	{
		// The ensure may have fired earlier in the process, and is not to break into a debugger
		ResetEnsureState();
		FEnsureScopeNoBreak EnsureScope;
		Context.Reset();
		CHECK(EnsureScope.GetCount() == 1);
	}
	CHECK(Stack->Num() == 0);

	// And the tasks have nothing left to do with the context when they are destroyed
	{
		FEnsureScope EnsureScope;
		Inner.Reset();
		Outer.Reset();
		CHECK(EnsureScope.GetCount() == 0);
	}
	CHECK(Stack->Num() == 0);
}

TEST_CASE("Core::Misc::FeedbackContextScope::ContextIsNotDestroyedWhileInUse")
{
	using namespace UE::FeedbackContextScopeTest;

	constexpr int32 NumLoggingThreads = 4;
	constexpr int32 NumReplacingThreads = 2;
	constexpr int32 NumReplacements = 2000;

	if (!FPlatformProcess::SupportsMultithreading())
	{
		// The threads would run in place, and the ones which log only stop once the others have finished
		return;
	}

	GNumDestroyedInUse = 0;

	// Keeps the lines of the test out of the log while no other scope exists
	FCountingContext Sink;
	UE::FFeedbackContextScope SinkScope(&Sink, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);

	std::atomic<bool> bStop = false;
	std::atomic<int32> NumThreadLines = 0;
	TArray<TFuture<void>> Threads;

	for (int32 ThreadIndex = 0; ThreadIndex < NumLoggingThreads; ++ThreadIndex)
	{
		Threads.Add(Async(EAsyncExecution::Thread, [&bStop, &NumThreadLines]
			{
				// At least once, however late the thread starts, for there to be a line to count
				int32 Iteration = 0;
				do
				{
					UE_LOGF(LogFeedbackContextScopeTest, Warning, "Logged while the context is replaced");
					Write();

					if (Iteration % 16 == 0)
					{
						// Lines of this thread go to its own context, which passes them on to the global one
						FForwardingContext ThreadContext;
						UE::FFeedbackContextScope ThreadScope(&ThreadContext, UE::EFeedbackContextThreads::Calling, UE::EFeedbackContextReplace::Output);
						UE_LOGF(LogFeedbackContextScopeTest, Warning, "Logged to the context of the thread");
						NumThreadLines.fetch_add(ThreadContext.GetCount());
					}
					++Iteration;
				}
				while (!bStop.load());
			}));
	}

	// Each thread destroys its contexts as soon as their scopes are gone, in an order which differs from the one
	// they were made in, on a thread and between threads
	TArray<TFuture<void>> Replacers;
	for (int32 ThreadIndex = 0; ThreadIndex < NumReplacingThreads; ++ThreadIndex)
	{
		Replacers.Add(Async(EAsyncExecution::Thread, []
			{
				for (int32 Iteration = 0; Iteration < NumReplacements; ++Iteration)
				{
					TUniquePtr<FCountingContext> First = MakeUnique<FCountingContext>();
					TUniquePtr<FCountingContext> Second = MakeUnique<FCountingContext>();
					First->bYieldInCall = true;
					Second->bYieldInCall = true;
					TOptional<UE::FFeedbackContextScope> FirstScope(InPlace, First.Get(), UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
					TOptional<UE::FFeedbackContextScope> SecondScope(InPlace, Second.Get(), UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output);
					FPlatformProcess::YieldThread();
					if (Iteration % 2 == 0)
					{
						FirstScope.Reset();
						First.Reset();
					}
					SecondScope.Reset();
					Second.Reset();
					FirstScope.Reset();
					First.Reset();
				}
			}));
	}

	for (TFuture<void>& Replacer : Replacers)
	{
		Replacer.Wait();
	}
	bStop = true;
	for (TFuture<void>& Thread : Threads)
	{
		Thread.Wait();
	}

	CHECK(GNumDestroyedInUse.load() == 0);
	CHECK(NumThreadLines.load() > 0);
	CHECK(GWarn == &Sink);
}

#endif
