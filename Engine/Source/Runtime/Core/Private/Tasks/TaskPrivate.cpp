// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tasks/TaskPrivate.h"
#include "Tasks/Pipe.h"

#include "Async/TaskGraphInterfaces.h"

CORE_API bool GTaskGraphAlwaysWaitWithNamedThreadSupport = 0;
static FAutoConsoleVariableRef CVarTaskGraphAlwaysWaitWithNamedThreadSupport(
	TEXT("TaskGraph.AlwaysWaitWithNamedThreadSupport"),
	GTaskGraphAlwaysWaitWithNamedThreadSupport,
	TEXT("Default to pumping the named thread tasks when waiting on named threads to avoid potential deadlocks."),
	ECVF_ReadOnly
);

#if UE_TASK_TIMING_ENABLE
namespace FramePacing
{
	UE_TRACE_CHANNEL_DEFINE(FramePacingChannel, "@todo task timing - channel description");

	UE_TRACE_EVENT_BEGIN(FramePacing, Frame)
		UE_TRACE_EVENT_FIELD(uint64, FrameNumber)
	UE_TRACE_EVENT_END()

	UE_TRACE_EVENT_BEGIN(FramePacing, Event)
		UE_TRACE_EVENT_FIELD(uint64, StartTimestamp)
		UE_TRACE_EVENT_FIELD(uint64, EndTimestamp)
		UE_TRACE_EVENT_FIELD(bool, IsSlack)
	UE_TRACE_EVENT_END()
}
#endif

namespace UE::Tasks
{
	namespace Private
	{
		// Specific translate functions, defined below
		ENamedThreads::Type TranslatePriority(EExtendedTaskPriority Priority);
		ENamedThreads::Type TranslatePriority(ETaskPriority Priority);
		
		FExecutableTaskAllocator SmallTaskAllocator;
		FTaskEventBaseAllocator TaskEventBaseAllocator;

		void FTaskBase::ScheduleImpl(bool& bWakeUpWorker)
		{
			TaskTrace::Scheduled(GetTraceId());

			if (IsNamedThreadTask())
			{
				FTaskGraphInterface::Get().QueueTask(static_cast<FBaseGraphTask*>(this), true, TranslatePriority(ExtendedPriority));
				return;
			}
			
			// In case a thread is waiting on us to perform retraction, now is the time to try retraction again.
			// This needs to be before the launch as performing the execution can destroy the task.
			StateChangeEvent.NotifyWeak();

			// This needs to be the last line touching any of the task's properties.
			bWakeUpWorker |= LowLevelTasks::FScheduler::Get().TryLaunch(LowLevelTask, bWakeUpWorker ? LowLevelTasks::EQueuePreference::GlobalQueuePreference : LowLevelTasks::EQueuePreference::LocalQueuePreference, bWakeUpWorker);

			// Use-after-free territory, do not touch any of the task's properties here.
		}

		thread_local uint32 TaskRetractionRecursion = 0;

		bool IsThreadRetractingTask()
		{
			return TaskRetractionRecursion != 0;
		}

		struct FThreadLocalRetractionScope
		{
			FThreadLocalRetractionScope()
			{
				checkSlow(TaskRetractionRecursion != TNumericLimits<decltype(TaskRetractionRecursion)>::Max() - 1);
				++TaskRetractionRecursion;
			}

			~FThreadLocalRetractionScope()
			{
				checkSlow(TaskRetractionRecursion != 0);
				--TaskRetractionRecursion;
			}
		};

		bool FTaskBase::TryRetractAndExecute(FTimeout Timeout, uint32 RecursionDepth/* = 0*/)
		{
			if (IsCompleted() || Timeout.IsExpired())
			{
				return IsCompleted();
			}

			TRACE_CPUPROFILER_EVENT_SCOPE(FTaskBase::TryRetractAndExecute);

			if (!IsAwaitable())
			{
				UE_LOGF(LogTemp, Fatal, "Deadlock detected! A task can't be waited here, e.g. because it's being executed by the current thread");
				return false;
			}

			if (IsNamedThreadTask())
			{
				if (ExtendedPriority >= EExtendedTaskPriority::GameThreadNormalPri &&
					ExtendedPriority <= EExtendedTaskPriority::GameThreadHiPriLocalQueue &&
					IsInGameThread())
				{
					// Allow task retraction of game thread tasks on the game thread
				}
				else if (ExtendedPriority >= EExtendedTaskPriority::RenderThreadNormalPri &&
					ExtendedPriority <= EExtendedTaskPriority::RenderThreadHiPriLocalQueue &&
					IsInRenderingThread())
				{
					// Allow task retraction of rendering tasks on the rendering thread
				}
				else if (ExtendedPriority >= EExtendedTaskPriority::RHIThreadNormalPri &&
					ExtendedPriority <= EExtendedTaskPriority::RHIThreadHiPriLocalQueue &&
					IsInRHIThread())
				{
					// Allow task retraction of RHI tasks on the RHI thread
				}
				else
				{
					return false;
				}
			}

			// avoid stack overflow. is not expected in a real-life cases but happens in stress tests
			if (RecursionDepth == 200)
			{
				return false;
			}
			++RecursionDepth;

			// returns false if the task has passed "pre-scheduling" state: all (if any) prerequisites are completed
			auto IsLockedByPrerequisites = [this]
			{
				uint32 LocalNumLocks = NumLocks.load(std::memory_order_relaxed); // the order doesn't matter as this "happens before" task execution
				return LocalNumLocks != 0 && LocalNumLocks < ExecutionFlag;
			};

			if (IsLockedByPrerequisites())
			{
				// try to unlock the task. even if (some or all) prerequisites retraction fails we still proceed to try helping with other prerequisites or this task execution

			#if UE_TASK_TIMING_ENABLE
				// each prerequisite is only considered for retraction once. if retraction fails for a given prerequisite, it won't be performed again. 
				// this can be potentially improved by using a different container for prerequisites
				while (FTaskBase* Prerequisite = Prerequisites.GetNextForRetraction())
			#else
				// prerequisites are "consumed" here even if their retraction fails. this means that once prerequisite retraction failed, it won't be performed again. 
				// this can be potentially improved by using a different container for prerequisites
				for (FTaskBase* Prerequisite : Prerequisites.PopAll())
			#endif
				{
					// ignore if retraction failed, as this thread still can try to help with other prerequisites instead of being blocked in waiting
					Prerequisite->TryRetractAndExecute(Timeout, RecursionDepth);
					Prerequisite->Release();
				}
			}

			// If we don't have any more prerequisites, let TryUnlock
			// execute these to avoid any race condition where we could clear
			// the last reference before TryUnlock finishes and cause a use-after-free.
			// These are super fast to process anyway so we can just consider them done
			// for retraction purpose.
			if (ExtendedPriority == EExtendedTaskPriority::TaskEvent ||
				ExtendedPriority == EExtendedTaskPriority::Inline)
			{
				return true;
			}

			if (Timeout.IsExpired())
			{
				return IsCompleted();
			}

			{
				FThreadLocalRetractionScope ThreadLocalRetractionScope;

				// next we try to execute the task, despite we haven't verified that the task is unlocked. trying to obtain execution permission will fail in this case

				if (!TryExecuteTask())
				{
					return false; // still locked by prerequisites, or another thread managed to set execution flag first, or we're inside this task execution
					// we could try to help with nested tasks execution (the task execution could already spawned a couple of nested tasks sitting in the queue). 
					// it's unclear how important this is, but this would definitely lead to more complicated impl. we can revisit this once we see such instances in profiler captures
				}
			}

			TRACE_CPUPROFILER_EVENT_SCOPE(SuccessfulTaskRetraction);

			// the task was launched so the scheduler will handle the internal reference held by low-level task

			// retract nested tasks, if any
			{
				// keep trying retracting all nested tasks even if some of them fail, so the current worker can contribute instead of being blocked
				bool bSucceeded = true;
			#if UE_TASK_TIMING_ENABLE
				// each prerequisite is only considered for retraction once. if retraction fails for a given prerequisite, it won't be performed again. 
				// this can be potentially improved by using a different container for prerequisites
				while (FTaskBase* Prerequisite = Prerequisites.GetNextForRetraction())
			#else
				// prerequisites are "consumed" here even if their retraction fails. this means that once prerequisite retraction failed, it won't be performed again. 
				// this can be potentially improved by using a different container for prerequisites
				for (FTaskBase* Prerequisite : Prerequisites.PopAll())
			#endif
				{
					if (!Prerequisite->TryRetractAndExecute(Timeout, RecursionDepth))
					{
						bSucceeded = false;
					}
					Prerequisite->Release();
				}

				if (!bSucceeded)
				{
					return false;
				}
			}

			// at this point the task is executed and has no pending nested tasks, but still can be "not completed" (nested tasks can be 
			// in the process of completing it (setting the flag) concurrently), so the caller still has to wait for completion
			return true;
		}

