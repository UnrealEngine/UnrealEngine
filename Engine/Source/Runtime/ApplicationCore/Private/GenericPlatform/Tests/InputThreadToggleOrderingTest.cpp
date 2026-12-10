// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputEvent.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "IInputDevice.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS

// These tests examine the order in which input gets to the message handler when input.UseInputThread changes at runtime.
// While the input thread runs, the devices report through the input proxy into the queues. Without the proxy, the
// devices dispatch directly. Input that is still in the queues is older than the direct input, so the handler must get
// it first. A device sends edges only: a queued press that arrives after the newer direct release keeps the button held.
//
// The tests own their application, so they are program-context only. FTestApplication::RunFrame does the same sequence
// as FSlateApplication::PollGameDeviceState.

namespace UE::InputThreadToggleOrderingTest::Private
{
	static const FInputDeviceId TestInputDevice = FInputDeviceId::CreateFromInternalId(0x7E58);
	static constexpr int32 TestKeyCode = 'T';

	enum class ETestInput : uint8
	{
		ButtonPressed,
		ButtonReleased,
		KeyDown,
		KeyUp,
	};

	// Stands in for Slate: records the test device's input in arrival order and tracks the held state it implies.
	class FToggleRecordingMessageHandler final : public FGenericApplicationMessageHandler
	{
	public:
		TArray<ETestInput> Received;
		bool bButtonHeld = false;
		bool bKeyHeld = false;

		virtual bool OnControllerButtonPressed(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat) override
		{
			if (KeyName == FGamepadKeyNames::FaceButtonBottom && InputDeviceId == TestInputDevice)
			{
				Received.Add(ETestInput::ButtonPressed);
				bButtonHeld = true;
			}
			return true;
		}

		virtual bool OnControllerButtonReleased(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat) override
		{
			if (KeyName == FGamepadKeyNames::FaceButtonBottom && InputDeviceId == TestInputDevice)
			{
				Received.Add(ETestInput::ButtonReleased);
				bButtonHeld = false;
			}
			return true;
		}

		virtual bool OnKeyDown(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat) override
		{
			if (KeyCode == TestKeyCode)
			{
				Received.Add(ETestInput::KeyDown);
				bKeyHeld = true;
			}
			return true;
		}

		virtual bool OnKeyUp(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat) override
		{
			if (KeyCode == TestKeyCode)
			{
				Received.Add(ETestInput::KeyUp);
				bKeyHeld = false;
			}
			return true;
		}
	};

	// A device that, like real ones, sends only edges: each poll compares the physical state with the state it last
	// sent and reports the difference through whatever message handler it is bound to (the proxy while the input
	// thread runs). The button goes out on the Game channel, the key on the Platform channel.
	class FEdgeOnlyInputDevice final : public IInputDevice
	{
	public:
		bool bButtonDown = false;
		bool bKeyDown = false;

		virtual void Tick(float DeltaTime) override
		{
		}

		virtual void SendControllerEvents() override
		{
			if (bButtonDown != bButtonSent)
			{
				bButtonSent = bButtonDown;
				if (bButtonDown)
				{
					MessageHandler->OnControllerButtonPressed(FGamepadKeyNames::FaceButtonBottom, PLATFORMUSERID_NONE, TestInputDevice, false);
				}
				else
				{
					MessageHandler->OnControllerButtonReleased(FGamepadKeyNames::FaceButtonBottom, PLATFORMUSERID_NONE, TestInputDevice, false);
				}
			}
		}

		virtual void SendPlatformInputEvents() override
		{
			if (bKeyDown != bKeySent)
			{
				bKeySent = bKeyDown;
				if (bKeyDown)
				{
					MessageHandler->OnKeyDown(TestKeyCode, 0, false);
				}
				else
				{
					MessageHandler->OnKeyUp(TestKeyCode, 0, false);
				}
			}
		}

		virtual void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) override
		{
			MessageHandler = InMessageHandler;
		}

		virtual bool Exec(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override
		{
			return false;
		}

		virtual void SetChannelValue(int32 ControllerId, FForceFeedbackChannelType ChannelType, float Value) override
		{
		}

		virtual void SetChannelValues(int32 ControllerId, const FForceFeedbackValues& Values) override
		{
		}

		virtual bool SupportsForceFeedback(int32 ControllerId) override
		{
			return false;
		}

	private:
		TSharedPtr<FGenericApplicationMessageHandler> MessageHandler;
		bool bButtonSent = false;
		bool bKeySent = false;
	};

	static constexpr float FrameDelta = 1.0f / 60.0f;

