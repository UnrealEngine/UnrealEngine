// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Containers/AnsiString.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HAL/ThreadSafeCounter.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Trace/Trace.h"

// TraceAnalysis
#include "Trace/Analysis.h"
#include "Trace/Analyzer.h"
#include "Trace/DataStream.h"
#include "Trace/OutDataStream.h"
#include "Trace/TraceWriter.h"

#include <thread>

namespace UE::Insights::Automation
{

FString GetTraceServicesUnitTestBaseName();

////////////////////////////////////////////////////////////////////////////////////////////////////
// Thread groups
//
// The thread group of a thread is the GroupName field of its own $Trace.ThreadInfo event, so the event is
// self-contained: concurrently registering threads cannot end up in each other's group, whatever order their events
// reach the trace. Older runtimes wrapped the thread info events in $Trace.ThreadGroupBegin/ThreadGroupEnd events
// instead; analysis still groups the threads of such traces.
//
// At runtime the current group belongs to the thread that calls UE::Trace::ThreadGroupBegin and only applies to the
// threads that thread creates, which Core passes through FRunnableThread to the new thread's registration.
////////////////////////////////////////////////////////////////////////////////////////////////////

namespace ThreadGroupTestHelpers
{
	class FThreadGroupAnalyzer : public UE::Trace::IAnalyzer
	{
	public:
		virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
		{
			Context.InterfaceBuilder.RouteEvent(RouteId_ThreadGroupBegin, "$Trace", "ThreadGroupBegin");
			Context.InterfaceBuilder.RouteEvent(RouteId_ThreadGroupEnd, "$Trace", "ThreadGroupEnd");
		}

		virtual void OnThreadInfo(const FThreadInfo& ThreadInfo) override
		{
			const ANSICHAR* Name = ThreadInfo.GetName();
			if (Name != nullptr && *Name != '\0')
			{
				const ANSICHAR* GroupName = ThreadInfo.GetGroupName();
				ThreadGroupNames.Add(FAnsiString(Name), FAnsiString(GroupName ? GroupName : ""));
			}
		}

		virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
		{
			if (RouteId == RouteId_ThreadGroupBegin || RouteId == RouteId_ThreadGroupEnd)
			{
				++NumThreadGroupEvents;
			}
			return true;
		}

		/** Group name of each thread (empty if ungrouped), by thread name, as last reported. */
		TMap<FAnsiString, FAnsiString> ThreadGroupNames;
		int32 NumThreadGroupEvents = 0;

	private:
		enum : uint16
		{
			RouteId_ThreadGroupBegin,
			RouteId_ThreadGroupEnd,
		};
	};

	static bool AnalyzeTrace(const FString& TraceFile, FThreadGroupAnalyzer& Analyzer, FAutomationTestBase& Test)
	{
		UE::Trace::FFileDataStream DataStream;
		if (!DataStream.Open(*TraceFile))
		{
			Test.AddError(FString::Printf(TEXT("Failed to open the trace file \"%s\"."), *TraceFile));
			return false;
		}

		UE::Trace::FAnalysisContext Context;
		Context.AddAnalyzer(Analyzer);
		Context.Process(DataStream).Wait();
		return true;
	}

	static void TestThreadGroup(FAutomationTestBase& Test, const FThreadGroupAnalyzer& Analyzer, const ANSICHAR* ThreadName, const ANSICHAR* ExpectedGroupName)
	{
		const FAnsiString* GroupName = Analyzer.ThreadGroupNames.Find(FAnsiString(ThreadName));
		if (Test.TestNotNull(FString::Printf(TEXT("Thread \"%hs\" is registered"), ThreadName), GroupName))
		{
			Test.TestEqual(FString::Printf(TEXT("Group of thread \"%hs\""), ThreadName), FString(*GroupName), FString(ExpectedGroupName));
		}
	}