		bool FTaskBase::Wait(FTimeout Timeout)
		{
			if (IsCompleted() || Timeout.IsExpired())
			{
				return IsCompleted();
			}

			TaskTrace::FWaitingScope WaitingScope(GetTraceId());
			TRACE_CPUPROFILER_EVENT_SCOPE(Tasks::Wait);

			return WaitImpl(Timeout);
		}

		bool ShouldForceWaitWithNamedThreadsSupport(EExtendedTaskPriority Priority);
		void FTaskBase::Wait()
		{
			if (GTaskGraphAlwaysWaitWithNamedThreadSupport || ShouldForceWaitWithNamedThreadsSupport(ExtendedPriority))
			{
				WaitWithNamedThreadsSupport();
			}
			else
			{
				WaitImpl(FTimeout::Never());
			}
		}

		void FTaskBase::WaitWithNamedThreadsSupport()
		{
			if (IsCompleted())
			{
				return;
			}

			TRACE_CPUPROFILER_EVENT_SCOPE(FTaskBase::WaitWithNamedThreadsSupport);
			TaskTrace::FWaitingScope WaitingScope(GetTraceId());

			TryRetractAndExecute(FTimeout::Never());

			if (IsCompleted())
			{
				return;
			}

			if (!TryWaitOnNamedThread())
			{
				WaitImpl(FTimeout::Never());
			}
		}

		bool FTaskBase::WaitImpl(FTimeout Timeout)
		{
		#if UE_TASK_TIMING_ENABLE
			bool bWasInTask = Timing::WaitForTaskBegin();
			ON_SCOPE_EXIT
			{
				if (bWasInTask)
				{
					Timing::WaitForTaskEnd(TimingNode);
				}
			};
		#endif

			while (true)
			{
				// ignore the result as we still have to make sure the task is completed upon returning from this function call
				TryRetractAndExecute(Timeout);

				// spin for a while with hope the task is getting completed right now, to avoid getting blocked by a pricey syscall
				const uint32 MaxSpinCount = 40;
				for (uint32 SpinCount = 0; SpinCount != MaxSpinCount && !IsCompleted() && !Timeout.IsExpired(); ++SpinCount)
				{
					FPlatformProcess::Yield(); // YieldThread() was much slower on some platforms with low core count and contention for CPU
				}

				if (IsCompleted() || Timeout.IsExpired())
				{
					return IsCompleted();
				}

				auto Token = StateChangeEvent.PrepareWait();

				// Important to check the condition a second time after PrepareWait has been called to make sure we don't
				// miss an important state change event.
				if (IsCompleted())
				{
					return true;
				}

				{
					TRACE_CPUPROFILER_EVENT_SCOPE(FTaskBase::WaitImpl_StateChangeEvent_WaitFor);

					// Always flush events before entering a wait to make sure there's nothing missing in Unreal Insights that could prevent us understanding what's going on.
					TRACE_CPUPROFILER_EVENT_FLUSH();
					StateChangeEvent.WaitFor(Token, Timeout.WillNeverExpire() ? UE::FMonotonicTimeSpan::Infinity() : UE::FMonotonicTimeSpan::FromSeconds(Timeout.GetRemainingSeconds()));
				}

				// Once the state of the task has changed (either closed or scheduled), it's time to do another round of retraction to help if possible.
			}
		}

		FTaskBase* FTaskBase::TryPushIntoPipe()
		{
			return GetPipe()->PushIntoPipe(*this);
		}

		void FTaskBase::StartPipeExecution()
		{
			GetPipe()->ExecutionStarted();
		}

		void FTaskBase::FinishPipeExecution()
		{
			GetPipe()->ExecutionFinished();
		}

		void FTaskBase::ClearPipe()
		{
			GetPipe()->ClearTask(*this);
		}
	
		// Stack overflow prevention for deep Close -> TryUnlock -> Close chains.
		// Track recursion depth per-thread; beyond MaxCloseRecursionDepth, defer
		// subsequent unlocks into a worklist drained iteratively at the outermost level.
		static constexpr int32 MaxCloseRecursionDepth = 128;

		struct FCloseOverflowState
		{
			int32 Depth = 0;
			TArray<FTaskBase*> Pending;
		};
		static thread_local FCloseOverflowState CloseOverflow;

		void FTaskBase::Close()
		{
			TASKGRAPH_VERBOSE_EVENT_SCOPE(FTaskBase::Close);
			checkSlow(!IsCompleted());

			++CloseOverflow.Depth;

			// Push the first subsequent to the local queue so we pick it up directly as our next task.
			// This saves us the cost of going to the global queue and performing a wake-up.
			// But if we're a task event, always wake up new workers because the current task could continue executing for a long time after the trigger.
			bool bWakeUpWorker = ExtendedPriority == EExtendedTaskPriority::TaskEvent;

		#if UE_TASK_TIMING_ENABLE
			//
			// If this task had nested tasks, we need a separate timing node to join all the nested tasks with its parent,
			// so that the final timing node for this task represents the completion of all tasks (the parent and all nested tasks).
			// 
			// Do this before closing the subsequents array, so that the TimingNode field does not mutate once the task is marked complete.
			//
			if (TimingNode && bHasNestedTasks)
			{
				Timing::SplitTask(TimingNode);
			}
		#endif

			auto LocalSubsequents = Subsequents.Close();

			if (LIKELY(CloseOverflow.Depth <= MaxCloseRecursionDepth))
			{
				for (FTaskBase* Subsequent : LocalSubsequents)
				{
					// bWakeUpWorker is passed by reference and is automatically set to true if we successfully schedule a task on the local queue.
					// so all the remaining ones are sent to the global queue.
					Subsequent->TryUnlock(bWakeUpWorker);
				}
			}
			else
			{
				for (FTaskBase* Subsequent : LocalSubsequents)
				{
					// Defer unlock to avoid stack overflow from deep recursion
					CloseOverflow.Pending.Add(Subsequent);
				}
			}

			// Clear the pipe after the task is completed (subsequents closed) so that any tasks part of the
			// pipe are not seen still being executed after FPipe::WaitUntilEmpty has returned.
			if (GetPipe() != nullptr)
			{
				ClearPipe();
			}

			// release nested tasks
			ReleasePrerequisites();

			TaskTrace::Completed(GetTraceId());

			// In case a thread is waiting on us to perform retraction, now is the time to try retraction again.
			StateChangeEvent.NotifyWeak();

			// The outermost Close on this thread drains any deferred unlocks iteratively.
			if (--CloseOverflow.Depth == 0 && CloseOverflow.Pending.Num() > 0)
			{
				// Always wake up workers, at this point we're long past the first element anyway
				bWakeUpWorker = true;

				TArray<FTaskBase*> Pending;

				// Bump Depth back to 1 during drain so recursive Close calls don't also try to drain.
				++CloseOverflow.Depth;
				while (CloseOverflow.Pending.Num())
				{
					// Backbuffer to maintain ordering without having to allocate for each iteration
					Swap(Pending, CloseOverflow.Pending);

					for (FTaskBase* Task : Pending)
					{
						// TryUnlock may recurse into Close, appending more items
						Task->TryUnlock(bWakeUpWorker);
					}

					Pending.Reset(); 
				}
				CloseOverflow.Pending.Empty(); // Don't leave an allocation when done
				--CloseOverflow.Depth;
			}
		}

