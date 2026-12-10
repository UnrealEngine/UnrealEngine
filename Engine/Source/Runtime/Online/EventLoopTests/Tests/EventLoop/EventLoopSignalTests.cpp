// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "EventLoop/EventLoop.h"
#include "EventLoop/EventLoopIOManagerNull.h"
#include "EventLoop/EventLoopSignal.h"
#include "EventLoop/IEventLoop.h"
#include "EventLoopTestCommon.h"
#include "Misc/ScopeExit.h"
#include "Misc/Timespan.h"
#include "TestHarness.h"
#include "TestMacros/Assertions.h"

#include <limits>
#include <new>

namespace UE::EventLoop
{
	namespace
	{
		// Fakes which thread is the loop thread; time and the timer manager keep their default behavior.
		struct FSignalTestTraits : public FEventLoopTraitsBase
		{
			static uint32 GetCurrentThreadId()
			{
				return CurrentThreadId;
			}

			static bool IsEventLoopThread(uint32 EventLoopThreadId)
			{
				return EventLoopThreadId == CurrentThreadId;
			}

			static void CheckIsEventLoopThread(uint32 EventLoopThreadId)
			{
				bCheckIsEventLoopThreadTriggered = !IsEventLoopThread(EventLoopThreadId);
			}

			using FTimerManagerTraits = FTimerManagerDefaultTraits;

			static uint32 CurrentThreadId;
			static bool bCheckIsEventLoopThreadTriggered;
		};

		uint32 FSignalTestTraits::CurrentThreadId = 1;
		bool FSignalTestTraits::bCheckIsEventLoopThreadTriggered = false;

		// A backend that never waits and records Shutdown and Notify.
		class FSignalTestIOManager final : public IIOManager
		{
		public:
			using FIOAccess = FIOAccessNull;

			struct FParams
			{
			};

			FSignalTestIOManager(IEventLoop&, FParams&&)
			{
			}

			virtual bool Init() override
			{
				return true;
			}

			virtual void Shutdown() override
			{
				bHasShutdown = true;
			}

			virtual void Notify() override
			{
				++NotifyCount;
			}

			virtual void Poll(FTimespan WaitTime) override
			{
			}

			FIOAccess& GetIOAccess()
			{
				return IOAccess;
			}

			static void ResetTestConditions()
			{
				bHasShutdown = false;
				NotifyCount = 0;
			}

			static bool bHasShutdown;
			static int32 NotifyCount;

		private:
			FIOAccess IOAccess;
		};

		bool FSignalTestIOManager::bHasShutdown = false;
		int32 FSignalTestIOManager::NotifyCount = 0;

		// Counts live instances, so a callback that captures one shows whether the loop released it.
		struct FSignalTestCountedCapture
		{
			FSignalTestCountedCapture()
			{
				++NumAlive;
			}

			FSignalTestCountedCapture(FSignalTestCountedCapture&&)
			{
				++NumAlive;
			}

			~FSignalTestCountedCapture()
			{
				--NumAlive;
			}

			int32 Value = 1;

			static int32 NumAlive;
		};

		int32 FSignalTestCountedCapture::NumAlive = 0;

		using FSignalTestLoop = TEventLoop<FSignalTestIOManager, FSignalTestTraits>;

		constexpr uint32 SignalTestLoopThreadId = 1;
		constexpr uint32 SignalTestOtherThreadId = 2;
	}

