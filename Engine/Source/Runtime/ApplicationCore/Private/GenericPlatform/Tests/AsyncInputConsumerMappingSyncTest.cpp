// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/AsyncInputConsumer.h"
#include "GenericPlatform/GenericPlatformInputEvent.h"

#include "Async/Async.h"
#include "Containers/Array.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

// Unit coverage for FAsyncInputConsumer's device-mapping synchronization: NotifyDeviceMappingChanged
// always delivers in-band and takes effect at its timestamp-sorted stream position,
// ResolveEventPlatformUser reflects the drain-position view, recency is judged by ConsumerSequence
// rather than stream position, and the view interacts correctly with analog coalescing and
// DiscardQueuedEvents. This is the mechanism that keeps a queued input event bound to the user its
// device belonged to WHEN IT WAS SENT (input-thread disconnect).
//
// Every event here is stamped with FPlatformTime::Cycles64(), the clock NotifyDeviceMappingChanged
// stamps its records with, because the drain stable-sorts its snapshot by EventTimestamp. A fixed
// stamp would sort every record after every event and make the tests meaningless.

namespace UE::AsyncInputConsumerMappingSyncTest::Private
{
	const FName TestButton(TEXT("Gamepad_FaceButton_Bottom"));
	const FName TestAxis(TEXT("Gamepad_RightX"));

	// Suite-prefixed (not MakeDevice like the sibling AsyncInputConsumerTest) because the file-scope
	// using-directives make same-signature helpers ambiguous when these files share a unity blob.
	FInputDeviceId MakeMappingSyncDevice(int32 Id)
	{
		return FInputDeviceId::CreateFromInternalId(Id);
	}

	FPlatformUserId MakeMappingSyncUser(int32 Id)
	{
		return FPlatformUserId::CreateFromInternalId(Id);
	}

	// Records the user each dispatched event RESOLVES to via ResolveEventPlatformUser, so tests can
	// assert on drain-position user routing.
	class FUserRecordingConsumer final : public FAsyncInputConsumer
	{
	public:
		explicit FUserRecordingConsumer(bool bInCoalesceAnalog = false)
		{
			bCoalesceAnalogAxisInput = bInCoalesceAnalog;
		}

		struct FResolvedEvent
		{
			FName           KeyName;
			FPlatformUserId ResolvedUser;
			float           AnalogValue = 0.0f;
			bool            bIsAnalog   = false;
		};

		TArray<FResolvedEvent> Dispatched;

		// Invoked from OnControllerButton after recording, on the drain thread mid-dispatch. Lets a
		// test reassign the device from "game code" exactly the way a press-to-join screen would.
		TFunction<void(const FInputEventControllerButton&)> OnButtonDispatched;

		virtual void OnControllerButton(uint64 /*EventTimestamp*/, const FInputEventControllerButton& Event) override
		{
			Dispatched.Add(FResolvedEvent{ Event.KeyName, ResolveEventPlatformUser(Event.InputDevice, Event.PlatformUser), 0.0f, false });
			if (OnButtonDispatched)
			{
				OnButtonDispatched(Event);
			}
		}

		virtual void OnControllerAnalog(uint64 /*EventTimestamp*/, const FInputEventControllerAnalog& Event) override
		{
			Dispatched.Add(FResolvedEvent{ Event.KeyName, ResolveEventPlatformUser(Event.InputDevice, Event.PlatformUser), Event.AnalogValue, true });
		}
	};

	void EnqueueButton(FAsyncInputConsumer& Consumer, FInputDeviceId Device, FPlatformUserId SendTimeUser, bool bPressed)
	{
		FGenericPlatformInputEvent Event;
		Event.EventTimestamp = FPlatformTime::Cycles64();
		Event.Payload.Emplace<FInputEventControllerButton>(FInputEventControllerButton{ TestButton, SendTimeUser, Device, /*bRepeat*/ false, bPressed });
		Consumer.EnqueueEvent(MoveTemp(Event));
	}