		static thread_local FTaskBase* CurrentTask = nullptr;

		FTaskBase* GetCurrentTask()
		{
			return CurrentTask;
		}

		FTaskBase* ExchangeCurrentTask(FTaskBase* Task)
		{
			FTaskBase* PrevTask = CurrentTask;
			CurrentTask = Task;
			return PrevTask;
		}

		bool FTaskBase::TryWaitOnNamedThread()
		{
			// handle waiting only on a named thread and if not called from inside a task
			FTaskGraphInterface& TaskGraph = FTaskGraphInterface::Get();
			ENamedThreads::Type CurrentThread = TaskGraph.GetCurrentThreadIfKnown();
			if (CurrentThread <= ENamedThreads::ActualRenderingThread /* is a named thread? */ && !TaskGraph.IsThreadProcessingTasks(CurrentThread))
			{
				// execute other tasks of this named thread while waiting
				ETaskPriority Dummy;
				EExtendedTaskPriority LocalExtendedPriority;
				TranslatePriority(CurrentThread, Dummy, LocalExtendedPriority);

			#if UE_TASK_TIMING_ENABLE
				bool bWasInTask = Timing::WaitForTaskBegin();
			#endif

				auto TaskBody = [CurrentThread, &TaskGraph] { TaskGraph.RequestReturn(CurrentThread); };
				using FReturnFromNamedThreadTask = TExecutableTask<decltype(TaskBody)>;
				FReturnFromNamedThreadTask ReturnTask { TEXT("ReturnFromNamedThreadTask"), MoveTemp(TaskBody), ETaskPriority::High, LocalExtendedPriority, ETaskFlags::None };
				ReturnTask.AddPrerequisites(*this);
				ReturnTask.TryLaunch(sizeof(ReturnTask)); // the result doesn't matter

				TaskGraph.ProcessThreadUntilRequestReturn(CurrentThread);
				check(IsCompleted());

			#if UE_TASK_TIMING_ENABLE
				if (bWasInTask)
				{
					Timing::WaitForTaskEnd(TimingNode);
				}
			#endif

				return true;
			}

			return false;
		}
	}

	const TCHAR* ToString(EExtendedTaskPriority ExtendedPriority)
	{
		if (ExtendedPriority < EExtendedTaskPriority::None || ExtendedPriority >= EExtendedTaskPriority::Count)
		{
			return nullptr;
		}

		const TCHAR* ExtendedTaskPriorityToStr[] =
		{
			TEXT("None"),
			TEXT("Inline"),
			TEXT("TaskEvent"),

			TEXT("GameThreadNormalPri"),
			TEXT("GameThreadHiPri"),
			TEXT("GameThreadNormalPriLocalQueue"),
			TEXT("GameThreadHiPriLocalQueue"),

			TEXT("RenderThreadNormalPri"),
			TEXT("RenderThreadHiPri"),
			TEXT("RenderThreadNormalPriLocalQueue"),
			TEXT("RenderThreadHiPriLocalQueue"),

			TEXT("RHIThreadNormalPri"),
			TEXT("RHIThreadHiPri"),
			TEXT("RHIThreadNormalPriLocalQueue"),
			TEXT("RHIThreadHiPriLocalQueue")
		};
		return ExtendedTaskPriorityToStr[(int32)ExtendedPriority];
	}

	bool ToExtendedTaskPriority(const TCHAR* ExtendedPriorityStr, EExtendedTaskPriority& OutExtendedPriority)
	{
#define CONVERT_EXTENDED_TASK_PRIORITY(ExtendedTaskPriority)\
		if (FCString::Stricmp(ExtendedPriorityStr, ToString(EExtendedTaskPriority::ExtendedTaskPriority)) == 0)\
		{\
			OutExtendedPriority = EExtendedTaskPriority::ExtendedTaskPriority;\
			return true;\
		}

		CONVERT_EXTENDED_TASK_PRIORITY(None);
		CONVERT_EXTENDED_TASK_PRIORITY(Inline);
		CONVERT_EXTENDED_TASK_PRIORITY(TaskEvent);

		CONVERT_EXTENDED_TASK_PRIORITY(GameThreadNormalPri);
		CONVERT_EXTENDED_TASK_PRIORITY(GameThreadHiPri);
		CONVERT_EXTENDED_TASK_PRIORITY(GameThreadNormalPriLocalQueue);
		CONVERT_EXTENDED_TASK_PRIORITY(GameThreadHiPriLocalQueue);

		CONVERT_EXTENDED_TASK_PRIORITY(RenderThreadNormalPri);
		CONVERT_EXTENDED_TASK_PRIORITY(RenderThreadHiPri);
		CONVERT_EXTENDED_TASK_PRIORITY(RenderThreadNormalPriLocalQueue);
		CONVERT_EXTENDED_TASK_PRIORITY(RenderThreadHiPriLocalQueue);

		CONVERT_EXTENDED_TASK_PRIORITY(RHIThreadNormalPri);
		CONVERT_EXTENDED_TASK_PRIORITY(RHIThreadHiPri);
		CONVERT_EXTENDED_TASK_PRIORITY(RHIThreadNormalPriLocalQueue);
		CONVERT_EXTENDED_TASK_PRIORITY(RHIThreadHiPriLocalQueue);

#undef CONVERT_EXTENDED_TASK_PRIORITY

		return false;
	}

	FTaskPriorityCVar::FTaskPriorityCVar(const TCHAR* Name, const TCHAR* Help, ETaskPriority DefaultPriority, EExtendedTaskPriority DefaultExtendedPriority)
		: RawSetting(ConfigStringFromPriorities(DefaultPriority, DefaultExtendedPriority))
		, FullHelpText(CreateFullHelpText(Name, Help))
		, Variable(Name, RawSetting, *FullHelpText, FConsoleVariableDelegate::CreateRaw(this, &FTaskPriorityCVar::OnSettingChanged), ECVF_Default)
		, Priority(DefaultPriority)
		, ExtendedPriority(DefaultExtendedPriority)
	{
	}

	FString FTaskPriorityCVar::CreateFullHelpText(const TCHAR* Name, const TCHAR* OriginalHelp)
	{
		TStringBuilder<1024> TaskPriorities;
		for (int i = 0; i != (int)ETaskPriority::Count; ++i)
		{
			TaskPriorities.Append(ToString((ETaskPriority)i));
			TaskPriorities.Append(TEXT(", "));
		}
		TaskPriorities.RemoveSuffix(2); // remove the last ", "

		TStringBuilder<1024> ExtendedTaskPriorities;
		for (int i = 0; i != (int)EExtendedTaskPriority::Count; ++i)
		{
			ExtendedTaskPriorities.Append(ToString((EExtendedTaskPriority)i));
			ExtendedTaskPriorities.Append(TEXT(", "));
		}
		ExtendedTaskPriorities.RemoveSuffix(2); // remove the last ", "

		return FString::Printf(
			TEXT("%s\n")
			TEXT("Arguments are task priority and extended task priority (optional) separated by a space: [TaskPriority] [ExtendedTaskPriority]\n")
			TEXT("where TaskPriority is in [%s]\n")
			TEXT("and ExtendedTaskPriority is in [%s].\n")
			TEXT("Example: \"%s %s %s\" or \"%s\"")
			, OriginalHelp, *TaskPriorities, *ExtendedTaskPriorities, Name, ToString((ETaskPriority)0), ToString((EExtendedTaskPriority)0), ToString((ETaskPriority)0));
	}

	FString FTaskPriorityCVar::ConfigStringFromPriorities(ETaskPriority InPriority, EExtendedTaskPriority InExtendedPriority)
	{
		return FString{ ToString(InPriority) } + TEXT(" ") + ToString(InExtendedPriority);
	}

