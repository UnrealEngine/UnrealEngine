// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 
#include "Async/Fundamental/Task.h"
#include "Async/Fundamental/TaskShared.h"
#include "Async/Fundamental/TaskDelegate.h"
#include "Async/Fundamental/WaitingQueue.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/Event.h"
#include "HAL/PlatformAffinity.h"
#include "HAL/PlatformMutex.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "LocalQueue.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Function.h"
#include "Templates/IsInvocable.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UnrealTypeTraits.h"

#include <atomic>

namespace LowLevelTasks
{
	enum class EQueuePreference
	{
		GlobalQueuePreference,
		LocalQueuePreference,
		DefaultPreference = LocalQueuePreference,
	};

	class FSchedulerTls
	{
	protected:
		using FQueueRegistry	= Private::TLocalQueueRegistry<>;
		using FLocalQueueType	= FQueueRegistry::TLocalQueue;

		enum class EWorkerType
		{
			None,
			Background,
			Foreground,
		};

		struct FTlsValues;
		static UE::FMutex Mutex;
		static TArray<FTlsValues*> ThreadTlsValues;

		struct alignas(PLATFORM_CACHE_LINE_SIZE) FTlsValues
		{
			FSchedulerTls* ActiveScheduler = nullptr;
			FLocalQueueType* LocalQueue = nullptr;
			EWorkerType WorkerType = EWorkerType::None;
			std::atomic<bool> bPendingWakeUp = false;
			bool        bIsStandbyWorker = false;

			inline bool IsBackgroundWorker()
			{
				return WorkerType == EWorkerType::Background;
			}

			inline bool IsStandbyWorker()
			{
				return bIsStandbyWorker;
			}

			inline void SetStandbyWorker(bool bInIsStandbyWorker)
			{
				bIsStandbyWorker = bInIsStandbyWorker;
			}
		};

		struct FTlsValuesHolder
		{
			FTlsValuesHolder()
			{
				TlsValues = new FTlsValues();

				UE::TUniqueLock ScopedLock(Mutex);
				ThreadTlsValues.Add(TlsValues);
			}
			~FTlsValuesHolder()
			{
				{
					UE::TUniqueLock ScopedLock(Mutex);
					ThreadTlsValues.Remove(TlsValues);
				}
				delete TlsValues;
				TlsValues = nullptr;
			}
			
			FTlsValues* TlsValues = nullptr;
		};

	private:
		static thread_local FTlsValuesHolder TlsValuesHolder;

	public:
		CORE_API bool IsWorkerThread() const;

	protected:
		CORE_API bool HasPendingWakeUp() const;

		static FTlsValues& GetTlsValuesRef();
	};

	class FScheduler final : public FSchedulerTls
	{
		UE_NONCOPYABLE(FScheduler);
		static constexpr uint32 WorkerSpinCycles = 53;

		static CORE_API FScheduler Singleton;

		// using 16 bytes here because it fits the vtable and one additional pointer
		using FConditional = TTaskDelegate<bool(), 16>;

	public: // Public Interface of the Scheduler
		FORCEINLINE_DEBUGGABLE static FScheduler& Get();

		//start number of workers where 0 is the system default
		CORE_API void StartWorkers(uint32 NumForegroundWorkers = 0, uint32 NumBackgroundWorkers = 0, FThread::EForkable IsForkable = FThread::NonForkable, EThreadPriority InWorkerPriority = EThreadPriority::TPri_Normal, EThreadPriority InBackgroundPriority = EThreadPriority::TPri_BelowNormal, uint64 InWorkerAffinity = 0, uint64 InBackgroundAffinity = 0);
		CORE_API void StopWorkers(bool DrainGlobalQueue = true);
		CORE_API void RestartWorkers(uint32 NumForegroundWorkers = 0, uint32 NumBackgroundWorkers = 0, FThread::EForkable IsForkable = FThread::NonForkable, EThreadPriority WorkerPriority = EThreadPriority::TPri_Normal, EThreadPriority BackgroundPriority = EThreadPriority::TPri_BelowNormal, uint64 InWorkerAffinity = 0, uint64 InBackgroundAffinity = 0);