	static bool WriterSucceeded(UE::Trace::FTraceWriter& Writer, const FString& TraceFile, FAutomationTestBase& Test)
	{
		bool bSuccess = true;
		for (FString Error = Writer.GetLastError(); !Error.IsEmpty(); Error = Writer.GetLastError())
		{
			Test.AddError(FString::Printf(TEXT("FTraceWriter error for \"%s\": %s"), *TraceFile, *Error));
			bSuccess = false;
		}
		return bSuccess;
	}

	static FString MakeTraceFilePath(const TCHAR* Prefix)
	{
		IFileManager::Get().MakeDirectory(*FPaths::AutomationTransientDir(), true);
		return FPaths::Combine(FPaths::AutomationTransientDir(), FString::Printf(TEXT("%s_%s.utrace"), Prefix, *FGuid::NewGuid().ToString()));
	}
} // namespace ThreadGroupTestHelpers

////////////////////////////////////////////////////////////////////////////////////////////////////
// Group name on the thread info event (current runtimes)
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThreadGroupOnThreadInfoTest, GetTraceServicesUnitTestBaseName() + TEXT("ThreadGroup.GroupNameOnThreadInfo"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FThreadGroupOnThreadInfoTest::RunTest(const FString& Parameters)
{
	using namespace ThreadGroupTestHelpers;
	using namespace UE::Trace;

	const FString TraceFile = MakeTraceFilePath(TEXT("ThreadGroupOnThreadInfo"));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*TraceFile);
	};

	{
		FFileOutDataStream DataStream;
		if (!DataStream.Open(*TraceFile))
		{
			AddError(FString::Printf(TEXT("Failed to create the trace file \"%s\"."), *TraceFile));
			return false;
		}

		FTraceWriter Writer(DataStream);
		Writer.Begin();

		// RegisterThread writes the $Trace.ThreadInfo event of each thread (bShouldWriteThreadInfo defaults to true).
		// The thread info events of threads from different groups interleave, as when several threads create
		// threads at the same time. Each event carries its own group.
		Writer.RegisterThread("GroupA Thread 1", "GroupA");
		Writer.RegisterThread("GroupB Thread 1", "GroupB");
		Writer.RegisterThread("GroupA Thread 2", "GroupA");
		Writer.RegisterThread("Ungrouped Thread");

		// A non-empty GroupName field takes precedence over a group opened by the legacy events, while a thread with
		// no group of its own falls back to the open legacy group (which is what makes a trimmed old trace group).
		Writer.WriteThreadGroupBeginEvent("LegacyGroup");
		Writer.RegisterThread("Thread In Legacy Group Scope");
		Writer.RegisterThread("GroupB Thread 2", "GroupB");
		Writer.WriteThreadGroupEndEvent();

		Writer.End();
		if (!WriterSucceeded(Writer, TraceFile, *this))
		{
			return false;
		}
	}

	FThreadGroupAnalyzer Analyzer;
	if (!AnalyzeTrace(TraceFile, Analyzer, *this))
	{
		return false;
	}

	TestThreadGroup(*this, Analyzer, "GroupA Thread 1", "GroupA");
	TestThreadGroup(*this, Analyzer, "GroupA Thread 2", "GroupA");
	TestThreadGroup(*this, Analyzer, "GroupB Thread 1", "GroupB");
	TestThreadGroup(*this, Analyzer, "GroupB Thread 2", "GroupB");
	TestThreadGroup(*this, Analyzer, "Ungrouped Thread", "");
	TestThreadGroup(*this, Analyzer, "Thread In Legacy Group Scope", "LegacyGroup");

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Thread group begin/end events (older runtimes)
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThreadGroupLegacyEventsTest, GetTraceServicesUnitTestBaseName() + TEXT("ThreadGroup.LegacyGroupEvents"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FThreadGroupLegacyEventsTest::RunTest(const FString& Parameters)
{
	using namespace ThreadGroupTestHelpers;
	using namespace UE::Trace;

	const FString TraceFile = MakeTraceFilePath(TEXT("ThreadGroupLegacyEvents"));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*TraceFile);
	};

