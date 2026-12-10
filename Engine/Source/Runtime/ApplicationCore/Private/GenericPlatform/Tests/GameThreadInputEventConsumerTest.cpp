// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/GameThreadInputEventConsumer.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputEvent.h"

#include "Containers/Array.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

// Coverage for FGameThreadInputEventConsumer::HandleInputEvent - the actual production dispatch
// path a real gamepad disconnect flows through. Unlike FAsyncInputConsumer's own
// ResolveEventPlatformUser/DeviceUserAtDrain machinery (covered in AsyncInputConsumerTest.cpp),
// this consumer forwards each payload's carried PlatformUser straight to the inner message handler
// and never re-resolves it against the live device mapping, so a disconnecting device's final
// zero/release events (produced and stamped before the remap) stay addressed to the user they were
// produced for regardless of when the remap notification drains relative to them.

namespace UE::GameThreadInputEventConsumerTest::Private
{
	// Records what FGameThreadInputEventConsumer forwarded to the inner (Slate) handler.
	class FRecordingMessageHandler final : public FGenericApplicationMessageHandler
	{
	public:
		struct FRecordedAnalog
		{
			FGamepadKeyNames::Type KeyName;
			FPlatformUserId        PlatformUserId;
			FInputDeviceId         InputDeviceId;
			float                  AnalogValue = 0.0f;
		};

		TArray<FRecordedAnalog> Analogs;

		virtual bool OnControllerAnalog(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, float AnalogValue) override
		{
			Analogs.Add({ KeyName, PlatformUserId, InputDeviceId, AnalogValue });
			return true;
		}
	};

	void EnqueueAnalog(FAsyncInputConsumer& Consumer, FName KeyName, FPlatformUserId SendTimeUser, FInputDeviceId Device, float Value, uint64 Timestamp)
	{
		FGenericPlatformInputEvent Event;
		Event.EventTimestamp = Timestamp;
		Event.Payload.Emplace<FInputEventControllerAnalog>(FInputEventControllerAnalog{ KeyName, SendTimeUser, Device, Value });
		Consumer.EnqueueEvent(MoveTemp(Event));
	}
}

using namespace UE::GameThreadInputEventConsumerTest::Private;

// Regression guard for the stuck-input-on-disconnect bug at the layer a real disconnect actually
// flows through. A device's final zero event is produced and stamped for the OLD (still-paired)
// user; the remap to the unpaired user is reported after it, exactly as FSonyControllers,
// XInputInterface, and FGameInputWindowsInputDevice contract to do. Dispatch must deliver that zero
// event to the OLD user - and, since production no longer consults the live device mapping at all
// for this consumer, must do so regardless of the remap's position in the drained batch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameThreadInputEventConsumerDisconnectZeroEventTest,
	"System.Runtime.ApplicationCore.GameThreadInputEventConsumer.DisconnectZeroEventRetainsSendTimeUser",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FGameThreadInputEventConsumerDisconnectZeroEventTest::RunTest(const FString& /*Parameters*/)
{
	const TSharedRef<FRecordingMessageHandler> Handler = MakeShared<FRecordingMessageHandler>();
	FGameThreadInputEventConsumer Consumer(Handler);

	const FInputDeviceId Device = FInputDeviceId::CreateFromInternalId(1);
	const FPlatformUserId UserA = FPlatformUserId::CreateFromInternalId(0);
	const FName Axis(TEXT("Gamepad_LeftTriggerAxis"));

	// The final zero event, stamped for UserA at send time, then the remap to the unpaired user -
	// enqueued in that order, as the device implementations promise.
	EnqueueAnalog(Consumer, Axis, UserA, Device, 0.0f, /*Timestamp*/ 1);
	Consumer.NotifyDeviceMappingChanged(Device, PLATFORMUSERID_NONE, UserA, EInputDeviceConnectionState::Disconnected);

	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("The zero event dispatches"), Handler->Analogs.Num(), 1);
	if (Handler->Analogs.Num() == 1)
	{
		TestTrue(TEXT("Dispatch carries the send-time user, not the post-remap mapping"), Handler->Analogs[0].PlatformUserId == UserA);
	}

	// A sample produced and stamped after the remap carries the new user - the mapping-change event
	// itself has no bearing on dispatch either way; the consumer never inspects the device mapping.
	Handler->Analogs.Reset();
	EnqueueAnalog(Consumer, Axis, PLATFORMUSERID_NONE, Device, 0.5f, /*Timestamp*/ 2);
	Consumer.ProcessQueuedEvents();

	TestEqual(TEXT("The post-remap sample dispatches"), Handler->Analogs.Num(), 1);
	if (Handler->Analogs.Num() == 1)
	{
		TestTrue(TEXT("Post-remap dispatch carries the user it was produced for"), Handler->Analogs[0].PlatformUserId == PLATFORMUSERID_NONE);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
