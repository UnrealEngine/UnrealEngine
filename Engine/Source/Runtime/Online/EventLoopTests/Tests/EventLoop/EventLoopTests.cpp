// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EventLoop/EventLoop.h"
#include "EventLoopTestCommon.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include "TestHarness.h"

namespace UE::EventLoop
{
	struct FMockTimerHandleTraits
	{
		static constexpr const TCHAR* Name = TEXT("MockTimerHandle");
	};

	struct FEventLoopMockTraits
	{
		static FORCEINLINE uint32 GetCurrentThreadId()
		{
			return CurrentThreadId;
		}

		static FORCEINLINE FTimespan GetCurrentTime()
		{
			return CurrentTime;
		}

		static FORCEINLINE bool IsEventLoopThread(uint32 EventLoopThreadId)
		{
			return EventLoopThreadId == GetCurrentThreadId();
		}

		static FORCEINLINE bool IsInitialized(uint32 EventLoopThreadId)
		{
			return (EventLoopThreadId != 0);
		}

		static FORCEINLINE void CheckInitialized(uint32 EventLoopThreadId)
		{
			bCheckInitializedTriggered = (EventLoopThreadId == 0);
		}

		static FORCEINLINE void CheckNotInitialized(uint32 EventLoopThreadId)
		{
			bCheckNotInitializedTriggered = (EventLoopThreadId != 0);
		}

		static FORCEINLINE void CheckIsEventLoopThread(uint32 EventLoopThreadId)
		{
			bCheckIsEventLoopThreadTriggered = !IsEventLoopThread(EventLoopThreadId);
		}

		static FORCEINLINE bool IsShutdownRequested(bool bInShutdownRequested)
		{
			return bShutdownRequested || bInShutdownRequested;
		}

		struct FTimerManagerTraits : public FTimerManagerTraitsBase
		{
			static void CheckIsManagerThread(bool bIsManagerThread)
			{
				bCheckIsManagerThreadTriggered |= !bIsManagerThread;
			}

			using FTimerHeapAllocatorType = TInlineAllocator<32>;
			using FTimerRepeatAllocatorType = TInlineAllocator<32>;

			struct FStorageTraits
			{
				static uint32 GetCurrentThreadId()
				{
					return CurrentThreadId;
				}

				static bool IsManagerThread(uint32 ManagerThreadId)
				{
					return ManagerThreadId == GetCurrentThreadId();
				}

				static void CheckNotInitialized(uint32 ManagerThreadId)
				{
					bCheckNotInitializedTriggered = (ManagerThreadId != 0);
				}

				static void CheckIsManagerThread(uint32 ManagerThreadId)
				{
					bCheckIsManagerThreadTriggered |= !IsManagerThread(ManagerThreadId);
				}

				static constexpr bool bStorageAccessThreadChecksEnabled = true;
				using InternalHandleArryAllocatorType = TInlineAllocator<32>;
				using FExternalHandle = FTimerHandle;

				static void ResetTestConditions()
				{
					CurrentThreadId = 1;
					bCheckNotInitializedTriggered = false;
					bCheckIsManagerThreadTriggered = false;
				}

				static uint32 CurrentThreadId;
				static bool bCheckNotInitializedTriggered;
				static bool bCheckIsManagerThreadTriggered;
			};

			static void ResetTestConditions()
			{
				FStorageTraits::ResetTestConditions();
				bCheckIsManagerThreadTriggered = false;
			}

			static bool bCheckIsManagerThreadTriggered;
		};

		static void ResetTestConditions()
		{
			FTimerManagerTraits::ResetTestConditions();
			CurrentThreadId = 1;
			CurrentTime = FTimespan::Zero();
			bCheckInitializedTriggered = false;
			bCheckNotInitializedTriggered = false;
			bCheckIsEventLoopThreadTriggered = false;
			bShutdownRequested = false;
		}

		static uint32 CurrentThreadId;
		static FTimespan CurrentTime;
		static bool bCheckInitializedTriggered;
		static bool bCheckNotInitializedTriggered;
		static bool bCheckIsEventLoopThreadTriggered;
		static bool bShutdownRequested;
	};

	uint32 FEventLoopMockTraits::CurrentThreadId = 1;
	FTimespan FEventLoopMockTraits::CurrentTime = FTimespan::Zero();
	bool FEventLoopMockTraits::bCheckInitializedTriggered = false;
	bool FEventLoopMockTraits::bCheckNotInitializedTriggered = false;
	bool FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered = false;
	bool FEventLoopMockTraits::bShutdownRequested = false;
	bool FEventLoopMockTraits::FTimerManagerTraits::bCheckIsManagerThreadTriggered = false;
	uint32 FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::CurrentThreadId = 1;
	bool FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::bCheckNotInitializedTriggered = false;
	bool FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::bCheckIsManagerThreadTriggered = false;