	{
		FFileOutDataStream DataStream;
		if (!DataStream.Open(*TraceFile))
		{
			AddError(FString::Printf(TEXT("Failed to create the trace file \"%s\"."), *TraceFile));
			return false;
		}

		FTraceWriter Writer(DataStream);
		Writer.Begin(ETraceWriterBeginOptions::None);

		// The $Trace events as older runtimes declared them: no GroupName field on ThreadInfo.
		const uint32 NewTraceEventId = Writer.DeclareEvent(ANSITEXTVIEW("$Trace"), ANSITEXTVIEW("NewTrace"), ETraceWriterEventFlags::NoSync)
			.Field(ANSITEXTVIEW("StartCycle"), ETraceWriterFieldType::Uint64)
			.Field(ANSITEXTVIEW("CycleFrequency"), ETraceWriterFieldType::Uint64)
			.Field(ANSITEXTVIEW("Endian"), ETraceWriterFieldType::Uint16)
			.Field(ANSITEXTVIEW("PointerSize"), ETraceWriterFieldType::Uint8)
			.Field(ANSITEXTVIEW("StartDateTime"), ETraceWriterFieldType::Float64)
			.End();

		const uint32 ThreadInfoEventId = Writer.DeclareEvent(ANSITEXTVIEW("$Trace"), ANSITEXTVIEW("ThreadInfo"), ETraceWriterEventFlags::NoSync)
			.Field(ANSITEXTVIEW("ThreadId"), ETraceWriterFieldType::Uint32)
			.Field(ANSITEXTVIEW("SystemId"), ETraceWriterFieldType::Uint32)
			.Field(ANSITEXTVIEW("SortHint"), ETraceWriterFieldType::Int32)
			.Field(ANSITEXTVIEW("Name"), ETraceWriterFieldType::AnsiString)
			.End();

		const uint32 ThreadGroupBeginEventId = Writer.DeclareEvent(ANSITEXTVIEW("$Trace"), ANSITEXTVIEW("ThreadGroupBegin"), ETraceWriterEventFlags::NoSync)
			.Field(ANSITEXTVIEW("Name"), ETraceWriterFieldType::AnsiString)
			.End();

		const uint32 ThreadGroupEndEventId = Writer.DeclareEvent(ANSITEXTVIEW("$Trace"), ANSITEXTVIEW("ThreadGroupEnd"), ETraceWriterEventFlags::NoSync)
			.End();

		auto RegisterThread = [&Writer](FAnsiStringView ThreadName)
		{
			constexpr uint32 SystemId = 0;
			constexpr uint32 Priority = FTraceWriterThreadInfo::UnknownPriority;
			constexpr bool bWriteThreadInfo = false;
			return Writer.RegisterThread(ThreadName, FAnsiStringView(), SystemId, Priority, FTraceWriterThreadInfo::DefaultAffinityMask, bWriteThreadInfo);
		};
		const uint32 MainThreadId = RegisterThread("MainThread");
		const uint32 GroupAThreadId = RegisterThread("GroupA Thread");
		const uint32 GroupBThread1Id = RegisterThread("GroupB Thread 1");
		const uint32 GroupBThread2Id = RegisterThread("GroupB Thread 2");
		const uint32 UngroupedThreadId = RegisterThread("Ungrouped Thread");

		auto WriteThreadInfoEvent = [&Writer, ThreadInfoEventId](uint32 ThreadId, const ANSICHAR* ThreadName)
		{
			Writer.WriteEvent(ThreadInfoEventId)
				.Field(0, ThreadId)
				.Field(1, uint32(0)) // SystemId
				.Field(2, int32(0)) // SortHint
				.Field(3, FAnsiStringView(ThreadName))
				.End();
		};
		auto WriteThreadGroupBeginEvent = [&Writer, ThreadGroupBeginEventId](const ANSICHAR* GroupName)
		{
			Writer.WriteEvent(ThreadGroupBeginEventId)
				.Field(0, FAnsiStringView(GroupName))
				.End();
		};
		auto WriteThreadGroupEndEvent = [&Writer, ThreadGroupEndEventId]()
		{
			Writer.WriteEvent(ThreadGroupEndEventId)
				.End();
		};

		Writer.SetCurrentThread(MainThreadId);
		Writer.WriteEvent(NewTraceEventId)
			.Field(0, uint64(1000)) // StartCycle
			.Field(1, uint64(1000 * 1000)) // CycleFrequency
			.Field(2, uint16(0x524d)) // Endian
			.Field(3, uint8(sizeof(void*))) // PointerSize
			.Field(4, 0.0) // StartDateTime
			.End();

		WriteThreadInfoEvent(MainThreadId, "MainThread");
		WriteThreadGroupBeginEvent("GroupA");
		WriteThreadInfoEvent(GroupAThreadId, "GroupA Thread");
		WriteThreadGroupEndEvent();
		WriteThreadInfoEvent(UngroupedThreadId, "Ungrouped Thread");
		WriteThreadGroupBeginEvent("GroupB");
		WriteThreadInfoEvent(GroupBThread1Id, "GroupB Thread 1");
		WriteThreadInfoEvent(GroupBThread2Id, "GroupB Thread 2");
		WriteThreadGroupEndEvent();

		Writer.End();
		if (!WriterSucceeded(Writer, TraceFile, *this))
		{
			return false;
		}
	}