		//try to launch the task, the return value will specify if the task was in the ready state and has been launched
		inline bool TryLaunch(FTask& Task, EQueuePreference QueuePreference = EQueuePreference::DefaultPreference, bool bWakeUpWorker = true);

		//number of instantiated workers
		inline uint32 GetNumWorkers() const;

		//get the worker priority set when workers were started
		inline EThreadPriority GetWorkerPriority() const { return WorkerPriority; }

		//get the background priority set when workers were started
		inline EThreadPriority GetBackgroundPriority() const { return BackgroundPriority; }

		//determine if we're currently out of workers for a given task priority
		CORE_API bool IsOversubscriptionLimitReached(ETaskPriority TaskPriority) const;

		//event that will fire when the scheduler has reached its oversubscription limit (all threads are waiting).
		//note: This event can be broadcasted from any thread so the receiver needs to be thread-safe
		//      For optimal performance, avoid binding UObjects to this event and use AddRaw/AddLambda instead.
		//      Also, what's happening inside that callback should be as brief and simple as possible (i.e. raising an event)
		CORE_API FOversubscriptionLimitReached& GetOversubscriptionLimitReachedEvent();
	public:
		FScheduler() = default;
		~FScheduler();

	private: 
		[[nodiscard]] FTask* ExecuteTask(FTask* InTask);
		TUniquePtr<FThread> CreateWorker(uint32 WorkerId, const TCHAR* Name, bool bPermitBackgroundWork = false, FThread::EForkable IsForkable = FThread::NonForkable, Private::FWaitEvent* ExternalWorkerEvent = nullptr, FSchedulerTls::FLocalQueueType* ExternalWorkerLocalQueue = nullptr, EThreadPriority Priority = EThreadPriority::TPri_Normal, uint64 InAffinity = 0);
		void WorkerMain(Private::FWaitEvent* WorkerEvent, FSchedulerTls::FLocalQueueType* ExternalWorkerLocalQueue, uint32 WaitCycles, bool bPermitBackgroundWork);
		void StandbyLoop(Private::FWaitEvent* WorkerEvent, FSchedulerTls::FLocalQueueType* ExternalWorkerLocalQueue, uint32 WaitCycles, bool bPermitBackgroundWork);
		void WorkerLoop(Private::FWaitEvent* WorkerEvent, FSchedulerTls::FLocalQueueType* ExternalWorkerLocalQueue, uint32 WaitCycles, bool bPermitBackgroundWork);
		CORE_API void LaunchInternal(FTask& Task, EQueuePreference QueuePreference, bool bWakeUpWorker);
		inline bool WakeUpWorker(bool bBackgroundWorker);
		CORE_API void IncrementOversubscription();
		CORE_API void DecrementOversubscription();
		template<typename QueueType, FTask* (QueueType::*DequeueFunction)(bool), bool bIsStandbyWorker>
		bool TryExecuteTaskFrom(Private::FWaitEvent* WaitEvent, QueueType* Queue, Private::FOutOfWork& OutOfWork, bool bPermitBackgroundWork);

		friend class FOversubscriptionScope;
	private:
		Private::FWaitingQueue                         WaitingQueue[2] = { { WorkerEvents, OversubscriptionLimitReachedEvent }, { WorkerEvents, OversubscriptionLimitReachedEvent } };
		FSchedulerTls::FQueueRegistry                  QueueRegistry;
		UE::FPlatformRecursiveMutex                    WorkerCreationCS;
		UE::FPlatformRecursiveMutex                    WorkerThreadsCS;
		TArray<std::atomic<FThread*>>                  WorkerThreads;
		TAlignedArray<FSchedulerTls::FLocalQueueType>  WorkerLocalQueues;
		TAlignedArray<Private::FWaitEvent>             WorkerEvents;
		TUniquePtr<FSchedulerTls::FLocalQueueType>     GameThreadLocalQueue;
		std::atomic_uint                               ActiveWorkers { 0 };
		std::atomic_uint                               NextWorkerId { 0 };
		std::atomic<int32>                             ForegroundCreationIndex{ 0 };
		std::atomic<int32>                             BackgroundCreationIndex{ 0 };
		uint64                                         WorkerAffinity = 0;
		uint64                                         BackgroundAffinity = 0;
		EThreadPriority                                WorkerPriority = EThreadPriority::TPri_Normal;
		EThreadPriority                                BackgroundPriority = EThreadPriority::TPri_BelowNormal;
		std::atomic_bool                               TemporaryShutdown{ false };
		FOversubscriptionLimitReached                  OversubscriptionLimitReachedEvent;
	};