	void FTaskPriorityCVar::OnSettingChanged(IConsoleVariable* InVariable)
	{
		FString PriorityStr, ExtendedPriorityStr;
		static FString Delimiter{ " " };
		if (RawSetting.Split(Delimiter, &PriorityStr, &ExtendedPriorityStr))
		{
			verify(ToTaskPriority(*PriorityStr, Priority));
			verify(ToExtendedTaskPriority(*ExtendedPriorityStr, ExtendedPriority));
		}
		else
		{
			verify(ToTaskPriority(*RawSetting, Priority));
			ExtendedPriority = EExtendedTaskPriority::None;
		}
	}

	namespace Private
	{
		// task priority translation from the old API to the new API
		void TranslatePriority(ENamedThreads::Type ThreadType, ETaskPriority& OutPriority, EExtendedTaskPriority& OutExtendedPriority)
		{
			using namespace UE::Tasks;

			ENamedThreads::Type ThreadIndex = ENamedThreads::GetThreadIndex(ThreadType);
			if (ThreadIndex != ENamedThreads::AnyThread)
			{
				check(ThreadIndex == ENamedThreads::GameThread || ThreadIndex == ENamedThreads::ActualRenderingThread || ThreadIndex == ENamedThreads::RHIThread);
				EExtendedTaskPriority ConversionMap[] =
				{
					EExtendedTaskPriority::RHIThreadNormalPri,
					EExtendedTaskPriority::GameThreadNormalPri,
					EExtendedTaskPriority::RenderThreadNormalPri
				};
				OutExtendedPriority = ConversionMap[ThreadIndex - ENamedThreads::RHIThread];
				OutExtendedPriority = (EExtendedTaskPriority)((int32)OutExtendedPriority + (ENamedThreads::GetTaskPriority(ThreadType) != ENamedThreads::NormalTaskPriority ? 1 : 0));
				OutExtendedPriority = (EExtendedTaskPriority)((int32)OutExtendedPriority + (ENamedThreads::GetQueueIndex(ThreadType) != ENamedThreads::MainQueue ? 2 : 0));
				OutPriority = ETaskPriority::Count;
			}
			else
			{
				OutExtendedPriority = EExtendedTaskPriority::None;
				uint32 ThreadPriority = GetThreadPriorityIndex(ThreadType);
				check(ThreadPriority < uint32(ENamedThreads::NumThreadPriorities));
				ETaskPriority ConversionMap[int(ENamedThreads::NumThreadPriorities)] = { ETaskPriority::Normal, ETaskPriority::High, ETaskPriority::BackgroundNormal };
				OutPriority = ConversionMap[ThreadPriority];
			}

			if (OutPriority == ETaskPriority::BackgroundNormal && GetTaskPriority(ThreadType))
			{
				OutPriority = ETaskPriority::BackgroundHigh;
			}
		}

		ENamedThreads::Type TranslatePriority(ETaskPriority Priority)
		{
			checkSlow(Priority < ETaskPriority::Count);

			ENamedThreads::Type ConversionMap[] =
			{
				ENamedThreads::AnyHiPriThreadNormalTask,
				ENamedThreads::AnyNormalThreadNormalTask,
				ENamedThreads::AnyBackgroundHiPriTask,
				ENamedThreads::AnyBackgroundThreadNormalTask,
				ENamedThreads::AnyBackgroundThreadNormalTask // same as above
			};

			return ConversionMap[(int32)Priority];
		}

		// task priority translation from the new API to the old API
		ENamedThreads::Type TranslatePriority(EExtendedTaskPriority Priority)
		{
			// Switch is faster than table because of render thread
			switch (Priority)
			{
			case EExtendedTaskPriority::GameThreadNormalPri:
				return ENamedThreads::GameThread;
			case EExtendedTaskPriority::GameThreadHiPri:
				return (ENamedThreads::Type)(ENamedThreads::GameThread | ENamedThreads::HighTaskPriority);
			case EExtendedTaskPriority::GameThreadNormalPriLocalQueue:
				return (ENamedThreads::Type)(ENamedThreads::GameThread | ENamedThreads::LocalQueue);
			case EExtendedTaskPriority::GameThreadHiPriLocalQueue:
				return (ENamedThreads::Type)(ENamedThreads::GameThread | ENamedThreads::HighTaskPriority | ENamedThreads::LocalQueue);

			case EExtendedTaskPriority::RenderThreadNormalPri:
				return ENamedThreads::GetRenderThread();
			case EExtendedTaskPriority::RenderThreadHiPri:
				return (ENamedThreads::Type)(ENamedThreads::GetRenderThread() | ENamedThreads::HighTaskPriority);
			case EExtendedTaskPriority::RenderThreadNormalPriLocalQueue:
				return (ENamedThreads::Type)(ENamedThreads::GetRenderThread() | ENamedThreads::LocalQueue);
			case EExtendedTaskPriority::RenderThreadHiPriLocalQueue:
				return (ENamedThreads::Type)(ENamedThreads::GetRenderThread() | ENamedThreads::HighTaskPriority | ENamedThreads::LocalQueue);

			case EExtendedTaskPriority::RHIThreadNormalPri:
				return ENamedThreads::RHIThread;
			case EExtendedTaskPriority::RHIThreadHiPri:
				return (ENamedThreads::Type)(ENamedThreads::RHIThread | ENamedThreads::HighTaskPriority);
			case EExtendedTaskPriority::RHIThreadNormalPriLocalQueue:
				return (ENamedThreads::Type)(ENamedThreads::RHIThread | ENamedThreads::LocalQueue);
			case EExtendedTaskPriority::RHIThreadHiPriLocalQueue:
				return (ENamedThreads::Type)(ENamedThreads::RHIThread | ENamedThreads::HighTaskPriority | ENamedThreads::LocalQueue);

			default:
				checkf(Priority >= EExtendedTaskPriority::GameThreadNormalPri && Priority < EExtendedTaskPriority::Count, TEXT("only named threads can call this method: %d"), int32{EnumToUnderlyingType(Priority)});
				return ENamedThreads::AnyThread;
			}
		}

		ENamedThreads::Type TranslatePriority(ETaskPriority Priority, EExtendedTaskPriority ExtendedPriority)
		{
			checkSlow(Priority <= ETaskPriority::Count);
			checkSlow(ExtendedPriority <= EExtendedTaskPriority::Count);

			return ExtendedPriority < EExtendedTaskPriority::GameThreadNormalPri || ExtendedPriority == EExtendedTaskPriority::Count ? TranslatePriority(Priority) : TranslatePriority(ExtendedPriority);
		}

		bool ShouldForceWaitWithNamedThreadsSupport(EExtendedTaskPriority ExtendedPriority)
		{
			// We force wait named thread support when we're waiting on a task that must run on the same thread we're currently on.
			// If we don't do this, it's a guaranteed deadlock.
			const bool bIsNamedThreadTask = ExtendedPriority >= EExtendedTaskPriority::GameThreadNormalPri;
			if (bIsNamedThreadTask)
			{
				FTaskGraphInterface& TaskGraph = FTaskGraphInterface::Get();
				ENamedThreads::Type CurrentThreadIndex = ENamedThreads::GetThreadIndex(TaskGraph.GetCurrentThreadIfKnown());
				if (CurrentThreadIndex <= ENamedThreads::ActualRenderingThread)
				{
					ENamedThreads::Type TaskThreadIndex = ENamedThreads::GetThreadIndex(TranslatePriority(ExtendedPriority));
					return TaskThreadIndex == CurrentThreadIndex;
				}
			}
			return false;
		}

		static thread_local FCancellationToken* CancellationToken = nullptr;
	}

	void FCancellationTokenScope::SetToken(FCancellationToken* CancellationToken)
	{
		if (CancellationToken)
		{
			if (Private::CancellationToken != CancellationToken)
			{
				check(Private::CancellationToken == nullptr);
				Private::CancellationToken = CancellationToken;
				bHasActiveScope = true;
			}
		}
	}