	FThreadGroupAnalyzer Analyzer;
	if (!AnalyzeTrace(TraceFile, Analyzer, *this))
	{
		return false;
	}

	TestThreadGroup(*this, Analyzer, "MainThread", "");
	TestThreadGroup(*this, Analyzer, "GroupA Thread", "GroupA");
	TestThreadGroup(*this, Analyzer, "Ungrouped Thread", "");
	TestThreadGroup(*this, Analyzer, "GroupB Thread 1", "GroupB");
	TestThreadGroup(*this, Analyzer, "GroupB Thread 2", "GroupB");
	TestEqual(TEXT("Number of thread group events"), Analyzer.NumThreadGroupEvents, 4);

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Concurrent registration at runtime, through UE::Trace and FRunnableThread
//
// The group a thread belongs to is the group the creating thread had open when it created the thread. The creator's
// current group is thread-local, FRunnableThread::Create captures it onto the thread object before the platform thread
// starts, and FThreadManager::AddThread hands it to UE::Trace::ThreadRegister from the new thread. This test drives the
// real UE::Trace and FRunnableThread paths with several creators holding different groups open at the same time, and
// checks the handle each new thread captured (which is exactly what is passed to ThreadRegister): every thread is in its
// creator's group, no creator's group leaks to another, a thread that creates a thread does not pass on its own group,
// a thread with no group open creates ungrouped threads, and a self-registering thread is never captured by an open
// group on another thread. The group handles are compared instead of recording a trace, so there is nothing global or
// timing-dependent and the test cannot flake or disturb other tests sharing the process-wide trace state.
////////////////////////////////////////////////////////////////////////////////////////////////////

// The handles are only populated when tracing is compiled in, minimal tracing included; without it
// ThreadGroupGetCurrent always returns an empty handle and there is nothing to compare.
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED

namespace ThreadGroupTestHelpers
{
	constexpr int32 NumCreators = 4;
	constexpr int32 NumChildrenPerCreator = 4;
	constexpr double BarrierTimeoutSeconds = 30.0;

	static bool WaitForCounter(const FThreadSafeCounter& Counter, int32 Target)
	{
		const double EndTime = FPlatformTime::Seconds() + BarrierTimeoutSeconds;
		while (Counter.GetValue() < Target)
		{
			if (FPlatformTime::Seconds() > EndTime)
			{
				return false;
			}
			FPlatformProcess::Sleep(0.001f);
		}
		return true;
	}

	/** A trivial thread body: the test reads the group the thread captured from the thread object, it does not run anything. */
	class FNoopRunnable : public FRunnable
	{
	public:
		virtual uint32 Run() override { return 0; }
	};

	/** Records whether its thread had a current group of its own: being put in a group is not having that group open. */
	class FChildRunnable : public FRunnable
	{
	public:
		virtual uint32 Run() override
		{
			bHadCurrentGroup = UE::Trace::ThreadGroupGetCurrent().IsSet();
			return 0;
		}