	namespace Private
	{
		class FOversubscriptionTls
		{
			static thread_local bool bIsOversubscriptionAllowed;

			friend class FOversubscriptionAllowedScope;

			CORE_API static bool& GetIsOversubscriptionAllowedRef();

		public:
			static bool IsOversubscriptionAllowed() { return bIsOversubscriptionAllowed; }
		};

		class FOversubscriptionAllowedScope
		{
			UE_NONCOPYABLE(FOversubscriptionAllowedScope);

		public:
			explicit FOversubscriptionAllowedScope(bool bIsOversubscriptionAllowed)
				: bValue(FOversubscriptionTls::GetIsOversubscriptionAllowedRef())
				, bPreviousValue(bValue)
			{
				bValue = bIsOversubscriptionAllowed;
			}

			~FOversubscriptionAllowedScope()
			{
				bValue = bPreviousValue;
			}

		private:
			bool& bValue;
			bool bPreviousValue;
		};
	}

	class FOversubscriptionScope
	{
		UE_NONCOPYABLE(FOversubscriptionScope);

	public:
		FOversubscriptionScope(bool bCondition = true)
		{
			if (bCondition && Private::FOversubscriptionTls::IsOversubscriptionAllowed())
			{
				bIncrementOversubscriptionEmitted = true;

#if CPUPROFILERTRACE_ENABLED
				if (CpuChannel)
				{
					static uint32 OversubscriptionTraceId = FCpuProfilerTrace::OutputEventType("Oversubscription");
					FCpuProfilerTrace::OutputBeginEvent(OversubscriptionTraceId);
					bCpuBeginEventEmitted = true;
				}
#endif
				FScheduler::Get().IncrementOversubscription();
			}
		}

		~FOversubscriptionScope()
		{
			if (bIncrementOversubscriptionEmitted)
			{
				FScheduler::Get().DecrementOversubscription();

#if CPUPROFILERTRACE_ENABLED
				if (bCpuBeginEventEmitted)
				{
					FCpuProfilerTrace::OutputEndEvent();
					bCpuBeginEventEmitted = false;
				}
#endif
			}
		}
	private:
		bool bIncrementOversubscriptionEmitted = false;
		bool bCpuBeginEventEmitted = false;
	};

	FORCEINLINE_DEBUGGABLE bool TryLaunch(FTask& Task, EQueuePreference QueuePreference = EQueuePreference::DefaultPreference, bool bWakeUpWorker = true)
	{
		return FScheduler::Get().TryLaunch(Task, QueuePreference, bWakeUpWorker);
	}

	/******************
	* IMPLEMENTATION *
	******************/
	inline bool FScheduler::TryLaunch(FTask& Task, EQueuePreference QueuePreference, bool bWakeUpWorker)
	{
		if(Task.TryPrepareLaunch())
		{
			LaunchInternal(Task, QueuePreference, bWakeUpWorker);
			return true;
		}
		return false;
	}

	inline uint32 FScheduler::GetNumWorkers() const
	{
		return ActiveWorkers.load(std::memory_order_relaxed);
	}

	inline bool FScheduler::WakeUpWorker(bool bBackgroundWorker)
	{
		return WaitingQueue[bBackgroundWorker].Notify() != 0;
	}

	inline FScheduler& FScheduler::Get()
	{
		return Singleton;
	}

	inline FScheduler::~FScheduler()
	{
		StopWorkers();
	}
}

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_6
#include "HAL/CriticalSection.h"
#endif