	FCancellationTokenScope::FCancellationTokenScope(FCancellationToken& CancellationToken)
	{
		SetToken(&CancellationToken);
	}

	FCancellationTokenScope::FCancellationTokenScope(FCancellationToken* CancellationToken)
	{
		SetToken(CancellationToken);
	}

	FCancellationTokenScope::~FCancellationTokenScope()
	{
		if (bHasActiveScope)
		{
			Private::CancellationToken = nullptr;
		}
	}

	FCancellationToken* FCancellationTokenScope::GetCurrentCancellationToken()
	{
		return Private::CancellationToken;
	}

#if UE_TASK_TIMING_ENABLE
	namespace Timing
	{
		namespace Private
		{
			struct FNodeBlock
			{
				static constexpr size_t BlockSize = 16 * 1024;
				static constexpr size_t NumDataBytes = BlockSize - sizeof(FNodeBlock*);

				FNodeBlock* Next = nullptr;
				uint8 Data[NumDataBytes];
			};
			static_assert(sizeof(FNodeBlock) == FNodeBlock::BlockSize, "Unexpected size of FNodeBlock");

			// Process-global free-list of recycled blocks (mutex-guarded; only touched on the slow path
			// and at frame teardown, so contention is negligible). Capped so a single huge frame does
			// not permanently inflate the resident pool.
			static FCriticalSection GNodeBlockPoolCS;
			static FNodeBlock* GNodeBlockPoolHead = nullptr;

			// Per-thread linear allocator cursor
			struct FNodeCursor
			{
				uint8* Cur = nullptr;
				uint8* End = nullptr;
			};

			// Source of unique, monotonic allocator serials. Serial 0 is reserved as "no allocator".
			static std::atomic<uint64> GNextAllocatorSerial{ 0 };

			// Data held by each node allocator for each thread
			struct FNodeAllocator::FTLSData
			{
				// Raw pointer. The field is owned by the allocator instance, so a ref point
				// would cause a circular reference that means the allocator never gets freed.
				FNode* PreviousNode = nullptr;
				FNodeCursor Cursor;
			};

			// Data held by each thread
			struct FTLSState
			{
				TArray<FNodeRef*> TaskStack;
				TArray<TArray<FNodeRef*>> BackupStacks;

				// A unique ID for this TLS state instance. Used to find TLS slots in node allocators.
				static std::atomic<uint64> NextThreadID;
				uint64 const ThreadID = NextThreadID++;

				// The ID of the last used allocator, and the corresponding TLS slot we retrieved.
				uint64 AllocatorSerial = 0;
				FNodeAllocator::FTLSData* AllocatorTLSSlot = nullptr;

				FNodeAllocator::FTLSData& GetSlot(FNodeAllocator* Allocator)
				{
					if (AllocatorSerial != Allocator->GetSerial())
					{
						AllocatorSerial = Allocator->GetSerial();
						AllocatorTLSSlot = &Allocator->GetTLSDataForThread(ThreadID);
					}

					return *AllocatorTLSSlot;
				}

				void SetPreviousNode(FNode* Node);
				FNode* GetPreviousNode(Private::FNodeAllocator* Allocator);

				FNode* GetCurrentNode() const;

				void StartTask(FNodeRef& NewNode, uint64 TimeNow = FPlatformTime::Cycles64());
				void EndTask(FNodeRef& EndingNode, uint64 TimeNow = FPlatformTime::Cycles64());

				void PauseTask(FNodeRef& TaskNode);
				void SplitTask(FNodeRef& TaskNode);
				void LaunchTask(FNodeRef& TaskNode);

				bool WaitForTaskBegin();
				void WaitForTaskEnd(FNodeRef const& TaskToWaitFor);
				void WaitForTaskEnd(TConstArrayView<FNodeRef> TasksToWaitFor);

				// Suballocate raw memory from the specified allocator.
				void* Allocate(FNodeAllocator* Allocator, size_t Size, uint32 Alignment)
				{
					FNodeCursor& Cursor = GetSlot(Allocator).Cursor;

					uint8* Aligned = Align(Cursor.Cur, Alignment);
					if (Aligned + Size <= Cursor.End)
					{
						// Fast path: linear allocator within this thread's current block. No atomics.
						Cursor.Cur = Aligned + Size;
						return Aligned;
					}

					// Slow path: this thread has no (live) block for this allocator, or the block is full. Grab a
					// fresh block and publish it onto this allocator's list so it is freed on destruction.
					
					// Using the Serial (not the allocator pointer) as the cursor key means a recycled
					// allocator address can never alias a stale cursor.

					FNodeBlock* Block = Allocator->AllocateBlock();

					uint8* BlockEnd = Block->Data + FNodeBlock::NumDataBytes;

					Aligned = Align(Block->Data, Alignment);
					checkf(Aligned + Size <= BlockEnd, TEXT("FNodeAllocator allocation exceeds block size"));

					Cursor.Cur = Aligned + Size;
					Cursor.End = BlockEnd;

					return Aligned;
				}

				template <typename TType, typename... TArgs>
				TType* Allocate(FNodeAllocator* Allocator, TArgs&&... Args)
				{
					static_assert(std::is_trivially_destructible_v<TType>, "Type must be trivially destructible so arena blocks can be bulk-freed without per-object destruction");
					void* Mem = Allocate(Allocator, sizeof(TType), alignof(TType));
					return new (Mem) TType(Forward<TArgs>(Args)...);
				}
			};

			std::atomic<uint64> FTLSState::NextThreadID{ 0 };

			FNode* FTLSState::GetCurrentNode() const
			{
				return TaskStack.Num()
					? TaskStack.Top()->Get()
					: nullptr;
			}

			void FTLSState::SetPreviousNode(FNode* Node)
			{
				GetSlot(Node->Allocator).PreviousNode = Node;
			}

			FNode* FTLSState::GetPreviousNode(Private::FNodeAllocator* Allocator)
			{
				return GetSlot(Allocator).PreviousNode;
			}

			void FTLSState::StartTask(FNodeRef& NewNode, uint64 TimeNow)
			{
				if (TaskStack.Num())
				{
					// A task node already exists on this thread. Starting a nested task.
					// To start the new task, we need to split the current task into two halves, with the second half being resumed when the new task completes.
					FNode* CurrentNode = *TaskStack.Top();
					CurrentNode->SetEndTime(TimeNow);
					SetPreviousNode(CurrentNode);

					if (!NewNode)
					{
						// New task does not yet have a node
						NewNode = CurrentNode->Allocator->CreateNode();
					}

					NewNode->AddPrerequisite(CurrentNode, EPrereqFlags::Continuation);
					NewNode->SetStartTime(TimeNow);

					TaskStack.Push(&NewNode);
				}
				else
				{
					// No task nodes on this thread yet (e.g. TaskGraph worker thread).
					// The task may have been launched.
					if (NewNode)
					{
						if (FNode* PreviousNode = GetPreviousNode(NewNode->Allocator))
						{
							NewNode->AddPrerequisite(PreviousNode, EPrereqFlags::None);
						}
						NewNode->SetStartTime(TimeNow);

						TaskStack.Push(&NewNode);
					}
					else
					{
						// Task was created on a non-tracked thread.
						// Nothing to do.
					}
				}
			}

			void FTLSState::EndTask(FNodeRef& EndingNode, uint64 TimeNow)
			{
				if (EndingNode)
				{
					check(TaskStack.Num());
					check(*TaskStack.Top() == EndingNode);

					// Remove the current task from the stack
					TaskStack.Pop();

					EndingNode->SetEndTime(TimeNow);
					SetPreviousNode(EndingNode);

					if (TaskStack.Num())
					{
						//
						// Resume the next task on the stack.
						// 
						// Update the pointer to the task node held by the parent task.
						// This makes the new node visible to subsequent tasks, rather than it still pointing to the first half of the split.
						//
						FNodeRef& ParentNode = *TaskStack.Top();

						ParentNode = EndingNode->Allocator->CreateNode();
						ParentNode->AddPrerequisite(EndingNode, EPrereqFlags::Continuation);
						ParentNode->SetStartTime(TimeNow);
					}
				}
				else
				{
					return;
				}
			}