	void EnqueueAnalog(FAsyncInputConsumer& Consumer, FInputDeviceId Device, FPlatformUserId SendTimeUser, float Value)
	{
		FGenericPlatformInputEvent Event;
		Event.EventTimestamp = FPlatformTime::Cycles64();
		Event.Payload.Emplace<FInputEventControllerAnalog>(FInputEventControllerAnalog{ TestAxis, SendTimeUser, Device, Value });
		Consumer.EnqueueEvent(MoveTemp(Event));
	}

	// Enqueue a mapping record with an explicit stamp and sequence, bypassing NotifyDeviceMappingChanged.
	// Only for reproducing a producer that took its sequence number, was preempted, and stamped and
	// enqueued its record after a racing producer's newer one.
	void EnqueueMappingRecord(FAsyncInputConsumer& Consumer, FInputDeviceId Device, FPlatformUserId NewUser, FPlatformUserId OldUser, uint64 ConsumerSequence, uint64 Timestamp)
	{
		FGenericPlatformInputEvent Event;
		Event.EventTimestamp = Timestamp;
		Event.Payload.Emplace<FInputEventDeviceMappingChange>(FInputEventDeviceMappingChange{ Device, NewUser, OldUser, EInputDeviceConnectionState::Connected, ConsumerSequence });
		Consumer.EnqueueEvent(MoveTemp(Event));
	}
}

using namespace UE::AsyncInputConsumerMappingSyncTest::Private;

// A device with no recorded mapping change resolves to the event's own send-time user - the drain
// view only overrides devices it has actually seen a change for.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncInputConsumerMappingSyncFallbackTest,
	"System.Runtime.ApplicationCore.AsyncInputConsumer.MappingSyncUnknownDeviceFallsBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAsyncInputConsumerMappingSyncFallbackTest::RunTest(const FString& /*Parameters*/)
{
	FUserRecordingConsumer Consumer;
	const FInputDeviceId DeviceA = MakeMappingSyncDevice(1);
	const FInputDeviceId DeviceB = MakeMappingSyncDevice(2);

	// A change for DeviceA must not affect DeviceB's resolution.
	Consumer.NotifyDeviceMappingChanged(DeviceA, MakeMappingSyncUser(5), MakeMappingSyncUser(0), EInputDeviceConnectionState::Connected);
	EnqueueButton(Consumer, DeviceB, MakeMappingSyncUser(1), /*bPressed*/ true);

	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("One event dispatched"), Consumer.Dispatched.Num(), 1);
	if (Consumer.Dispatched.Num() == 1)
	{
		TestEqual(TEXT("Unchanged device keeps its send-time user"), Consumer.Dispatched[0].ResolvedUser, MakeMappingSyncUser(1));
	}
	return true;
}

// The input-thread disconnect scenario: the producer sends final events
// for a pad, THEN unmaps it, but the drain happens after both. Events stamped before the in-band
// mapping record must resolve to the user who held the pad when they were sent; events stamped after
// it resolve to the new (unpaired) owner regardless of what their payload claims.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncInputConsumerMappingSyncInBandOrderingTest,
	"System.Runtime.ApplicationCore.AsyncInputConsumer.MappingSyncInBandOrdering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAsyncInputConsumerMappingSyncInBandOrderingTest::RunTest(const FString& /*Parameters*/)
{
	FUserRecordingConsumer Consumer;
	const FInputDeviceId Device = MakeMappingSyncDevice(1);
	const FPlatformUserId OriginalUser = MakeMappingSyncUser(0);

	// Producer's final event pass for the disconnecting pad...
	EnqueueButton(Consumer, Device, OriginalUser, /*bPressed*/ true);
	EnqueueButton(Consumer, Device, OriginalUser, /*bPressed*/ false);
	// ...then its unmap, stamped after the two events above.
	Consumer.NotifyDeviceMappingChanged(Device, PLATFORMUSERID_NONE, OriginalUser, EInputDeviceConnectionState::Disconnected);
	// A straggler sent after the unmap (its producer would stamp whatever user it last knew).
	EnqueueButton(Consumer, Device, OriginalUser, /*bPressed*/ true);

	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("Three events dispatched"), Consumer.Dispatched.Num(), 3);
	if (Consumer.Dispatched.Num() == 3)
	{
		TestEqual(TEXT("Press before the unmap resolves to the original user"), Consumer.Dispatched[0].ResolvedUser, OriginalUser);
		TestEqual(TEXT("Release before the unmap resolves to the original user"), Consumer.Dispatched[1].ResolvedUser, OriginalUser);
		TestEqual(TEXT("Event after the unmap resolves to the unpaired user"), Consumer.Dispatched[2].ResolvedUser, PLATFORMUSERID_NONE);
	}
	return true;
}