	// A platform application owning the one test device. Like the platform applications, it rebinds its device when its
	// message handler changes, and its poll reports each device phase on its channel as FGenericPlatformInputPump does.
	class FTestApplication final : public GenericApplication
	{
	public:
		const TSharedRef<FEdgeOnlyInputDevice> Device = MakeShared<FEdgeOnlyInputDevice>();

		FTestApplication()
			: GenericApplication(nullptr)
		{
			Device->SetMessageHandler(MessageHandler);
		}

		virtual void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) override
		{
			GenericApplication::SetMessageHandler(InMessageHandler);
			Device->SetMessageHandler(InMessageHandler);
		}

		virtual void PollGameDeviceState(const float TimeDelta) override
		{
			PollDevice();
		}

		// One device poll. While the proxy is installed this is what the input thread's poll does: it queues the edges.
		void PollDevice()
		{
			{
				FGenericPlatformInputPump::FScopedInputChannel PlatformChannel(EInputEventChannel::Platform);
				Device->SendPlatformInputEvents();
			}
			{
				FGenericPlatformInputPump::FScopedInputChannel GameChannel(EInputEventChannel::Game);
				Device->SendControllerEvents();
			}
		}

		// The input part of FSlateApplication::PollGameDeviceState. bAllowGameInput is false while gamepad input is suppressed.
		void RunFrame(const bool bAllowGameInput)
		{
			if (bAllowGameInput)
			{
				PollGameDeviceState(FrameDelta);
			}

			ProcessPlatformInputEvents();

			if (bAllowGameInput)
			{
				ProcessGameInputEvents();
			}
			else
			{
				DiscardGameInputEvents();
			}
		}

		// A message pump: it reports the keyboard state before the device poll of the frame.
		virtual void PumpMessages(const float TimeDelta) override
		{
			FGenericPlatformInputPump::FScopedInputChannel PlatformChannel(EInputEventChannel::Platform);
			Device->SendPlatformInputEvents();
		}
	};

	// Builds the application with the real (recording) handler and the input pipeline registered, input thread off.
	static TSharedRef<FTestApplication> MakeTestApplication(const TSharedRef<FToggleRecordingMessageHandler>& Handler)
	{
		const TSharedRef<FTestApplication> App = MakeShared<FTestApplication>();
		App->SetMessageHandler(Handler);
		App->InitializeInputProcessing();
		return App;
	}
}

using namespace UE::InputThreadToggleOrderingTest::Private;

// The input thread stops while a press is in the queues. The release comes before the next frame. The queued press
// must get to the handler first. After that frame, the device dispatches directly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadToggleOffQueuedPressThenPolledReleaseTest,
	"System.Runtime.ApplicationCore.InputThreadToggle.OffWithQueuedPressThenPolledRelease",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadToggleOffQueuedPressThenPolledReleaseTest::RunTest(const FString& /*Parameters*/)
{
	const TSharedRef<FToggleRecordingMessageHandler> Handler = MakeShared<FToggleRecordingMessageHandler>();
	const TSharedRef<FTestApplication> App = MakeTestApplication(Handler);

	App->SetInputProxyEnabled(true);
	App->RunFrame(/*bAllowGameInput*/ true);

	App->Device->bButtonDown = true;
	App->Device->bKeyDown = true;
	App->PollDevice();
	TestTrue(TEXT("The presses stay in the queues"), Handler->Received.IsEmpty());

	App->SetInputProxyEnabled(false);
	App->Device->bButtonDown = false;
	App->Device->bKeyDown = false;
	App->RunFrame(/*bAllowGameInput*/ true);

	const TArray<ETestInput> ExpectedOrder = { ETestInput::KeyDown, ETestInput::KeyUp, ETestInput::ButtonPressed, ETestInput::ButtonReleased };
	TestTrue(TEXT("The queued presses arrive before the releases"), Handler->Received == ExpectedOrder);
	TestFalse(TEXT("The gamepad button is released"), Handler->bButtonHeld);
	TestFalse(TEXT("The key is released"), Handler->bKeyHeld);

	App->Device->bButtonDown = true;
	App->PollDevice();
	TestTrue(TEXT("The device dispatches directly after the frame"), Handler->bButtonHeld);

	App->ShutdownInputProcessing();
	return true;
}