			void FTLSState::PauseTask(FNodeRef& TaskNode)
			{
				if (TaskNode)
				{
					check(TaskStack.Num());
					check(*TaskStack.Top() == TaskNode);

					// Remove the current task from the stack
					TaskStack.Pop();

					uint64 TimeNow = FPlatformTime::Cycles64();
					TaskNode->SetEndTime(TimeNow);
					FNode* Prev = TaskNode;
					SetPreviousNode(Prev);

					// Create a continuation node
					TaskNode = TaskNode->Allocator->CreateNode();
					TaskNode->AddPrerequisite(Prev, EPrereqFlags::Continuation);
				}
			}

			void FTLSState::SplitTask(FNodeRef& TaskNode)
			{
				check(TaskNode);
				
				uint64 TimeNow = FPlatformTime::Cycles64();

				FNode* NewNode = TaskNode->Allocator->CreateNode();
				NewNode->SetStartTime(TimeNow);
				NewNode->SetEndTime(TimeNow);

				NewNode->AddPrerequisite(TaskNode, EPrereqFlags::Continuation);
				TaskNode = NewNode;
			}

			void FTLSState::LaunchTask(FNodeRef& TaskNode)
			{
				if (TaskStack.IsEmpty())
				{
					// Launching a task from an untracked thread. Nothing to do here.
					return;
				}

				uint64 TimeNow = FPlatformTime::Cycles64();

				FNodeRef& CurrentNode = *TaskStack.Top();
				check(CurrentNode);

				// Split the current node
				CurrentNode->SetEndTime(TimeNow);
				SetPreviousNode(CurrentNode);
				
				check(TaskNode == nullptr);
				TaskNode = CurrentNode->Allocator->CreateNode();
				TaskNode->AddPrerequisite(CurrentNode, EPrereqFlags::None);

				FNode* ContinuationNode = CurrentNode->Allocator->CreateNode();
				ContinuationNode->AddPrerequisite(CurrentNode, EPrereqFlags::Continuation);
				ContinuationNode->SetStartTime(TimeNow);

				CurrentNode = ContinuationNode;
			}

			bool FTLSState::WaitForTaskBegin()
			{
				if (TaskStack.IsEmpty())
				{
					// Waiting on a task from an untracked thread. Nothing to do here.
					return false;
				}

				uint64 TimeNow = FPlatformTime::Cycles64();

				FNode* CurrentNode = *TaskStack.Top();
				CurrentNode->SetEndTime(TimeNow);
				SetPreviousNode(CurrentNode);

				// Backup the current stack, then empty it.
				// During a wait, the thread behaves like a free worker thread, with no root task.
				BackupStacks.Push(MoveTemp(TaskStack));

				return true;
			}

			void FTLSState::WaitForTaskEnd(TConstArrayView<FNodeRef> TasksToWaitFor)
			{
				check(BackupStacks.Num());
				check(TaskStack.IsEmpty());

				// Restore the stack from when the wait started.
				TaskStack = BackupStacks.Pop();

				FNodeRef& CurrentNode = *TaskStack.Top();

				uint64 TimeNow = FPlatformTime::Cycles64();

				FNode* ContinuationNode = CurrentNode->Allocator->CreateNode();
				FNode* Prev = GetPreviousNode(CurrentNode->Allocator);
				ContinuationNode->AddPrerequisite(Prev, EPrereqFlags::Continuation);
				ContinuationNode->SetStartTime(TimeNow);

				if (Prev != CurrentNode)
				{
					// Link the continuation to the original wait node, so that a path exists between 
					// the two, in case nodes from a different frame were inserted during the wait.
					ContinuationNode->AddPrerequisite(CurrentNode, EPrereqFlags::Continuation);
				}

				for (FNode* AwaitedTask : TasksToWaitFor)
				{
					if (AwaitedTask)
					{
						checkf(AwaitedTask->GetEndTime() != 0, TEXT("Awaited task should have already ended."));
						ContinuationNode->AddPrerequisite(AwaitedTask, EPrereqFlags::None);
					}
				}

				CurrentNode = ContinuationNode;
			}

			void FTLSState::WaitForTaskEnd(FNodeRef const& TaskToWaitFor)
			{
				WaitForTaskEnd(MakeConstArrayView(&TaskToWaitFor, 1));
			}

			thread_local FTLSState TLSState;
		}

		void FNode::AddPrerequisite(FNode* Node, EPrereqFlags Flags)
		{
			check(Node);
			check(Node != this);

			if (Node->Allocator == Allocator)
			{
				PrereqHead = Private::TLSState.Allocate<FPrerequisiteLink>(Allocator, Node, PrereqHead, Flags);
			}
			else
			{
			#if UE_TASK_TIMING_DEBUG
				// @todo remove this
		
				SkippedPrerequisites.AddUnique(Node);
			#endif
			}
		}

		std::atomic<uint64> NextID { 1 };

		FNode::FNode(Private::FNodeAllocator* Allocator)
			: Allocator(Allocator)
		#if UE_TASK_TIMING_DEBUG
			, ID(NextID.fetch_add(1))
		#endif
		{
			check(Allocator);

		#if UE_TASK_TIMING_DEBUG
			FPlatformStackWalk::CaptureStackBackTrace((uint64*)ConstructBacktrace, UE_ARRAY_COUNT(ConstructBacktrace));

			FScopeLock Lock(&Allocator->AllNodesCS);
			Allocator->AllNodes.Add(this);
		#endif
		}

		void FNode::SetStartTime(uint64 Cycles)
		{
		#if UE_TASK_TIMING_DEBUG
			check(!bStarted);
			bStarted = true;
			FPlatformStackWalk::CaptureStackBackTrace((uint64*)StartBacktrace, UE_ARRAY_COUNT(StartBacktrace));
		#endif
			StartCycles = Cycles;
		}

		void FNode::SetEndTime(uint64 Cycles)
		{
		#if UE_TASK_TIMING_DEBUG
			check(!bEnded);
			bEnded = true;
			FPlatformStackWalk::CaptureStackBackTrace((uint64*)EndBacktrace, UE_ARRAY_COUNT(EndBacktrace));
		#endif

			EndCycles = Cycles;
		}

		Private::FNodeAllocator::FNodeAllocator(uint64 FrameNumber)
			: FrameNumber(FrameNumber)
			, Serial(GNextAllocatorSerial.fetch_add(1, std::memory_order_relaxed) + 1)
		{
			check(IsInGameThread());

			// Create the root node
			RootNode = CreateNode();
		}

		Private::FNodeAllocator::~FNodeAllocator()
		{
			// Return every block this allocator owns to the global pool. The reference count has reached
			// zero, so no more allocations can occur and the list is walked single-threaded here.
			if (FNodeBlock* Block = BlockListHead.exchange(nullptr, std::memory_order_acquire))
			{
				FScopeLock Lock(&GNodeBlockPoolCS);

				while (Block)
				{
					FNodeBlock* Next = Block->Next;

					Block->Next = GNodeBlockPoolHead;
					GNodeBlockPoolHead = Block;

					Block = Next;
				}
			}
		}

		Private::FNodeBlock* Private::FNodeAllocator::AllocateBlock()
		{
			FNodeBlock* Block = nullptr;
			{
				FScopeLock Lock(&GNodeBlockPoolCS);
				if (GNodeBlockPoolHead)
				{
					Block = GNodeBlockPoolHead;
					GNodeBlockPoolHead = Block->Next;
				}
			}

			if (!Block)
			{
				Block = new FNodeBlock;
			}

			FNodeBlock* Head = BlockListHead.load(std::memory_order_relaxed);
			do
			{
				Block->Next = Head;
			} while (!BlockListHead.compare_exchange_weak(Head, Block, std::memory_order_release, std::memory_order_relaxed));

			return Block;
		}

		FNode* Private::FNodeAllocator::CreateNode()
		{
			return Private::TLSState.Allocate<FNode>(this, this);
		}