// Ordering-inversion regression: two producers race to report changes for the same device. The one
// that took the OLDER ConsumerSequence is preempted and stamps/enqueues its record after the newer
// one, so the stale record sorts LATER in the stream - within the same drain, or in a later drain.
// Either way it must not regress the mapping the newer record established (recency is judged by
// sequence, not stream position).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncInputConsumerMappingSyncStaleRecordTest,
	"System.Runtime.ApplicationCore.AsyncInputConsumer.MappingSyncStaleRecordDoesNotRegress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAsyncInputConsumerMappingSyncStaleRecordTest::RunTest(const FString& /*Parameters*/)
{
	const FInputDeviceId Device = MakeMappingSyncDevice(1);
	const FPlatformUserId StaleUser = MakeMappingSyncUser(1);
	const FPlatformUserId NewerUser = MakeMappingSyncUser(2);

	// Explicit stamps 1 and 2 sort ahead of every Cycles64()-stamped event below.
	{
		FUserRecordingConsumer Consumer;

		// Same drain: the newer record (sequence 2) sorts first, the stale one (sequence 1) after it.
		EnqueueMappingRecord(Consumer, Device, NewerUser, MakeMappingSyncUser(0), /*ConsumerSequence*/ 2, /*Timestamp*/ 1);
		EnqueueMappingRecord(Consumer, Device, StaleUser, MakeMappingSyncUser(0), /*ConsumerSequence*/ 1, /*Timestamp*/ 2);
		EnqueueButton(Consumer, Device, MakeMappingSyncUser(0), /*bPressed*/ true);
		Consumer.ProcessQueuedEvents();

		TestEqual(TEXT("Same drain: one event dispatched"), Consumer.Dispatched.Num(), 1);
		if (Consumer.Dispatched.Num() == 1)
		{
			TestEqual(TEXT("Same drain: event resolves to the newer record's user, not the stale record's"), Consumer.Dispatched[0].ResolvedUser, NewerUser);
		}
	}

	{
		FUserRecordingConsumer Consumer;

		// Later drain: the newer record is applied first; the stale one only arrives in the next drain.
		EnqueueMappingRecord(Consumer, Device, NewerUser, MakeMappingSyncUser(0), /*ConsumerSequence*/ 2, /*Timestamp*/ 1);
		Consumer.ProcessQueuedEvents();
		EnqueueMappingRecord(Consumer, Device, StaleUser, MakeMappingSyncUser(0), /*ConsumerSequence*/ 1, /*Timestamp*/ 2);
		EnqueueButton(Consumer, Device, MakeMappingSyncUser(0), /*bPressed*/ true);
		Consumer.ProcessQueuedEvents();

		TestEqual(TEXT("Later drain: one event dispatched"), Consumer.Dispatched.Num(), 1);
		if (Consumer.Dispatched.Num() == 1)
		{
			TestEqual(TEXT("Later drain: event resolves to the newer record's user, not the stale record's"), Consumer.Dispatched[0].ResolvedUser, NewerUser);
		}
	}
	return true;
}