	class FIOAccessMock final : public FNoncopyable
	{
	public:
		// Nothing needed for now.
	};

	class FIOManagerMock final : public IIOManager
	{
	public:
		using FIOAccess = FIOAccessMock;

		struct FParams
		{
		};

		FIOManagerMock(IEventLoop& InEventLoop, FParams&&)
			: EventLoop(InEventLoop)
		{
		}

		virtual ~FIOManagerMock() = default;

		virtual bool Init() override
		{
			bHasInitialized = true;
			return bInitReturnValue;
		}

		virtual void Shutdown() override
		{
			bHasShutdown = true;

			// A producer acting while the backend shuts down: after the loop's drain, before its completed flag.
			if (OnShutdown)
			{
				TUniqueFunction<void()> Hook = MoveTemp(OnShutdown);
				Hook();
			}
		}

		virtual void Notify() override
		{
			bHasNotified = true;
			++NotifyCount;
			if (!bHasInitialized)
			{
				bNotifiedBeforeInit = true;
			}
			if (bHasShutdown)
			{
				bNotifiedAfterShutdown = true;
			}
		}

		virtual void Poll(FTimespan WaitTime) override
		{
			CHECK(bHasNotified == bExpectedNotify);
			CHECK(WaitTime == ExpectedWaitTime);

			// A backend callback posting from inside Poll.
			if (bPostTaskFromPoll)
			{
				bPostTaskFromPoll = false;
				EventLoop.PostAsyncTask([]() { bTaskPostedFromPollRan = true; });
			}
		}

		FIOAccess& GetIOAccess()
		{
			return IOAccess;
		}

		static void ResetTestConditions()
		{
			bHasInitialized = false;
			bInitReturnValue = true;
			bHasNotified = false;
			bExpectedNotify = false;
			bHasShutdown = false;
			ExpectedWaitTime = FTimespan::Zero();
			NotifyCount = 0;
			bNotifiedBeforeInit = false;
			bNotifiedAfterShutdown = false;
			bPostTaskFromPoll = false;
			bTaskPostedFromPollRan = false;
			OnShutdown.Reset();
		}

		static bool bHasInitialized;
		static bool bInitReturnValue;
		static bool bHasNotified;
		static bool bExpectedNotify;
		static bool bHasShutdown;
		static FTimespan ExpectedWaitTime;
		static int32 NotifyCount;
		static bool bNotifiedBeforeInit;
		static bool bNotifiedAfterShutdown;
		static bool bPostTaskFromPoll;
		static bool bTaskPostedFromPollRan;
		static TUniqueFunction<void()> OnShutdown;

		FIOAccess IOAccess;
		IEventLoop& EventLoop;
	};

	bool FIOManagerMock::bHasInitialized = false;
	bool FIOManagerMock::bInitReturnValue = true;
	bool FIOManagerMock::bHasNotified = false;
	bool FIOManagerMock::bExpectedNotify = false;
	bool FIOManagerMock::bHasShutdown = false;
	FTimespan FIOManagerMock::ExpectedWaitTime = FTimespan::Zero();
	int32 FIOManagerMock::NotifyCount = 0;
	bool FIOManagerMock::bNotifiedBeforeInit = false;
	bool FIOManagerMock::bNotifiedAfterShutdown = false;
	bool FIOManagerMock::bPostTaskFromPoll = false;
	bool FIOManagerMock::bTaskPostedFromPollRan = false;
	TUniqueFunction<void()> FIOManagerMock::OnShutdown;