		Private::FNodeAllocator::FTLSData& Private::FNodeAllocator::GetTLSDataForThread(uint64 ThreadID)
		{
			FScopeLock Lock(&TLSMapCS);
			TUniquePtr<FTLSData>& Ptr = TLSMap.FindOrAdd(ThreadID);
			
			if (!Ptr)
			{
				Ptr = MakeUnique<FTLSData>();
			}

			return *Ptr.Get();
		}

		void LaunchTask(FNodeRef& TaskNode)
		{
			Private::TLSState.LaunchTask(TaskNode);
		}

		void StartTask(FNodeRef& TaskNode)
		{
			Private::TLSState.StartTask(TaskNode);
		}

		void EndTask(FNodeRef& TaskNode)
		{
			Private::TLSState.EndTask(TaskNode);
		}

		void PauseTask(FNodeRef& TaskNode)
		{
			Private::TLSState.PauseTask(TaskNode);
		}

		void SplitTask(FNodeRef& TaskNode)
		{
			Private::TLSState.SplitTask(TaskNode);
		}

		bool WaitForTaskBegin()
		{
			return Private::TLSState.WaitForTaskBegin();
		}

		void WaitForTaskEnd(FNodeRef const& TaskToWaitFor)
		{
			Private::TLSState.WaitForTaskEnd(TaskToWaitFor);
		}

		void WaitForTaskEnd(TConstArrayView<FNodeRef> TasksToWaitFor)
		{
			Private::TLSState.WaitForTaskEnd(TasksToWaitFor);
		}

		FNodeRef GameThreadNode;
		void SetFrameCounter(uint64 FrameCounter)
		{
			check(IsInGameThread());

			if (GameThreadNode)
			{
				Private::TLSState.EndTask(GameThreadNode);
			}

			// Allocator is kept alive via FNodeRef references, and destroyed when all references are released.
			GameThreadNode = (new Private::FNodeAllocator(FrameCounter))->GetRootNode();
			Private::TLSState.StartTask(GameThreadNode);
		}

		TOptional<uint64> GetFrameCounter()
		{
			if (FNode* Node = Private::TLSState.GetCurrentNode())
			{
				return Node->GetFrameNumber();
			}

			return {};
		}

		void AssertHasNode()
		{
			// @todo task timing - remove this
			//check(Private::TLSState.GetCurrentNode());
		}

		struct FEdge
		{
			FNode const* Node = nullptr;
			int64 Weight = 0;
		};

		static constexpr int64 Unreachable = TNumericLimits<int64>::Max();

		int64 ComputeShortestPath(
			TArray<FNode const*> const& AllNodes,
			TMap<FNode const*, TArray<FEdge>> const& Edges,
			FNode const* StartNode,
			FNode const* EndNode,
			TArray<FNode const*>& OutPath)
		{
			OutPath.Reset();

			TMap<FNode const*, int64> Distance;
			TMap<FNode const*, FNode const*> Predecessor;
			Distance.Reserve(AllNodes.Num());
			Predecessor.Reserve(AllNodes.Num());
			for (FNode const* Node : AllNodes)
			{
				Distance.Add(Node, Unreachable);
				Predecessor.Add(Node, nullptr);
			}

			int64* StartDist = Distance.Find(StartNode);
			if (!StartDist || !Distance.Contains(EndNode))
			{
				return Unreachable;
			}
			*StartDist = 0;

			for (FNode const* Node : AllNodes)
			{
				int64 const CurrentDist = Distance[Node];
				if (CurrentDist == Unreachable)
				{
					continue;
				}

				TArray<FEdge> const* OutEdges = Edges.Find(Node);
				if (!OutEdges)
				{
					continue;
				}

				for (FEdge const& Edge : *OutEdges)
				{
					int64 const NewDist = CurrentDist + Edge.Weight;

					int64* ExistingDist = Distance.Find(Edge.Node);
					if (ExistingDist && NewDist < *ExistingDist)
					{
						*ExistingDist = NewDist;
						Predecessor[Edge.Node] = Node;
					}
				}
			}

			int64 const EndDist = Distance[EndNode];
			if (EndDist == Unreachable)
			{
				return Unreachable;
			}

			// Walk predecessors from end back to start, then reverse.
			for (FNode const* Cursor = EndNode; Cursor != nullptr; Cursor = Predecessor[Cursor])
			{
				OutPath.Add(Cursor);
				if (Cursor == StartNode)
				{
					break;
				}
			}
			Algo::Reverse(OutPath);

			return EndDist;
		}

	#if UE_TASK_TIMING_DEBUG
		bool IsValidTopologicalSort(const TArray<FNode const*>& TopologicalSort)
		{
			TSet<FNode const*> Seen;
			Seen.Reserve(TopologicalSort.Num());

			for (FNode const* Node : TopologicalSort)
			{
				for (FNode const* Prereq : Node->Prerequisites)
				{
					if (!Seen.Contains(Prereq))
					{
						return false;
					}
				}
				Seen.Add(Node);
			}

			return true;
		}

		bool CheckReachable(FNode const* RootNode, FNode const* SinkNode, bool bIncludeSkipped)
		{
			TSet<FNode const*> Seen;
			TArray<FNode const*> Stack;
			Stack.Push(SinkNode);

			while (Stack.Num())
			{
				FNode const* Current = Stack.Pop();
				Seen.Add(Current);

				for (FNode const* Prereq : Current->Prerequisites)
				{
					if (!Seen.Contains(Prereq))
					{
						Stack.Push(Prereq);
					}
				}

				if (bIncludeSkipped)
				{
					for (FNode const* Prereq : Current->SkippedPrerequisites)
					{
						if (!Seen.Contains(Prereq))
						{
							Stack.Push(Prereq);
						}
					}
				}

				if (Current == RootNode)
				{
					return true;
				}
			}

			return false;
		}

