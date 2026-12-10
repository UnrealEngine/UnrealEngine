// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputAsyncListener.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "InputSimulatedKeyForwardingTest.h"
#include "InputTestFramework.h"
#include "Misc/AutomationTest.h"

// The listener asks the engine for the first game player of the world. That needs a world that the
// engine knows about. Standalone test programs create their world without the engine, so this test is editor only.
constexpr auto AsyncListenerTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

namespace UE::Input::AsyncListenerTest
{
	struct FTestLane final : public IEnhancedInputAsyncListenerLane
	{
		virtual const TCHAR* GetConsumerNamePrefix() const override
		{
			return TEXT("AsyncListenerTestConsumer");
		}

		virtual bool ShouldRestrictMirrorToListenedActions() const override
		{
			return true;
		}

		virtual bool ShouldForwardSimulatedKeys() const override
		{
			return true;
		}
	};

	/**
	 * Evaluate skips the evaluation while garbage collection holds its lock, so one call can do nothing.
	 * This function tries again until an evaluation starts. It returns false if no evaluation started.
	 */
	static bool EvaluateOnce(FEnhancedInputAsyncListenerThreadState& ThreadState, const UEnhancedInputAsyncListener& Listener)
	{
		constexpr int32 MaxAttempts = 1000;
		const uint64 CountBefore = Listener.GetEvaluationCount();
		for (int32 Attempt = 0; Attempt < MaxAttempts && Listener.GetEvaluationCount() == CountBefore; ++Attempt)
		{
			ThreadState.Evaluate(1.0f / 60.0f);
		}
		return Listener.GetEvaluationCount() != CountBefore;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputAsyncListenerTest, "Input.System.AsyncListener", AsyncListenerTestFlags)

bool FInputAsyncListenerTest::RunTest(const FString& Parameters)
{
	using namespace UE::Input::AsyncListenerTest;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	UInputAction* Action =
	AND(AnInputAction(Data, TEXT("AsyncListenerTestAction"), EInputActionValueType::Boolean));

	// Use a real local player subsystem, because the listener mirrors that type. Its player input is the
	// player input of the test player.
	ULocalPlayer* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
	LocalPlayer->PlayerController = Data.Player;
	UEnhancedInputLocalPlayerSubsystem* Source = NewObject<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer);

	int32 TriggeredCount = 0;
	UEnhancedInputComponent* Component = NewObject<UEnhancedInputComponent>(Data.Player);
	Component->BindActionInstanceLambda(Action, ETriggerEvent::Triggered,
		[&TriggeredCount](const FInputActionInstance&)
		{
			++TriggeredCount;
		});

	FTestLane Lane;
	UEnhancedInputAsyncListener* Listener = NewObject<UEnhancedInputAsyncListener>(World);
	Listener->Initialize(Lane);
	const TSharedPtr<FEnhancedInputAsyncListenerThreadState> ThreadState = Listener->GetThreadState();

	// 1 - Registration and the component stack accept each object once.
	TestTrue(TEXT("A subsystem registers"), Listener->RegisterEnhancedInputSubsystem(Source, UInputTestAsyncMirrorPlayerInput::StaticClass()));
	TestFalse(TEXT("The same subsystem does not register twice"), Listener->RegisterEnhancedInputSubsystem(Source, UInputTestAsyncMirrorPlayerInput::StaticClass()));
	TestEqual(TEXT("There is one registration"), Listener->GetNumRegistrations(), 1);
	TestTrue(TEXT("A null player resolves to the first registration"), Listener->HasTargetRegistration(nullptr));
	TestTrue(TEXT("A component is pushed"), Listener->PushInputComponent(Component, Source));
	TestFalse(TEXT("The same component is not pushed twice"), Listener->PushInputComponent(Component, Source));

	WHEN(Listener->StartContinuousInputInjectionForAction(Action, FInputActionValue(true), Source));

	// 2 - The listener evaluates nothing while the async route is off.
	AND(Listener->BeginUpdate(/*bGamePaused*/ false));
	AND(Listener->EndUpdate());
	AND(ThreadState->Evaluate(1.0f / 60.0f));
	TestEqual(TEXT("No evaluation starts while the route is off"), Listener->GetEvaluationCount(), static_cast<uint64>(0));
	TestEqual(TEXT("No handler fires while the route is off"), TriggeredCount, 0);

	// 3 - With the async route on, an evaluation applies the mirrored injection to the pushed component.
	WHEN(Listener->ActivateAsyncRoute());
	TestTrue(TEXT("An evaluation starts while the route is on"), EvaluateOnce(*ThreadState, *Listener));
	TestTrue(TEXT("The route is on"), Listener->IsAsyncRouteActive());
	TestEqual(TEXT("One evaluation started"), Listener->GetEvaluationCount(), static_cast<uint64>(1));
	TestEqual(TEXT("The injected action triggers on the pushed component"), TriggeredCount, 1);

	// 4 - The evaluation can run on another thread. Without multithreading, FThread does not run its function,
	// thus the game thread does this evaluation.
	bool bEvaluatedOnThread = false;
	if (FPlatformProcess::SupportsMultithreading())
	{
		FThread EvaluationThread(TEXT("AsyncListenerTest"),
			[ThreadState, Listener, &bEvaluatedOnThread]()
			{
				bEvaluatedOnThread = EvaluateOnce(*ThreadState, *Listener);
			});
		EvaluationThread.Join();
	}
	else
	{
		bEvaluatedOnThread = EvaluateOnce(*ThreadState, *Listener);
	}
	TestTrue(TEXT("An evaluation starts on another thread"), bEvaluatedOnThread);
	TestEqual(TEXT("A second evaluation started on another thread"), Listener->GetEvaluationCount(), static_cast<uint64>(2));
	TestEqual(TEXT("The injected action triggers again"), TriggeredCount, 2);

	// 5 - Stopping the injection on the source reaches the mirror without waiting for an update.
	WHEN(Listener->StopContinuousInputInjectionForAction(Action, Source));
	TestTrue(TEXT("A third evaluation starts"), EvaluateOnce(*ThreadState, *Listener));
	TestEqual(TEXT("A stopped injection no longer triggers"), TriggeredCount, 2);

	// 6 - Deactivation stops the evaluation.
	TestTrue(TEXT("The route deactivates when no evaluation is in flight"), Listener->DeactivateAsyncRoute(/*bBlockOnInFlightEvaluation*/ false));
	TestFalse(TEXT("The route is off"), Listener->IsAsyncRouteActive());
	WHEN(ThreadState->Evaluate(1.0f / 60.0f));
	TestEqual(TEXT("No evaluation starts after deactivation"), Listener->GetEvaluationCount(), static_cast<uint64>(3));

	// 7 - Tear down the listener.
	WHEN(Listener->PopInputComponent(Component));
	TestTrue(TEXT("The subsystem unregisters"), Listener->UnregisterEnhancedInputSubsystem(Source));
	TestFalse(TEXT("An unknown subsystem does not unregister"), Listener->UnregisterEnhancedInputSubsystem(Source));
	TestEqual(TEXT("No registration is left"), Listener->GetNumRegistrations(), 0);
	AND(Listener->ReleaseSources());
	AND(Listener->Reset());
	TestFalse(TEXT("Reset drops the thread state"), Listener->GetThreadState().IsValid());

	return true;
}