	TEST_CASE("EventLoop", "[Online][EventLoop][Smoke]")
	{
		FIOManagerMock::ResetTestConditions();
		FEventLoopMockTraits::ResetTestConditions();
		TEventLoop<FIOManagerMock, FEventLoopMockTraits> EventLoop;

		const FTimespan InfiniteWait(std::numeric_limits<int64>::max());
		const uint32 EventLoopThreadId = 1;
		FEventLoopMockTraits::CurrentThreadId = EventLoopThreadId;
		FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::CurrentThreadId = EventLoopThreadId;

		SECTION("Single init call")
		{
			EventLoop.Init();
			CHECK(!FEventLoopMockTraits::bCheckNotInitializedTriggered);
			CHECK(FIOManagerMock::bHasInitialized);
		}

		SECTION("Double init call")
		{
			EventLoop.Init();
			EventLoop.Init();
			CHECK(FEventLoopMockTraits::bCheckNotInitializedTriggered);
		}

		SECTION("Call Run before Init")
		{
			FEventLoopMockTraits::bShutdownRequested = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;

			EventLoop.Run();
			CHECK(FEventLoopMockTraits::bCheckInitializedTriggered);
		}

		SECTION("Call RunOnce before Init")
		{
			FEventLoopMockTraits::bShutdownRequested = true;

			EventLoop.RunOnce(FTimespan::Zero());
			CHECK(FEventLoopMockTraits::bCheckInitializedTriggered);
		}

		SECTION("Call RequestShutdown before Init")
		{
			EventLoop.RequestShutdown();

			// Request shutdown is allowed to be called before init.
			CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);

			// Check that loop is shutdown when run after calling init.
			CHECK(EventLoop.Init());

			FIOManagerMock::bExpectedNotify = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			CHECK(!EventLoop.RunOnce(InfiniteWait));
		}

		SECTION("Call SetTimer before Init")
		{
			bool bTimerRan = false;
			FTimerHandle Handle = EventLoop.SetTimer([&bTimerRan](){ bTimerRan = true; }, FTimespan::FromSeconds(1));
			CHECK(Handle.IsValid());

			// Request shutdown is allowed to be called before init.
			CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);

			// Check that timer is run when run after calling init.
			CHECK(EventLoop.Init());

			// The first run schedules the timer. It will not wait because it has been interrupted.
			FIOManagerMock::bExpectedNotify = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			CHECK(EventLoop.RunOnce(InfiniteWait));