// Same as above, but a message pump reports the key release before the device poll runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadToggleOffQueuedPressThenPumpedReleaseTest,
	"System.Runtime.ApplicationCore.InputThreadToggle.OffWithQueuedPressThenPumpedRelease",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadToggleOffQueuedPressThenPumpedReleaseTest::RunTest(const FString& /*Parameters*/)
{
	const TSharedRef<FToggleRecordingMessageHandler> Handler = MakeShared<FToggleRecordingMessageHandler>();
	const TSharedRef<FTestApplication> App = MakeTestApplication(Handler);

	App->SetInputProxyEnabled(true);
	App->Device->bButtonDown = true;
	App->Device->bKeyDown = true;
	App->PollDevice();

	App->SetInputProxyEnabled(false);
	App->Device->bKeyDown = false;
	App->PumpMessages(0.0f);

	TestTrue(TEXT("The pumped release does not arrive before the queued press"), Handler->Received.IsEmpty());

	App->Device->bButtonDown = false;
	App->RunFrame(/*bAllowGameInput*/ true);

	const TArray<ETestInput> ExpectedOrder = { ETestInput::KeyDown, ETestInput::KeyUp, ETestInput::ButtonPressed, ETestInput::ButtonReleased };
	TestTrue(TEXT("The queued presses arrive before the releases"), Handler->Received == ExpectedOrder);
	TestFalse(TEXT("The key is released"), Handler->bKeyHeld);
	TestFalse(TEXT("The gamepad button is released"), Handler->bButtonHeld);

	App->ShutdownInputProcessing();
	return true;
}

// The input thread stops while gamepad input is suppressed. The queued gamepad press is discarded as usual, and it does
// not arrive later when gamepad input is permitted again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadToggleOffWhileGameInputSuppressedTest,
	"System.Runtime.ApplicationCore.InputThreadToggle.OffWhileGameInputSuppressed",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadToggleOffWhileGameInputSuppressedTest::RunTest(const FString& /*Parameters*/)
{
	const TSharedRef<FToggleRecordingMessageHandler> Handler = MakeShared<FToggleRecordingMessageHandler>();
	const TSharedRef<FTestApplication> App = MakeTestApplication(Handler);

	App->SetInputProxyEnabled(true);
	App->Device->bButtonDown = true;
	App->Device->bKeyDown = true;
	App->PollDevice();

	App->SetInputProxyEnabled(false);
	App->RunFrame(/*bAllowGameInput*/ false);

	const TArray<ETestInput> SuppressedFrame = { ETestInput::KeyDown };
	TestTrue(TEXT("Only the queued key press arrives"), Handler->Received == SuppressedFrame);

	App->Device->bButtonDown = false;
	App->Device->bKeyDown = false;
	App->RunFrame(/*bAllowGameInput*/ true);

	const TArray<ETestInput> ExpectedOrder = { ETestInput::KeyDown, ETestInput::KeyUp, ETestInput::ButtonReleased };
	TestTrue(TEXT("The discarded gamepad press does not arrive"), Handler->Received == ExpectedOrder);
	TestFalse(TEXT("The gamepad button is released"), Handler->bButtonHeld);

	App->ShutdownInputProcessing();
	return true;
}

// The input thread stops and starts again before the next frame. All input is in the queues again, and the usual drain
// keeps its order.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputThreadToggleOffAndOnBeforeNextFrameTest,
	"System.Runtime.ApplicationCore.InputThreadToggle.OffAndOnBeforeNextFrame",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputThreadToggleOffAndOnBeforeNextFrameTest::RunTest(const FString& /*Parameters*/)
{
	const TSharedRef<FToggleRecordingMessageHandler> Handler = MakeShared<FToggleRecordingMessageHandler>();
	const TSharedRef<FTestApplication> App = MakeTestApplication(Handler);

	App->SetInputProxyEnabled(true);
	App->Device->bButtonDown = true;
	App->Device->bKeyDown = true;
	App->PollDevice();

	App->SetInputProxyEnabled(false);
	App->Device->bButtonDown = false;
	App->Device->bKeyDown = false;
	App->SetInputProxyEnabled(true);
	App->PollDevice();
	TestTrue(TEXT("No input is dispatched directly"), Handler->Received.IsEmpty());

	App->RunFrame(/*bAllowGameInput*/ true);

	const TArray<ETestInput> ExpectedOrder = { ETestInput::KeyDown, ETestInput::KeyUp, ETestInput::ButtonPressed, ETestInput::ButtonReleased };
	TestTrue(TEXT("Each press arrives before its release"), Handler->Received == ExpectedOrder);
	TestFalse(TEXT("The gamepad button is released"), Handler->bButtonHeld);
	TestFalse(TEXT("The key is released"), Handler->bKeyHeld);

	App->SetInputProxyEnabled(false);
	App->ShutdownInputProcessing();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