// The "press A to join" flow: DISPATCHED game code reassigns the pad mid-drain. The change is still
// in-band: it is enqueued behind the snapshot being dispatched, so the rest of that snapshot (sent
// before the reassignment) keeps resolving to the old user, and events sent after it resolve to the
// new one on the next drain.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncInputConsumerMappingSyncMidDrainTest,
	"System.Runtime.ApplicationCore.AsyncInputConsumer.MappingSyncMidDrainReassign",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAsyncInputConsumerMappingSyncMidDrainTest::RunTest(const FString& /*Parameters*/)
{
	FUserRecordingConsumer Consumer;
	const FInputDeviceId Device = MakeMappingSyncDevice(1);
	const FPlatformUserId OldUser = MakeMappingSyncUser(0);
	const FPlatformUserId NewUser = MakeMappingSyncUser(3);

	EnqueueButton(Consumer, Device, OldUser, /*bPressed*/ true);   // the "A" press
	EnqueueButton(Consumer, Device, OldUser, /*bPressed*/ false);
	EnqueueAnalog(Consumer, Device, OldUser, 0.5f);

	bool bReassigned = false;
	Consumer.OnButtonDispatched = [&Consumer, &bReassigned, Device, OldUser, NewUser](const FInputEventControllerButton& Event)
	{
		if (Event.bPressed && !bReassigned)
		{
			bReassigned = true;
			// Handler code assigning the pad to the newly created player, on the drain thread.
			Consumer.NotifyDeviceMappingChanged(Device, NewUser, OldUser, EInputDeviceConnectionState::Connected);
		}
	};

	Consumer.ProcessQueuedEvents();

	TestTrue(TEXT("The press triggered the reassignment"), bReassigned);
	TestEqual(TEXT("Three events dispatched in the first drain"), Consumer.Dispatched.Num(), 3);
	if (Consumer.Dispatched.Num() == 3)
	{
		TestEqual(TEXT("The triggering press resolves to the old user"), Consumer.Dispatched[0].ResolvedUser, OldUser);
		TestEqual(TEXT("The release sent before the reassignment resolves to the old user"), Consumer.Dispatched[1].ResolvedUser, OldUser);
		TestEqual(TEXT("The analog sent before the reassignment resolves to the old user"), Consumer.Dispatched[2].ResolvedUser, OldUser);
	}

	// An event the producer sends after the reassignment (still stamped with the user it last knew).
	Consumer.Dispatched.Reset();
	EnqueueButton(Consumer, Device, OldUser, /*bPressed*/ true);
	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("One event dispatched in the second drain"), Consumer.Dispatched.Num(), 1);
	if (Consumer.Dispatched.Num() == 1)
	{
		TestEqual(TEXT("An event sent after the reassignment resolves to the new user"), Consumer.Dispatched[0].ResolvedUser, NewUser);
	}
	return true;
}

// With analog coalescing on, an in-band mapping record still applies at its stream position: the
// surviving (latest) analog sample rides at the LAST sample's slot, which is after the record, so
// it resolves to the new user - while a button queued before the record keeps the old one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncInputConsumerMappingSyncCoalesceTest,
	"System.Runtime.ApplicationCore.AsyncInputConsumer.MappingSyncCoalescedDrain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAsyncInputConsumerMappingSyncCoalesceTest::RunTest(const FString& /*Parameters*/)
{
	FUserRecordingConsumer Consumer(/*bInCoalesceAnalog*/ true);
	const FInputDeviceId Device = MakeMappingSyncDevice(1);

	EnqueueButton(Consumer, Device, MakeMappingSyncUser(0), /*bPressed*/ true);
	EnqueueAnalog(Consumer, Device, MakeMappingSyncUser(0), 0.2f);
	Consumer.NotifyDeviceMappingChanged(Device, MakeMappingSyncUser(4), MakeMappingSyncUser(0), EInputDeviceConnectionState::Connected);
	EnqueueAnalog(Consumer, Device, MakeMappingSyncUser(0), 0.9f);

	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("Button plus one coalesced analog dispatched"), Consumer.Dispatched.Num(), 2);
	if (Consumer.Dispatched.Num() == 2)
	{
		TestEqual(TEXT("Button before the record keeps the old user"), Consumer.Dispatched[0].ResolvedUser, MakeMappingSyncUser(0));
		TestTrue(TEXT("Second dispatch is the analog"), Consumer.Dispatched[1].bIsAnalog);
		TestEqual(TEXT("Surviving analog is the latest sample"), Consumer.Dispatched[1].AnalogValue, 0.9f);
		TestEqual(TEXT("Surviving analog resolves to the new user"), Consumer.Dispatched[1].ResolvedUser, MakeMappingSyncUser(4));
	}
	return true;
}