	TEST_CASE("EventLoop::Signal", "[Online][EventLoop][Smoke]")
	{
		FSignalTestIOManager::ResetTestConditions();
		FSignalTestTraits::CurrentThreadId = SignalTestLoopThreadId;
		FSignalTestTraits::bCheckIsEventLoopThreadTriggered = false;
		const FTimespan InfiniteWait(std::numeric_limits<int64>::max());

		// The signal outlives the loop, which detaches it on destruction.
		FEventLoopSignal Signal;
		FSignalTestLoop EventLoop;
		REQUIRE(EventLoop.Init());
		int32 CallbackCount = 0;

		SECTION("N triggers cause one callback and one Notify; a later iteration without a trigger runs nothing")
		{
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			CHECK(Signal.IsRegistered());
			CHECK(FSignalTestIOManager::NotifyCount == 0);

			for (int32 Index = 0; Index < 10; ++Index)
			{
				Signal.Trigger();
			}
			CHECK(FSignalTestIOManager::NotifyCount == 1);
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
		}

		SECTION("The callback runs after timers and before posted tasks")
		{
			TArray<int32> Order;
			EventLoop.RegisterSignal(Signal, [&Order]() { Order.Add(2); });
			EventLoop.SetTimer([&Order]() { Order.Add(1); }, FTimespan::Zero());
			Signal.Trigger();
			EventLoop.PostAsyncTask([&Order]() { Order.Add(3); });

			CHECK(EventLoop.RunOnce(InfiniteWait));
			REQUIRE(Order.Num() == 3);
			CHECK(Order[0] == 1);
			CHECK(Order[1] == 2);
			CHECK(Order[2] == 3);
		}

		SECTION("Signals run in registration order")
		{
			TArray<int32> Order;
			FEventLoopSignal Second;
			EventLoop.RegisterSignal(Signal, [&Order]() { Order.Add(1); });
			EventLoop.RegisterSignal(Second, [&Order]() { Order.Add(2); });
			Second.Trigger();
			Signal.Trigger();

			CHECK(EventLoop.RunOnce(InfiniteWait));
			REQUIRE(Order.Num() == 2);
			CHECK(Order[0] == 1);
			CHECK(Order[1] == 2);

			EventLoop.UnregisterSignal(Second);
			CHECK(!Second.IsRegistered());
		}

		SECTION("A trigger from inside the callback runs in the next iteration")
		{
			EventLoop.RegisterSignal(Signal, [&Signal, &CallbackCount]()
			{
				++CallbackCount;
				if (CallbackCount == 1)
				{
					Signal.Trigger();
				}
			});
			Signal.Trigger();

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 2);
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 2);
		}

		SECTION("A callback that unregisters its own signal runs once; its completion runs inside the dispatch")
		{
			bool bUnregistered = false;
			bool bCompletionRanInline = false;
			EventLoop.RegisterSignal(Signal,
				[&EventLoop, &Signal, &CallbackCount, &bUnregistered, &bCompletionRanInline]()
			{
				++CallbackCount;
				EventLoop.UnregisterSignal(Signal, [&bUnregistered]() { bUnregistered = true; });
				bCompletionRanInline = bUnregistered;
			});
			Signal.Trigger();

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
			CHECK(bUnregistered);
			CHECK(bCompletionRanInline);
			CHECK(!Signal.IsRegistered());

			// The entry is gone: a trigger reaches no loop and the next iteration runs nothing.
			const int32 NotifiesBefore = FSignalTestIOManager::NotifyCount;
			Signal.Trigger();
			CHECK(FSignalTestIOManager::NotifyCount == NotifiesBefore);
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
		}

		SECTION("A signal registered and triggered from a callback runs in the same iteration, after it")
		{
			TArray<int32> Order;
			FEventLoopSignal Second;
			ON_SCOPE_EXIT
			{
				EventLoop.UnregisterSignal(Second);
			};
			EventLoop.RegisterSignal(Signal, [&EventLoop, &Second, &Order]()
			{
				Order.Add(1);
				EventLoop.RegisterSignal(Second, [&Order]() { Order.Add(2); });
				Second.Trigger();
			});
			Signal.Trigger();

			// The walk re-reads the array's count, so the entry appended behind the running callback is visited in
			// the same pass.
			CHECK(EventLoop.RunOnce(InfiniteWait));
			REQUIRE(Order.Num() == 2);
			CHECK(Order[0] == 1);
			CHECK(Order[1] == 2);

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(Order.Num() == 2);
		}

		SECTION("An unregistration completion may destroy the signal")
		{
			alignas(FEventLoopSignal) uint8 SignalStorage[sizeof(FEventLoopSignal)];
			FEventLoopSignal* Owned = new (SignalStorage) FEventLoopSignal();
			bool bDestroyed = false;
			EventLoop.RegisterSignal(*Owned, [&CallbackCount]() { ++CallbackCount; });
			Owned->Trigger();

			// Posted from another thread, so the removal and the completion run inside the drain, after the callback.
			FSignalTestTraits::CurrentThreadId = SignalTestOtherThreadId;
			EventLoop.UnregisterSignal(*Owned, [Owned, &bDestroyed]()
			{
				Owned->~FEventLoopSignal();
				bDestroyed = true;
			});
			FSignalTestTraits::CurrentThreadId = SignalTestLoopThreadId;

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
			CHECK(bDestroyed);

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
		}

		SECTION("Register from another thread is applied on the loop thread; a trigger meanwhile is kept")
		{
			FSignalTestTraits::CurrentThreadId = SignalTestOtherThreadId;
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			CHECK(!Signal.IsRegistered());
			CHECK(FSignalTestIOManager::NotifyCount == 1); // the registration task's wake
			Signal.Trigger();
			CHECK(FSignalTestIOManager::NotifyCount == 1);

			FSignalTestTraits::CurrentThreadId = SignalTestLoopThreadId;
			CHECK(EventLoop.RunOnce(InfiniteWait)); // the drain applies the registration and sees the trigger
			CHECK(Signal.IsRegistered());
			CHECK(CallbackCount == 0);
			CHECK(FSignalTestIOManager::NotifyCount == 2);

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
		}

		SECTION("Unregister on the loop thread takes effect at once and drops a pending trigger")
		{
			bool bUnregistered = false;
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			Signal.Trigger();
			EventLoop.UnregisterSignal(Signal, [&bUnregistered]() { bUnregistered = true; });
			CHECK(bUnregistered);
			CHECK(!Signal.IsRegistered());

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 0);

			const int32 NotifiesBefore = FSignalTestIOManager::NotifyCount;
			Signal.Trigger();
			CHECK(FSignalTestIOManager::NotifyCount == NotifiesBefore);
		}

		SECTION("Unregister from another thread is applied on the next iteration")
		{
			bool bUnregistered = false;
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });

			FSignalTestTraits::CurrentThreadId = SignalTestOtherThreadId;
			EventLoop.UnregisterSignal(Signal, [&bUnregistered]() { bUnregistered = true; });
			CHECK(!bUnregistered);
			CHECK(Signal.IsRegistered());
			Signal.Trigger();

			FSignalTestTraits::CurrentThreadId = SignalTestLoopThreadId;
			CHECK(EventLoop.RunOnce(InfiniteWait)); // the callback still runs; the drain then unregisters
			CHECK(CallbackCount == 1);
			CHECK(bUnregistered);
			CHECK(!Signal.IsRegistered());
		}

		SECTION("Unregister on the loop thread while a cross-thread registration is still queued")
		{
			FSignalTestTraits::CurrentThreadId = SignalTestOtherThreadId;
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			Signal.Trigger();

			// The loop thread does not list the signal yet, so the removal queues behind the registration and the
			// completion waits for the drain.
			FSignalTestTraits::CurrentThreadId = SignalTestLoopThreadId;
			int32 UnregisteredCount = 0;
			EventLoop.UnregisterSignal(Signal, [&UnregisteredCount]() { ++UnregisteredCount; });
			CHECK(UnregisteredCount == 0);

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(!Signal.IsRegistered());
			CHECK(UnregisteredCount == 1);
			CHECK(CallbackCount == 0);

			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 0);
			CHECK(UnregisteredCount == 1);
		}

		SECTION("A trigger on a signal that is not registered does nothing")
		{
			Signal.Trigger();
			CHECK(FSignalTestIOManager::NotifyCount == 0);
			CHECK(EventLoop.RunOnce(InfiniteWait));

			// Registration clears the earlier trigger.
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 0);
		}

		SECTION("A pending signal runs in the shutdown iteration before the backend shuts down; "
			"afterwards a trigger does nothing")
		{
			bool bBackendShutdownAtCallback = true;
			EventLoop.RegisterSignal(Signal, [&CallbackCount, &bBackendShutdownAtCallback]()
			{
				++CallbackCount;
				bBackendShutdownAtCallback = FSignalTestIOManager::bHasShutdown;
			});
			EventLoop.RequestShutdown();
			Signal.Trigger();

			CHECK(!EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
			CHECK(!bBackendShutdownAtCallback);
			CHECK(!Signal.IsRegistered());

			const int32 NotifiesBefore = FSignalTestIOManager::NotifyCount;
			Signal.Trigger();
			CHECK(FSignalTestIOManager::NotifyCount == NotifiesBefore);
		}

		SECTION("Unregister after shutdown completed runs the completion on the caller")
		{
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			EventLoop.RequestShutdown();
			CHECK(!EventLoop.RunOnce(InfiniteWait));

			bool bUnregisteredOnLoopThread = false;
			EventLoop.UnregisterSignal(Signal, [&bUnregisteredOnLoopThread]() { bUnregisteredOnLoopThread = true; });
			CHECK(bUnregisteredOnLoopThread);

			FSignalTestTraits::CurrentThreadId = SignalTestOtherThreadId;
			bool bUnregisteredOnOtherThread = false;
			EventLoop.UnregisterSignal(Signal, [&bUnregisteredOnOtherThread]() { bUnregisteredOnOtherThread = true; });
			CHECK(bUnregisteredOnOtherThread);
		}

		SECTION("Register on the loop thread after shutdown completed is refused")
		{
			EventLoop.RequestShutdown();
			CHECK(!EventLoop.RunOnce(InfiniteWait));

			// The signal stays detached, so its trigger reaches no loop and adds no Notify.
			const int32 NotifiesBefore = FSignalTestIOManager::NotifyCount;
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			CHECK(!Signal.IsRegistered());
			Signal.Trigger();
			CHECK(FSignalTestIOManager::NotifyCount == NotifiesBefore);
			CHECK(!EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 0);
		}

		SECTION("Register from another thread after shutdown completed is refused and releases its callback")
		{
			EventLoop.RequestShutdown();
			CHECK(!EventLoop.RunOnce(InfiniteWait));

			// Nothing reaches the stopped loop, so the callback and its capture are gone when the call returns.
			FSignalTestCountedCapture::NumAlive = 0;
			const int32 NotifiesBefore = FSignalTestIOManager::NotifyCount;
			FSignalTestTraits::CurrentThreadId = SignalTestOtherThreadId;
			EventLoop.RegisterSignal(Signal, [Capture = FSignalTestCountedCapture(), &CallbackCount]()
			{
				CallbackCount += Capture.Value;
			});
			CHECK(FSignalTestCountedCapture::NumAlive == 0);
			CHECK(!Signal.IsRegistered());
			CHECK(FSignalTestIOManager::NotifyCount == NotifiesBefore);

			FSignalTestTraits::CurrentThreadId = SignalTestLoopThreadId;
			CHECK(!EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 0);
		}

		SECTION("Destroying the loop detaches a registered signal")
		{
			{
				FSignalTestLoop ScopedLoop;
				REQUIRE(ScopedLoop.Init());
				ScopedLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
				CHECK(Signal.IsRegistered());
			}
			CHECK(!Signal.IsRegistered());
		}

		SECTION("A null callback and a second registration trip an ensure and are refused")
		{
			CHECK_ENSURE(EventLoop.RegisterSignal(Signal, FSignalCallback()));
			CHECK(!Signal.IsRegistered());

			// Registered on the loop thread, then again: the second call is refused before it can touch the signal,
			// so the pending trigger below survives it.
			EventLoop.RegisterSignal(Signal, [&CallbackCount]() { ++CallbackCount; });
			Signal.Trigger();
			CHECK_ENSURE(EventLoop.RegisterSignal(Signal, []() {}));
			CHECK(Signal.IsRegistered());
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);

			// Two registrations in flight from another thread: the loop thread applies the first and refuses the
			// second.
			FEventLoopSignal InFlight;
			int32 InFlightCallbacks = 0;
			FSignalTestTraits::CurrentThreadId = SignalTestOtherThreadId;
			EventLoop.RegisterSignal(InFlight, [&InFlightCallbacks]() { ++InFlightCallbacks; });
			EventLoop.RegisterSignal(InFlight, [&InFlightCallbacks]() { InFlightCallbacks += 100; });
			FSignalTestTraits::CurrentThreadId = SignalTestLoopThreadId;
			CHECK_ENSURE(EventLoop.RunOnce(InfiniteWait));
			CHECK(InFlight.IsRegistered());
			InFlight.Trigger();
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(InFlightCallbacks == 1);
			EventLoop.UnregisterSignal(InFlight);
		}

		SECTION("Destroying a signal that is still registered trips an ensure")
		{
			alignas(FEventLoopSignal) uint8 SignalStorage[sizeof(FEventLoopSignal)];
			FEventLoopSignal* Registered = new (SignalStorage) FEventLoopSignal();
			EventLoop.RegisterSignal(*Registered, []() {});
			CHECK_ENSURE(Registered->~FEventLoopSignal());

			// A fresh object in the same storage keeps the loop's detach well-defined: the loop still lists this
			// address.
			Registered = new (SignalStorage) FEventLoopSignal();
			EventLoop.UnregisterSignal(*Registered);
			CHECK(!Registered->IsRegistered());

			// The entry is gone: the same address registers again and its callback runs.
			EventLoop.RegisterSignal(*Registered, [&CallbackCount]() { ++CallbackCount; });
			Registered->Trigger();
			CHECK(EventLoop.RunOnce(InfiniteWait));
			CHECK(CallbackCount == 1);
			EventLoop.UnregisterSignal(*Registered);
			Registered->~FEventLoopSignal();
		}

		SECTION("A loop without signal support refuses with an ensure")
		{
			FMockEventLoop MockLoop;
			FEventLoopSignal Unsupported;
			CHECK_ENSURE(MockLoop.RegisterSignal(Unsupported, []() {}));
			CHECK(!Unsupported.IsRegistered());

			bool bUnregistered = false;
			CHECK_ENSURE(MockLoop.UnregisterSignal(Unsupported, [&bUnregistered]() { bUnregistered = true; }));
			CHECK(bUnregistered);
		}

		CHECK(!FSignalTestTraits::bCheckIsEventLoopThreadTriggered);
	}
} // UE::EventLoop