			// The second run will run until the timer duration and fire the timer.
			FIOManagerMock::bHasNotified = false;
			FIOManagerMock::bExpectedNotify = false;
			FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1);
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(bTimerRan);
		}

		SECTION("Call ClearTimer before Init")
		{
			bool bTimerRan = false;
			FTimerHandle Handle = EventLoop.SetTimer([&bTimerRan](){ bTimerRan = true; }, FTimespan::FromSeconds(1));
			CHECK(Handle.IsValid());

			EventLoop.ClearTimer(Handle);

			// Request shutdown is allowed to be called before init.
			CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);

			// Check that timer is not run when run after calling init.
			CHECK(EventLoop.Init());

			// The first run schedules the timer. It will not wait because it has been interrupted.
			FIOManagerMock::bExpectedNotify = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			CHECK(EventLoop.RunOnce(InfiniteWait));

			// The second run would have fired the timer, but it is no longer expected to be present.
			FIOManagerMock::bHasNotified = false;
			FIOManagerMock::bExpectedNotify = false;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1);
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(!bTimerRan);
		}

		SECTION("Call PostAsyncTask before Init")
		{
			bool bTaskTriggered = false;
			EventLoop.PostAsyncTask([&bTaskTriggered](){ bTaskTriggered = true; });

			// PostAsyncTask is allowed to be called before init.
			CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);

			// Check that task is run when run after calling init.
			CHECK(EventLoop.Init());

			// Loop is expected to have been interrupted due to scheduling a task.
			FIOManagerMock::bExpectedNotify = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(bTaskTriggered);
		}

		SECTION("Init - IOManager failure propagated")
		{
			FIOManagerMock::bInitReturnValue = false;
			CHECK(!EventLoop.Init());
		}

		SECTION("Pre-init producer calls notify the backend once, after its Init")
		{
			bool bFirstTaskRan = false;
			bool bSecondTaskRan = false;
			EventLoop.PostAsyncTask([&bFirstTaskRan]() { bFirstTaskRan = true; });
			EventLoop.PostAsyncTask([&bSecondTaskRan]() { bSecondTaskRan = true; });
			EventLoop.SetTimer([]() {}, FTimespan::FromSeconds(1));
			CHECK(FIOManagerMock::NotifyCount == 0);

			CHECK(EventLoop.Init());
			CHECK(FIOManagerMock::NotifyCount == 1);
			CHECK(!FIOManagerMock::bNotifiedBeforeInit);

			FIOManagerMock::bExpectedNotify = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(bFirstTaskRan);
			CHECK(bSecondTaskRan);
		}

		SECTION("A producer call between Init and the first Poll adds no Notify")
		{
			bool bFirstTaskRan = false;
			bool bSecondTaskRan = false;
			EventLoop.PostAsyncTask([&bFirstTaskRan]() { bFirstTaskRan = true; });
			CHECK(EventLoop.Init());
			CHECK(FIOManagerMock::NotifyCount == 1);

			// Init's deferred wake has reached the backend; until the first Poll clears it, calls find it pending.
			EventLoop.PostAsyncTask([&bSecondTaskRan]() { bSecondTaskRan = true; });
			EventLoop.SetTimer([]() {}, FTimespan::FromSeconds(1));
			CHECK(FIOManagerMock::NotifyCount == 1);

			FIOManagerMock::bExpectedNotify = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(bFirstTaskRan);
			CHECK(bSecondTaskRan);

			// The iteration cleared the wake, so the next call reaches the backend again.
			EventLoop.PostAsyncTask([]() {});
			CHECK(FIOManagerMock::NotifyCount == 2);
		}

		SECTION("Run after a failed backend Init passes the initialized check")
		{
			FIOManagerMock::bInitReturnValue = false;
			CHECK(!EventLoop.Init());

			FEventLoopMockTraits::bShutdownRequested = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			EventLoop.Run();
			CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
		}

		SECTION("Clock steps backwards: timers hold and loop time follows the clock")
		{
			bool bTimerRan = false;
			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(5);
			CHECK(EventLoop.Init());

			FIOManagerMock::bExpectedNotify = true;
			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			EventLoop.SetTimer([&bTimerRan]() { bTimerRan = true; }, FTimespan::FromSeconds(1));
			EventLoop.RunOnce(InfiniteWait); // activates the timer, due after 1 s of measured time
			CHECK(!bTimerRan);

			// The clock steps back 3 s: the measured delta clamps to zero and the timer holds.
			FIOManagerMock::bHasNotified = false;
			FIOManagerMock::bExpectedNotify = false;
			FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(2);
			EventLoop.RunOnce(InfiniteWait);
			CHECK(!bTimerRan);
			CHECK(EventLoop.GetLoopTime() == FTimespan::FromSeconds(2));

			// One measured second later the timer fires, at clock 3 s rather than 6 s.
			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(3);
			EventLoop.RunOnce(InfiniteWait);
			CHECK(bTimerRan);
			CHECK(EventLoop.GetLoopTime() == FTimespan::FromSeconds(3));
		}

		SECTION("GetLoopTime - returns time captured at Init")
		{
			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(5);
			EventLoop.Init();
			CHECK(EventLoop.GetLoopTime() == FTimespan::FromSeconds(5));
		}

		SECTION("GetLoopTime - updates after each RunOnce")
		{
			EventLoop.Init();

			FIOManagerMock::ExpectedWaitTime = InfiniteWait;
			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(2);
			EventLoop.RunOnce(InfiniteWait);
			CHECK(EventLoop.GetLoopTime() == FTimespan::FromSeconds(2));

			FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(5);
			EventLoop.RunOnce(InfiniteWait);
			CHECK(EventLoop.GetLoopTime() == FTimespan::FromSeconds(5));
		}

		SECTION("GetLoopTime - fires check when called from wrong thread")
		{
			EventLoop.Init(); // EventLoopThreadId set to CurrentThreadId (1).
			FEventLoopMockTraits::CurrentThreadId = 2;
			EventLoop.GetLoopTime();
			CHECK(FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
		}

		SECTION("Initialized")
		{
			EventLoop.Init();

			SECTION("Call Run")
			{
				FEventLoopMockTraits::bShutdownRequested = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;

				EventLoop.Run();

				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
			}

			SECTION("Call RunOnce - no shutdown")
			{
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);

				bool bContinueRunning = EventLoop.RunOnce(FIOManagerMock::ExpectedWaitTime);
				CHECK(bContinueRunning == true);

				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
			}

			SECTION("Call RunOnce - shutdown")
			{
				FEventLoopMockTraits::bShutdownRequested = true;
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);

				bool bContinueRunning = EventLoop.RunOnce(FIOManagerMock::ExpectedWaitTime);
				CHECK(bContinueRunning == false);

				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
				CHECK(FIOManagerMock::bHasShutdown);
			}

			SECTION("Call SetTimer")
			{
				bool bTimerRan = false;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FIOManagerMock::bExpectedNotify = true;

				EventLoop.SetTimer([&](){ bTimerRan = true; }, FTimespan::FromSeconds(1));
				EventLoop.RunOnce(InfiniteWait);
				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
				CHECK(!bTimerRan);

				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1);
				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = false;
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bTimerRan);

				bTimerRan = false;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(2);
				FIOManagerMock::bExpectedNotify = false;
				EventLoop.RunOnce(InfiniteWait);
				CHECK(!bTimerRan);
			}

			SECTION("Call SetTimer - repeating")
			{
				bool bTimerRan = false;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FIOManagerMock::bExpectedNotify = true;
				EventLoop.SetTimer([&](){ bTimerRan = true; }, FTimespan::FromSeconds(1), true);
				EventLoop.RunOnce(InfiniteWait);
				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
				CHECK(!bTimerRan);

				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1);
				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = false;
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bTimerRan);

				bTimerRan = false;
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(2);
				FIOManagerMock::bExpectedNotify = false;
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bTimerRan);
			}

			SECTION("Call ClearTimer")
			{
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FIOManagerMock::bExpectedNotify = false; // Invalid handle - no notify expected.

				FTimerHandle Handle;
				EventLoop.ClearTimer(Handle);
				EventLoop.RunOnce(FIOManagerMock::ExpectedWaitTime);

				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
			}

			SECTION("Call PostAsyncTask")
			{
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FIOManagerMock::bExpectedNotify = true;

				bool bTaskRan = false;
				EventLoop.PostAsyncTask([&bTaskRan](){ bTaskRan = true; });
				EventLoop.RunOnce(FIOManagerMock::ExpectedWaitTime);

				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
				CHECK(bTaskRan);
			}

			SECTION("Call RequestShutdown")
			{
				bool bContinueRunning = false;

				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FIOManagerMock::bExpectedNotify = true;

				bool bShutdownCompleted = false;
				EventLoop.RequestShutdown([&bShutdownCompleted](){ bShutdownCompleted = true; });
				bContinueRunning = EventLoop.RunOnce(InfiniteWait);

				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
				CHECK(bShutdownCompleted);
				CHECK(!bContinueRunning);

				// Request again after requested.
				bShutdownCompleted = false;
				EventLoop.RequestShutdown([&bShutdownCompleted](){ bShutdownCompleted = true; });
				CHECK(bShutdownCompleted);
				CHECK(!bContinueRunning);

				EventLoop.RunOnce(InfiniteWait);
			}

			SECTION("Call RunOnce - returns false without polling after shutdown")
			{
				// Drive the loop to shutdown.
				FEventLoopMockTraits::bShutdownRequested = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				CHECK(!EventLoop.RunOnce(InfiniteWait));

				// A subsequent RunOnce must return false immediately without calling Poll or
				// Shutdown again. If Poll is incorrectly called it will receive a WaitTime that
				// mismatches ExpectedWaitTime, causing the internal CHECK inside Poll to fire.
				FIOManagerMock::bHasShutdown = false;
				FIOManagerMock::ExpectedWaitTime = FTimespan::Zero();
				CHECK(!EventLoop.RunOnce(FTimespan::FromSeconds(999)));
				CHECK(!FIOManagerMock::bHasShutdown);
			}

			SECTION("Call SetTimer - invalid parameters return invalid handle")
			{
				// None of these produce a valid timer. SetTimer still wakes the loop once; the section never calls
				// RunOnce, so the mock's Poll check is not reached.
				FTimerHandle Handle;

				// Null callback.
				Handle = EventLoop.SetTimer(FTimerCallback(), FTimespan::FromSeconds(1));
				CHECK(!Handle.IsValid());

				// Negative rate.
				Handle = EventLoop.SetTimer([](){ }, FTimespan::FromSeconds(-1));
				CHECK(!Handle.IsValid());

				// FirstDelay on a non-repeating timer.
				Handle = EventLoop.SetTimer([](){ }, FTimespan::FromSeconds(1), false, FTimespan::FromSeconds(1));
				CHECK(!Handle.IsValid());

				// Negative FirstDelay.
				Handle = EventLoop.SetTimer([](){ }, FTimespan::FromSeconds(1), true, FTimespan::FromSeconds(-1));
				CHECK(!Handle.IsValid());
			}

			SECTION("Call SetTimer - repeating with FirstDelay")
			{
				bool bTimerRan = false;

				// Activate the timer. The heap is empty at this point so Poll waits infinitely.
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.SetTimer([&bTimerRan](){ bTimerRan = true; }, FTimespan::FromSeconds(1), true, FTimespan::FromSeconds(2));
				EventLoop.RunOnce(InfiniteWait); // activates timer with Expiration = 0 + FirstDelay(2s)
				CHECK(!bTimerRan);

				// Poll wait is clamped to FirstDelay (2s), not Rate (1s).
				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = false;
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(2);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1); // Rate elapsed, but not FirstDelay.
				EventLoop.RunOnce(InfiniteWait);
				CHECK(!bTimerRan);

				// FirstDelay elapsed - timer fires and reschedules at Rate.
				// Poll wait = Expiration(2s) - InternalTime(1s) = 1s.
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(2);
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bTimerRan);

				// Timer repeats at Rate going forward.
				bTimerRan = false;
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(3);
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bTimerRan);
			}

			SECTION("Call SetTimer - multiple timers fire in order")
			{
				bool bFirstTimerRan = false;
				bool bSecondTimerRan = false;

				// The first SetTimer notifies and the second finds the wake pending; bHasNotified is true either way.
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.SetTimer([&bFirstTimerRan](){ bFirstTimerRan = true; }, FTimespan::FromSeconds(1));
				EventLoop.SetTimer([&bSecondTimerRan](){ bSecondTimerRan = true; }, FTimespan::FromSeconds(2));
				EventLoop.RunOnce(InfiniteWait); // activates both timers
				CHECK(!bFirstTimerRan);
				CHECK(!bSecondTimerRan);

				// Poll is clamped to the nearest expiration (1s).
				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = false;
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1);
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bFirstTimerRan);
				CHECK(!bSecondTimerRan);

				// Poll clamped to remaining time until second timer:
				// Expiration(2s) - InternalTime(1s) = 1s.
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(2);
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bSecondTimerRan);
			}

			SECTION("Call ClearTimer - valid handle")
			{
				bool bTimerRan = false;
				bool bTimerCleared = false;

				// Activate the timer.
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FTimerHandle Handle = EventLoop.SetTimer([&bTimerRan](){ bTimerRan = true; }, FTimespan::FromSeconds(1));
				CHECK(Handle.IsValid());
				EventLoop.RunOnce(InfiniteWait); // timer is now active in the heap

				// Clear the valid handle - should notify. The timer is still in the heap
				// during GetNextTimeout so Poll is clamped to its remaining time (1s).
				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				EventLoop.ClearTimer(Handle, [&bTimerCleared](){ bTimerCleared = true; });
				CHECK(!Handle.IsValid());
				EventLoop.RunOnce(InfiniteWait); // processes removal and fires OnTimerCleared
				CHECK(bTimerCleared);
				CHECK(!bTimerRan);

				// Advance past the original expiration - the cleared timer must not fire.
				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = false;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait; // heap is now empty
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1);
				EventLoop.RunOnce(InfiniteWait);
				CHECK(!bTimerRan);
			}

			SECTION("Call RequestShutdown - multiple callbacks queued before RunOnce")
			{
				bool bFirstShutdownCompleted = false;
				bool bSecondShutdownCompleted = false;

				// Only the first RequestShutdown calls TryNotify; the second queues its
				// callback without notifying since shutdown is already requested.
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.RequestShutdown([&bFirstShutdownCompleted](){ bFirstShutdownCompleted = true; });
				EventLoop.RequestShutdown([&bSecondShutdownCompleted](){ bSecondShutdownCompleted = true; });

				bool bContinueRunning = EventLoop.RunOnce(InfiniteWait);
				CHECK(!bContinueRunning);
				CHECK(bFirstShutdownCompleted);
				CHECK(bSecondShutdownCompleted);
			}

			SECTION("Call PostAsyncTask - task posts another task in same iteration")
			{
				bool bFirstTaskRan = false;
				bool bSecondTaskRan = false;

				// The second task is enqueued while RunAsyncTasks is draining the queue.
				// The while loop picks it up before returning, so both run in one RunOnce.
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.PostAsyncTask([&](){
					bFirstTaskRan = true;
					EventLoop.PostAsyncTask([&bSecondTaskRan](){ bSecondTaskRan = true; });
				});
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bFirstTaskRan);
				CHECK(bSecondTaskRan);
			}

			SECTION("Timer callback posts async task in same RunOnce iteration")
			{
				bool bTimerRan = false;
				bool bTaskRan = false;

				// Activate the timer.
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.SetTimer([&](){
					bTimerRan = true;
					EventLoop.PostAsyncTask([&bTaskRan](){ bTaskRan = true; });
				}, FTimespan::FromSeconds(1));
				EventLoop.RunOnce(InfiniteWait);

				// Timer fires during Tick; callback posts a task. RunAsyncTasks runs
				// immediately after Tick in the same RunOnce, so the task executes here too.
				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = false;
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromSeconds(1);
				FEventLoopMockTraits::CurrentTime = FTimespan::FromSeconds(1);
				EventLoop.RunOnce(InfiniteWait);
				CHECK(bTimerRan);
				CHECK(bTaskRan);
			}

			SECTION("Shutdown callback runs after the backend has shut down")
			{
				bool bBackendShutdownBeforeCallback = false;
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.RequestShutdown([&bBackendShutdownBeforeCallback]()
				{
					bBackendShutdownBeforeCallback = FIOManagerMock::bHasShutdown;
				});
				CHECK(!EventLoop.RunOnce(InfiniteWait));
				CHECK(bBackendShutdownBeforeCallback);
			}

			SECTION("RunOnce wait is capped by the caller before the timer expiry")
			{
				bool bTimerRan = false;
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.SetTimer([&bTimerRan]() { bTimerRan = true; }, FTimespan::FromSeconds(1));
				EventLoop.RunOnce(InfiniteWait); // activates the timer, due in 1 s

				FIOManagerMock::bHasNotified = false;
				FIOManagerMock::bExpectedNotify = false;

				// A zero caller wait reaches the backend as zero.
				FIOManagerMock::ExpectedWaitTime = FTimespan::Zero();
				CHECK(EventLoop.RunOnce(FTimespan::Zero()));

				// A caller wait shorter than the expiry reaches the backend unchanged.
				FIOManagerMock::ExpectedWaitTime = FTimespan::FromMilliseconds(500);
				CHECK(EventLoop.RunOnce(FTimespan::FromMilliseconds(500)));
				CHECK(!bTimerRan);
			}

			SECTION("Tasks run in posting order")
			{
				TArray<int32> Order;
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.PostAsyncTask([&Order]() { Order.Add(1); });
				EventLoop.PostAsyncTask([&Order]() { Order.Add(2); });
				EventLoop.PostAsyncTask([&Order]() { Order.Add(3); });
				EventLoop.RunOnce(InfiniteWait);
				REQUIRE(Order.Num() == 3);
				CHECK(Order[0] == 1);
				CHECK(Order[1] == 2);
				CHECK(Order[2] == 3);
			}

			SECTION("N posts between two iterations cause one Notify")
			{
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				int32 TasksRun = 0;
				for (int32 Index = 0; Index < 100; ++Index)
				{
					EventLoop.PostAsyncTask([&TasksRun]() { ++TasksRun; });
				}
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(EventLoop.RunOnce(InfiniteWait));
				CHECK(TasksRun == 100);
			}

			SECTION("N timers between two iterations cause one Notify")
			{
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				for (int32 Index = 0; Index < 10; ++Index)
				{
					EventLoop.SetTimer([]() {}, FTimespan::FromSeconds(1));
				}
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(EventLoop.RunOnce(InfiniteWait)); // activates the timers
			}

			SECTION("Posts, timers and clears between two iterations cause one Notify")
			{
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				int32 TasksRun = 0;
				bool bTimerCleared = false;
				EventLoop.PostAsyncTask([&TasksRun]() { ++TasksRun; });
				FTimerHandle Handle = EventLoop.SetTimer([]() {}, FTimespan::FromSeconds(1));
				EventLoop.ClearTimer(Handle, [&bTimerCleared]() { bTimerCleared = true; });
				EventLoop.PostAsyncTask([&TasksRun]() { ++TasksRun; });
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(EventLoop.RunOnce(InfiniteWait));
				CHECK(TasksRun == 2);
				CHECK(bTimerCleared);
			}

			SECTION("The first producer call after an iteration notifies again")
			{
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.PostAsyncTask([]() {});
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(EventLoop.RunOnce(InfiniteWait));

				FIOManagerMock::bHasNotified = false;
				EventLoop.PostAsyncTask([]() {});
				EventLoop.PostAsyncTask([]() {});
				CHECK(FIOManagerMock::NotifyCount == 2);
				CHECK(EventLoop.RunOnce(InfiniteWait));
			}

			SECTION("A post from a backend callback inside Poll notifies and runs in the same iteration")
			{
				// Nothing has notified when Poll is entered; the post inside it is the first producer call.
				FIOManagerMock::bExpectedNotify = false;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FIOManagerMock::bPostTaskFromPoll = true;
				CHECK(EventLoop.RunOnce(InfiniteWait));
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(FIOManagerMock::bTaskPostedFromPollRan);
			}

			SECTION("A post from a backend callback inside Poll after a post between iterations adds no Notify")
			{
				// The earlier post's wake is still pending inside Poll, so the in-Poll post coalesces with it; both
				// tasks run in this iteration's drain.
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				FIOManagerMock::bPostTaskFromPoll = true;
				bool bTaskRan = false;
				EventLoop.PostAsyncTask([&bTaskRan]() { bTaskRan = true; });
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(EventLoop.RunOnce(InfiniteWait));
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(bTaskRan);
				CHECK(FIOManagerMock::bTaskPostedFromPollRan);
			}

			SECTION("RequestShutdown after a post between iterations adds no Notify")
			{
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				bool bTaskRan = false;
				bool bShutdownCallbackRan = false;
				EventLoop.PostAsyncTask([&bTaskRan]() { bTaskRan = true; });
				CHECK(FIOManagerMock::NotifyCount == 1);

				// The shutdown request finds the wake pending; the loop wakes on it and sees the request after its drain.
				EventLoop.RequestShutdown([&bShutdownCallbackRan]() { bShutdownCallbackRan = true; });
				CHECK(FIOManagerMock::NotifyCount == 1);
				CHECK(!EventLoop.RunOnce(InfiniteWait));
				CHECK(bTaskRan);
				CHECK(bShutdownCallbackRan);
			}

			SECTION("RunOnce from another thread id trips the timer manager's thread check")
			{
				FEventLoopMockTraits::CurrentThreadId = 2;
				FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::CurrentThreadId = 2;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				CHECK(EventLoop.RunOnce(InfiniteWait));
				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
				CHECK(FEventLoopMockTraits::FTimerManagerTraits::bCheckIsManagerThreadTriggered);
				CHECK(FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::bCheckIsManagerThreadTriggered);
			}

			SECTION("Run from another thread id trips the timer manager's thread check")
			{
				FEventLoopMockTraits::CurrentThreadId = 2;
				FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::CurrentThreadId = 2;
				FEventLoopMockTraits::bShutdownRequested = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.Run();
				CHECK(!FEventLoopMockTraits::bCheckInitializedTriggered);
				CHECK(!FEventLoopMockTraits::bCheckIsEventLoopThreadTriggered);
				CHECK(FEventLoopMockTraits::FTimerManagerTraits::bCheckIsManagerThreadTriggered);
				CHECK(FEventLoopMockTraits::FTimerManagerTraits::FStorageTraits::bCheckIsManagerThreadTriggered);
			}

			SECTION("Producer calls after shutdown completed wake the backend once")
			{
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.RequestShutdown();
				CHECK(!EventLoop.RunOnce(InfiniteWait));
				REQUIRE(FIOManagerMock::bHasShutdown);

				// The shutdown iteration cleared the pending wake, so the first call notifies and the rest find it
				// pending.
				const int32 NotifiesBefore = FIOManagerMock::NotifyCount;

				FTimerHandle Handle = EventLoop.SetTimer([]() {}, FTimespan::FromSeconds(1));
				CHECK(FIOManagerMock::NotifyCount == NotifiesBefore + 1);

				EventLoop.ClearTimer(Handle);
				CHECK(FIOManagerMock::NotifyCount == NotifiesBefore + 1);

				EventLoop.PostAsyncTask([]() {});
				CHECK(FIOManagerMock::NotifyCount == NotifiesBefore + 1);

				// A late shutdown request runs its callback on the caller.
				bool bLateCallbackRan = false;
				EventLoop.RequestShutdown([&bLateCallbackRan]() { bLateCallbackRan = true; });
				CHECK(bLateCallbackRan);
				CHECK(FIOManagerMock::NotifyCount == NotifiesBefore + 1);

				CHECK(FIOManagerMock::bNotifiedAfterShutdown);
			}

			SECTION("Task posted from a shutdown completion callback is dropped")
			{
				// The dropped task stays queued in the loop after the section ends; the static outlives it.
				static bool bTaskRan = false;
				bTaskRan = false;
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.RequestShutdown([&EventLoop]()
				{
					EventLoop.PostAsyncTask([]() { bTaskRan = true; });
				});
				CHECK(!EventLoop.RunOnce(InfiniteWait));
				CHECK(!bTaskRan);

				// A further iteration returns at once and runs nothing.
				CHECK(!EventLoop.RunOnce(InfiniteWait));
				CHECK(!bTaskRan);
			}

			SECTION("A task posted while the backend shuts down is released when shutdown completes")
			{
				// The task holds the flag's only other reference, so uniqueness shows the loop has let the task go.
				TSharedRef<bool> TaskRanFlag = MakeShared<bool>(false);
				FIOManagerMock::OnShutdown = [&EventLoop, &TaskRanFlag]()
				{
					EventLoop.PostAsyncTask([TaskRanFlag]() { *TaskRanFlag = true; });
				};
				bool bCompleted = false;
				FIOManagerMock::bExpectedNotify = true;
				FIOManagerMock::ExpectedWaitTime = InfiniteWait;
				EventLoop.RequestShutdown([&bCompleted]() { bCompleted = true; });
				CHECK(!EventLoop.RunOnce(InfiniteWait));
				CHECK(bCompleted);
				CHECK(!*TaskRanFlag);
				CHECK(TaskRanFlag.IsUnique());
			}
		}
	}
} // UE::EventLoop