		bool bHadCurrentGroup = false;
	};

	/** Opens a group, waits until every creator has its group open, then creates its child threads while they are all open. */
	class FCreatorRunnable : public FRunnable
	{
	public:
		FCreatorRunnable(const TCHAR* InGroupName, FThreadSafeCounter& InNumReady, FEvent& InStartEvent, FThreadSafeCounter& InNumDone, FEvent& InReleaseEvent)
			: GroupName(InGroupName)
			, NumReady(InNumReady)
			, StartEvent(InStartEvent)
			, NumDone(InNumDone)
			, ReleaseEvent(InReleaseEvent)
		{
		}

		virtual uint32 Run() override
		{
			UE::Trace::FThreadGroupScope GroupScope(*GroupName);
			OwnGroup = UE::Trace::ThreadGroupGetCurrent();

			// Every creator opens its group before any of them creates a thread, so all groups are open at once during creation.
			NumReady.Increment();
			StartEvent.Wait();

			// The running threads hold pointers to the runnables, so the array must not reallocate as it fills.
			TArray<FChildRunnable> Children;
			Children.Reserve(NumChildrenPerCreator);
			TArray<FRunnableThread*> ChildThreads;
			for (int32 ChildIndex = 0; ChildIndex < NumChildrenPerCreator; ++ChildIndex)
			{
				FChildRunnable& Child = Children.Emplace_GetRef();
				FRunnableThread* ChildThread = FRunnableThread::Create(&Child, *FString::Printf(TEXT("%s Child %d"), *GroupName, ChildIndex));
				if (ChildThread != nullptr)
				{
					ChildGroups.Add(ChildThread->GetTraceThreadGroup());
					ChildThreads.Add(ChildThread);
				}
			}

			for (FRunnableThread* ChildThread : ChildThreads)
			{
				ChildThread->WaitForCompletion();
				delete ChildThread;
			}
			for (const FChildRunnable& Child : Children)
			{
				NumChildrenWithCurrentGroup += Child.bHadCurrentGroup ? 1 : 0;
			}

			NumDone.Increment();

			// Hold the group open until the test has read every creator's handles, so the groups genuinely overlap.
			ReleaseEvent.Wait();
			return 0;
		}

		FString GroupName;
		UE::Trace::FThreadGroupHandle OwnGroup;
		TArray<UE::Trace::FThreadGroupHandle> ChildGroups;
		int32 NumChildrenWithCurrentGroup = 0;