// DiscardQueuedEvents drops input but must still apply mapping records: the device-to-user view has
// to stay correct for everything enqueued after the discard.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncInputConsumerMappingSyncDiscardTest,
	"System.Runtime.ApplicationCore.AsyncInputConsumer.MappingSyncSurvivesDiscard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAsyncInputConsumerMappingSyncDiscardTest::RunTest(const FString& /*Parameters*/)
{
	FUserRecordingConsumer Consumer;
	const FInputDeviceId Device = MakeMappingSyncDevice(1);

	EnqueueButton(Consumer, Device, MakeMappingSyncUser(0), /*bPressed*/ true);
	Consumer.NotifyDeviceMappingChanged(Device, MakeMappingSyncUser(5), MakeMappingSyncUser(0), EInputDeviceConnectionState::Connected);

	Consumer.DiscardQueuedEvents();
	TestEqual(TEXT("Discard dispatched nothing"), Consumer.Dispatched.Num(), 0);

	EnqueueButton(Consumer, Device, MakeMappingSyncUser(0), /*bPressed*/ false);
	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("One event dispatched after the discard"), Consumer.Dispatched.Num(), 1);
	if (Consumer.Dispatched.Num() == 1)
	{
		TestEqual(TEXT("Event resolves per the record applied during the discard"), Consumer.Dispatched[0].ResolvedUser, MakeMappingSyncUser(5));
	}
	return true;
}

// Cross-thread determinism: a single producer thread sends a batch of events, the unmap, then another
// batch, while this thread drains concurrently. Per-producer FIFO plus monotonic per-producer stamps
// guarantee exactly the first batch resolves to the original user and everything after the unmap to
// NONE, however the batches split across drains.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncInputConsumerMappingSyncCrossThreadTest,
	"System.Runtime.ApplicationCore.AsyncInputConsumer.MappingSyncCrossThreadProducer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAsyncInputConsumerMappingSyncCrossThreadTest::RunTest(const FString& /*Parameters*/)
{
	FUserRecordingConsumer Consumer;
	const FInputDeviceId Device = MakeMappingSyncDevice(1);
	const FPlatformUserId OriginalUser = MakeMappingSyncUser(0);
	constexpr int32 BatchSize = 100;
	constexpr double TimeoutSeconds = 30.0;

	// Claim this thread as the drain thread before the producer starts.
	Consumer.ProcessQueuedEvents();

	TFuture<void> Producer = Async(EAsyncExecution::Thread, [&Consumer, Device, OriginalUser]()
	{
		for (int32 Index = 0; Index < BatchSize; ++Index)
		{
			EnqueueButton(Consumer, Device, OriginalUser, /*bPressed*/ true);
		}
		Consumer.NotifyDeviceMappingChanged(Device, PLATFORMUSERID_NONE, OriginalUser, EInputDeviceConnectionState::Disconnected);
		for (int32 Index = 0; Index < BatchSize; ++Index)
		{
			EnqueueButton(Consumer, Device, OriginalUser, /*bPressed*/ false);
		}
	});

	// Drain concurrently with the producer until everything has arrived. Bounded so a lost event
	// fails the test instead of hanging the runner.
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	while (Consumer.Dispatched.Num() < BatchSize * 2 && FPlatformTime::Seconds() < Deadline)
	{
		Consumer.ProcessQueuedEvents();
	}
	Producer.Wait();
	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("Every event dispatched exactly once"), Consumer.Dispatched.Num(), BatchSize * 2);
	if (Consumer.Dispatched.Num() == BatchSize * 2)
	{
		for (int32 Index = 0; Index < BatchSize; ++Index)
		{
			if (Consumer.Dispatched[Index].ResolvedUser != OriginalUser)
			{
				AddError(FString::Printf(TEXT("Event %d (sent before the unmap) resolved to user %d instead of the original user"), Index, Consumer.Dispatched[Index].ResolvedUser.GetInternalId()));
				break;
			}
		}
		for (int32 Index = BatchSize; Index < BatchSize * 2; ++Index)
		{
			if (Consumer.Dispatched[Index].ResolvedUser != PLATFORMUSERID_NONE)
			{
				AddError(FString::Printf(TEXT("Event %d (sent after the unmap) resolved to user %d instead of NONE"), Index, Consumer.Dispatched[Index].ResolvedUser.GetInternalId()));
				break;
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