		// Walk Prerequisites backward from sink; nodes with empty Prerequisites are chain terminators
		// (the reason root is unreachable). Symbolicate each terminator's construction backtrace so the
		// launch site is visible in the log. Rate-limited so a recurring failure does not spam.
		static void DumpDisconnectedFrontier(FNode const* RootNode, FNode const* SinkNode, uint64 FrameNumber)
		{
			static std::atomic<int32> DumpCount{ 0 };
			constexpr int32 MaxDumps = 5;
			if (DumpCount.fetch_add(1, std::memory_order_relaxed) >= MaxDumps)
			{
				return;
			}

			UE_LOG(LogTemp, Warning, TEXT("[FramePacing] Disconnected DAG on frame %llu: root %p not reachable from sink %p. Walking Prerequisites to find chain terminators."),
				(unsigned long long)FrameNumber, RootNode, SinkNode);

			TSet<FNode const*> Seen;
			TArray<FNode const*> Stack;
			TArray<FNode const*> Frontier;
			Stack.Push(SinkNode);
			Seen.Add(SinkNode);

			while (Stack.Num())
			{
				FNode const* Current = Stack.Pop();

				if (Current->Prerequisites.Num() == 0 && Current != RootNode)
				{
					Frontier.Add(Current);
					continue;
				}

				for (FNode const* Prereq : Current->Prerequisites)
				{
					bool bAlreadyIn = false;
					Seen.Add(Prereq, &bAlreadyIn);
					if (!bAlreadyIn)
					{
						Stack.Push(Prereq);
					}
				}
			}

			UE_LOG(LogTemp, Warning, TEXT("[FramePacing] Visited %d node(s); %d frontier node(s) terminate the chain."),
				Seen.Num(), Frontier.Num());

			constexpr int32 MaxFrontierToDump = 16;
			int32 Dumped = 0;
			FProgramCounterSymbolInfo SymbolInfo;

			for (FNode const* Node : Frontier)
			{
				if (Dumped >= MaxFrontierToDump)
				{
					UE_LOG(LogTemp, Warning, TEXT("[FramePacing]   (%d more frontier nodes suppressed)"), Frontier.Num() - Dumped);
					break;
				}

				const bool bSameFrame = (Node->Allocator == RootNode->Allocator);
				UE_LOG(LogTemp, Warning, TEXT("[FramePacing] Frontier[%d] node=%p allocator=%p (%s) skipped=%d start=%llu end=%llu"),
					Dumped,
					Node,
					Node->Allocator,
					bSameFrame ? TEXT("same-frame") : TEXT("CROSS-FRAME"),
					Node->SkippedPrerequisites.Num(),
					(unsigned long long)Node->GetStartTime(),
					(unsigned long long)Node->GetEndTime());

				for (int32 i = 0; i < UE_ARRAY_COUNT(Node->ConstructBacktrace); ++i)
				{
					const uint64 PC = (uint64)Node->ConstructBacktrace[i];
					if (PC == 0)
					{
						break;
					}

					FMemory::Memzero(SymbolInfo);
					FPlatformStackWalk::ProgramCounterToSymbolInfo(PC, SymbolInfo);
					UE_LOG(LogTemp, Warning, TEXT("[FramePacing]   [%2d] 0x%016llx %hs (%hs:%d)"),
						i,
						(unsigned long long)PC,
						SymbolInfo.FunctionName,
						SymbolInfo.Filename,
						SymbolInfo.LineNumber);
				}

				// Walk one level into the frontier's SkippedPrerequisites to identify the cross-frame
				// parent: which allocator/frame it came from and where it was constructed.
				for (int32 SkipIdx = 0; SkipIdx < Node->SkippedPrerequisites.Num(); ++SkipIdx)
				{
					FNode const* Skipped = Node->SkippedPrerequisites[SkipIdx];
					const uint64 SkippedFrameNumber = Skipped->Allocator ? Skipped->Allocator->GetFrameNumber() : 0;

					UE_LOG(LogTemp, Warning, TEXT("[FramePacing]   skipped[%d] node=%p allocator=%p frame=%llu prereqs=%d skipped=%d start=%llu end=%llu"),
						SkipIdx,
						Skipped,
						Skipped->Allocator,
						(unsigned long long)SkippedFrameNumber,
						Skipped->Prerequisites.Num(),
						Skipped->SkippedPrerequisites.Num(),
						(unsigned long long)Skipped->GetStartTime(),
						(unsigned long long)Skipped->GetEndTime());

					constexpr int32 MaxSkippedBacktraceFrames = 24;
					for (int32 i = 0; i < UE_ARRAY_COUNT(Skipped->ConstructBacktrace) && i < MaxSkippedBacktraceFrames; ++i)
					{
						const uint64 PC = (uint64)Skipped->ConstructBacktrace[i];
						if (PC == 0)
						{
							break;
						}

						FMemory::Memzero(SymbolInfo);
						FPlatformStackWalk::ProgramCounterToSymbolInfo(PC, SymbolInfo);
						UE_LOG(LogTemp, Warning, TEXT("[FramePacing]     [%2d] 0x%016llx %hs (%hs:%d)"),
							i,
							(unsigned long long)PC,
							SymbolInfo.FunctionName,
							SymbolInfo.Filename,
							SymbolInfo.LineNumber);
					}
				}

				++Dumped;
			}
		}
	#endif

		FNode::FResult FNode::ComputeSlackAndWorkCycles(FNode const* RootNode, FNode const* SinkNode)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ComputeSlackCycles);

			if (!SinkNode)
			{
				return {};
			}

			check(RootNode);

		#if UE_TASK_TIMING_DEBUG
			TArray<FNode const*> AllNodes;
			TArray<FNode const*> NodesWithoutPrereqs;

			// Make a copy of the AllNodes array
			{
				FScopeLock Lock(&Allocator->AllNodesCS);
				AllNodes = Allocator->AllNodes;
			}

			// Find nodes without prereqs
			for (FNode const* Node : AllNodes)
			{
				if (Node->Prerequisites.Num() == 0)
				{
					NodesWithoutPrereqs.Add(Node);
				}
			}
		#endif

			TMap<FNode const*, TArray<FEdge>> NodesToChildren;
			TArray<FNode const*> TopologicalSort;

			struct FStackFrame
			{
				FNode const* Current;
				FNode const* Child;
				bool bPostProcess;
			};
			TArray<FStackFrame> Stack;
			Stack.Push({ SinkNode, nullptr, false });

			while (Stack.Num())
			{
				FStackFrame Frame = Stack.Pop(EAllowShrinking::No);

				if (Frame.bPostProcess)
				{
					TopologicalSort.Add(Frame.Current);
				}
				else
				{
					bool bSeen = true;
					TArray<FEdge>* ChildrenPtr;
					if (!(ChildrenPtr = NodesToChildren.Find(Frame.Current)))
					{
						ChildrenPtr = &NodesToChildren.Add(Frame.Current);
						bSeen = false;
					}

					if (Frame.Child)
					{
						int64 Slack = int64(Frame.Child->GetStartTime()) - Frame.Current->GetEndTime();
						check(Slack >= 0);
						
						if (Slack < 0)
						{
							Slack = 0;
						}

						ChildrenPtr->Add({ Frame.Child, Slack });
					}

					if (!bSeen)
					{
						// Post-process marker is pushed first so it runs after all prereqs finish.
						Stack.Push({ Frame.Current, nullptr, true });

						for (FNode::FPrerequisite Prereq : Frame.Current->EnumeratePrerequisites())
						{
							Stack.Push({ Prereq.Node, Frame.Current, false });
						}
					}
				}
			}

		#if UE_TASK_TIMING_DEBUG
			check(IsValidTopologicalSort(TopologicalSort));

			bool bReachable = CheckReachable(Allocator->RootNode, SinkNode, false);

			if (!NodesToChildren.Find(Allocator->RootNode))
			{
				// Cannot find root node.
				check(!bReachable);

				bool bWithSkipped = CheckReachable(Allocator->RootNode, SinkNode, true);

				DumpDisconnectedFrontier(Allocator->RootNode, SinkNode, Allocator->FrameNumber);

				if (bWithSkipped)
				{
					UE_LOG(LogTemp, Warning, TEXT("[FramePacing] Sink reachable from root via SkippedPrerequisites only — disconnect is cross-frame routing (category #3)."));
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("[FramePacing] Sink not reachable from root even via SkippedPrerequisites — genuine missing edge (category #1 or #2)."));
				}

				return {};
			}

			check(bReachable);
		#endif

			TArray<FNode const*> ChosenPath;
			uint64 ShortestPathDistance = ComputeShortestPath(TopologicalSort, NodesToChildren, RootNode, SinkNode, ChosenPath);
			check(ShortestPathDistance != Unreachable);

			FResult Result;
			Result.Slack = ShortestPathDistance;
			Result.Work = 0;

			for (FNode const* Current : ChosenPath)
			{
				check(Current->GetEndTime() >= Current->GetStartTime());
				Result.Work += Current->GetEndTime() - Current->GetStartTime();
			}

			using namespace FramePacing;
			if (UE_TRACE_CHANNELEXPR_IS_ENABLED(FramePacingChannel))
			{
				UE_TRACE_LOG(FramePacing, Frame, FramePacingChannel)
					<< Frame.FrameNumber(RootNode->GetFrameNumber());

				FNode const* Prev = nullptr;
				for (FNode const* Node : ChosenPath)
				{
					if (Prev)
					{
						UE_TRACE_LOG(FramePacing, Event, FramePacingChannel)
							<< Event.StartTimestamp(Prev->GetEndTime())
							<< Event.EndTimestamp(Node->GetStartTime())
							<< Event.IsSlack(true);
					}

					// The sink node won't have ended yet
					uint64 EndTime = Node == SinkNode
						? Node->GetStartTime()
						: Node->GetEndTime();

					UE_TRACE_LOG(FramePacing, Event, FramePacingChannel)
						<< Event.StartTimestamp(Node->GetStartTime())
						<< Event.EndTimestamp(EndTime)
						<< Event.IsSlack(false);

					Prev = Node;
				}
			}

			return Result;
		}
	}
#endif
}