	private:
		FThreadSafeCounter& NumReady;
		FEvent& StartEvent;
		FThreadSafeCounter& NumDone;
		FEvent& ReleaseEvent;
	};
} // namespace ThreadGroupTestHelpers

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThreadGroupRuntimeRegistrationTest, GetTraceServicesUnitTestBaseName() + TEXT("ThreadGroup.RuntimeConcurrentRegistration"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FThreadGroupRuntimeRegistrationTest::RunTest(const FString& Parameters)
{
	using namespace ThreadGroupTestHelpers;

	if (!FPlatformProcess::SupportsMultithreading())
	{
		AddInfo(TEXT("Skipped: the test needs real threads."));
		return true;
	}
	if (UE::Trace::ThreadGroupGetCurrent().IsSet())
	{
		AddError(TEXT("The test thread already has a thread group open."));
		return false;
	}

	FThreadSafeCounter NumReady;
	FThreadSafeCounter NumDone;
	FEvent* StartEvent = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* ReleaseEvent = FPlatformProcess::GetSynchEventFromPool(true);
	ON_SCOPE_EXIT
	{
		FPlatformProcess::ReturnSynchEventToPool(StartEvent);
		FPlatformProcess::ReturnSynchEventToPool(ReleaseEvent);
	};

	TArray<TUniquePtr<FCreatorRunnable>> Creators;
	TArray<FRunnableThread*> CreatorThreads;
	for (int32 CreatorIndex = 0; CreatorIndex < NumCreators; ++CreatorIndex)
	{
		Creators.Add(MakeUnique<FCreatorRunnable>(*FString::Printf(TEXT("TGTest Group %d"), CreatorIndex), NumReady, *StartEvent, NumDone, *ReleaseEvent));
	}

	// Releases every creator even if the test bails out early, so the joins below cannot hang.
	ON_SCOPE_EXIT
	{
		StartEvent->Trigger();
		ReleaseEvent->Trigger();
		for (FRunnableThread* CreatorThread : CreatorThreads)
		{
			CreatorThread->WaitForCompletion();
			delete CreatorThread;
		}
	};

	for (int32 CreatorIndex = 0; CreatorIndex < NumCreators; ++CreatorIndex)
	{
		FRunnableThread* CreatorThread = FRunnableThread::Create(Creators[CreatorIndex].Get(), *FString::Printf(TEXT("TGTest Creator %d"), CreatorIndex));
		if (CreatorThread == nullptr)
		{
			AddError(TEXT("Failed to create a creator thread."));
			return false;
		}
		CreatorThreads.Add(CreatorThread);
	}

	if (!WaitForCounter(NumReady, NumCreators))
	{
		AddError(TEXT("The creator threads did not open their groups in time."));
		return false;
	}

	// The groups the creators hold open are theirs alone: none of them is current on the test thread, and the creators,
	// created by the test thread with no group open, are in no group themselves.
	TestFalse(TEXT("A group open on another thread is not current on the test thread"), UE::Trace::ThreadGroupGetCurrent().IsSet());
	for (const FRunnableThread* CreatorThread : CreatorThreads)
	{
		TestFalse(TEXT("A creator thread is in no group"), CreatorThread->GetTraceThreadGroup().IsSet());
	}

	// Every group is open now; let the creators create their children at the same time.
	StartEvent->Trigger();
	if (!WaitForCounter(NumDone, NumCreators))
	{
		AddError(TEXT("The creator threads did not create their children in time."));
		return false;
	}

	// While every creator still holds its group open, a thread that registers itself (not created through FRunnableThread)
	// must not be captured by any of them, and a thread the test thread creates now is ungrouped.
	bool bSelfRegisteredThreadHadNoGroup = false;
	std::thread SelfRegisteringThread([&bSelfRegisteredThreadHadNoGroup]()
	{
		bSelfRegisteredThreadHadNoGroup = !UE::Trace::ThreadGroupGetCurrent().IsSet();
		UE::Trace::ThreadRegister(TEXT("TGTest SelfRegistered"), FPlatformTLS::GetCurrentThreadId());
	});
	SelfRegisteringThread.join();
	TestTrue(TEXT("A self-registering thread is not captured by a group open on another thread"), bSelfRegisteredThreadHadNoGroup);

	FNoopRunnable UngroupedRunnable;
	FRunnableThread* UngroupedThread = FRunnableThread::Create(&UngroupedRunnable, TEXT("TGTest Ungrouped"));
	if (TestNotNull(TEXT("The ungrouped thread was created"), UngroupedThread))
	{
		TestFalse(TEXT("A thread created with no group open is ungrouped"), UngroupedThread->GetTraceThreadGroup().IsSet());
		UngroupedThread->WaitForCompletion();
		delete UngroupedThread;
	}

	// Each creator holds a distinct group, and every child it created captured exactly that group.
	for (int32 CreatorIndex = 0; CreatorIndex < NumCreators; ++CreatorIndex)
	{
		const FCreatorRunnable& Creator = *Creators[CreatorIndex];
		TestTrue(FString::Printf(TEXT("Creator %d opened a group"), CreatorIndex), Creator.OwnGroup.IsSet());
		TestEqual(FString::Printf(TEXT("Creator %d created all its children"), CreatorIndex), Creator.ChildGroups.Num(), NumChildrenPerCreator);
		TestEqual(FString::Printf(TEXT("Children of creator %d with a current group of their own"), CreatorIndex), Creator.NumChildrenWithCurrentGroup, 0);

		for (int32 ChildIndex = 0; ChildIndex < Creator.ChildGroups.Num(); ++ChildIndex)
		{
			TestTrue(FString::Printf(TEXT("Child %d of creator %d is in its creator's group"), ChildIndex, CreatorIndex),
				Creator.ChildGroups[ChildIndex] == Creator.OwnGroup);
		}

		for (int32 OtherIndex = 0; OtherIndex < NumCreators; ++OtherIndex)
		{
			if (OtherIndex != CreatorIndex)
			{
				TestTrue(FString::Printf(TEXT("Group of creator %d differs from creator %d"), CreatorIndex, OtherIndex),
					Creator.OwnGroup != Creators[OtherIndex]->OwnGroup);
			}
		}
	}

	// Scoped groups nest on one thread and restore the previous group when they leave scope.
	{
		UE::Trace::FThreadGroupScope OuterScope(TEXT("TGTest Outer"));
		const UE::Trace::FThreadGroupHandle OuterGroup = UE::Trace::ThreadGroupGetCurrent();
		TestTrue(TEXT("The outer scope opened a group"), OuterGroup.IsSet());
		{
			UE::Trace::FThreadGroupScope InnerScope(TEXT("TGTest Inner"));
			TestTrue(TEXT("The inner scope opened a different group"), UE::Trace::ThreadGroupGetCurrent() != OuterGroup);
		}
		TestTrue(TEXT("The outer group is restored when the inner scope ends"), UE::Trace::ThreadGroupGetCurrent() == OuterGroup);
	}
	TestFalse(TEXT("No group is open when the scopes end"), UE::Trace::ThreadGroupGetCurrent().IsSet());

	// Plain ThreadGroupBegin/ThreadGroupEnd pairs nest the same way: the inner end restores the outer group instead of
	// clearing it, so a pair run from inside another (the task scheduler creating a worker from a blocking wait on this
	// thread, for instance, while a thread pool creates its workers) does not strip the group from the threads created
	// after it. A thread created after the inner pair is still in the outer group.
	{
		UE::Trace::ThreadGroupBegin(TEXT("TGTest Outer"));
		const UE::Trace::FThreadGroupHandle OuterGroup = UE::Trace::ThreadGroupGetCurrent();
		TestTrue(TEXT("The outer begin opened a group"), OuterGroup.IsSet());

		UE::Trace::ThreadGroupBegin(TEXT("TGTest Inner"));
		TestTrue(TEXT("The inner begin opened a different group"), UE::Trace::ThreadGroupGetCurrent() != OuterGroup);
		UE::Trace::ThreadGroupEnd();
		TestTrue(TEXT("The outer group is restored by the inner end"), UE::Trace::ThreadGroupGetCurrent() == OuterGroup);

		FNoopRunnable AfterInnerRunnable;
		FRunnableThread* AfterInnerThread = FRunnableThread::Create(&AfterInnerRunnable, TEXT("TGTest After Inner"));
		if (TestNotNull(TEXT("The thread created after the inner pair was created"), AfterInnerThread))
		{
			TestTrue(TEXT("A thread created after the inner pair is in the outer group"), AfterInnerThread->GetTraceThreadGroup() == OuterGroup);
			AfterInnerThread->WaitForCompletion();
			delete AfterInnerThread;
		}

		UE::Trace::ThreadGroupEnd();
	}
	TestFalse(TEXT("No group is open when the pairs end"), UE::Trace::ThreadGroupGetCurrent().IsSet());

	// An end without a begin leaves the thread with no group and does not disturb what follows.
	UE::Trace::ThreadGroupEnd();
	TestFalse(TEXT("An unmatched end leaves no group open"), UE::Trace::ThreadGroupGetCurrent().IsSet());
	{
		UE::Trace::FThreadGroupScope AfterUnmatchedScope(TEXT("TGTest After Unmatched"));
		TestTrue(TEXT("A group can be opened after an unmatched end"), UE::Trace::ThreadGroupGetCurrent().IsSet());
	}
	TestFalse(TEXT("No group is open after the scope that followed the unmatched end"), UE::Trace::ThreadGroupGetCurrent().IsSet());

	return !HasAnyErrors();
}

#endif // UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED

} // namespace UE::Insights::Automation
