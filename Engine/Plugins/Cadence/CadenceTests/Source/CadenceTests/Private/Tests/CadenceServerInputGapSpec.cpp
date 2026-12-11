// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::ServerInputGapSpec
{
	/** How many steps the server runs with its input off. */
	static constexpr int64 GapSteps = 12;
	/** How many steps past the first one hold an entry of the held action, so the steps of the gap and the ones after it all have input to apply. */
	static constexpr int64 HeldSteps = GapSteps + 12;
}

/** A server whose Cadence input was off for a while (cadence.Input.Enable) applies the step it is at when the input is on again, not every step it missed. */
BEGIN_DEFINE_SPEC(FCadenceServerInputGapSpec, "Cadence.Tests.Input.ServerGap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
END_DEFINE_SPEC(FCadenceServerInputGapSpec)

void FCadenceServerInputGapSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::ServerInputGapSpec;

	AfterEach([this]()
	{
		Fixture.TearDown();
	});

	for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent })
	{
		for (const int32 SubStepInput : { 0, 1 })
		{
			const FString Suffix = FString::Printf(TEXT(" (%s, sub-step input %d)"), FFrameTimes::Name(Mode), SubStepInput);

			It(*(TEXT("the first frame with input on again applies no step from before it") + Suffix), [this, Mode, SubStepInput]()
			{
				Fixture.LagFrames = 2;
				Fixture.FrameTimes.Reset(Mode);
				if (!Fixture.SetUp(*this, FFixtureOptions()))
				{
					return;
				}
				if (!Fixture.TickUntilEngaged(300))
				{
					AddError(TEXT("Cadence didn't engage on the server and the client within 300 ticks"));
					return;
				}
				Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.SubStepInput"), SubStepInput);
				Fixture.Tick(30);

				UWorld* ServerWorld = Fixture.ServerContext.World;
				UCadenceInputSubsystem* CadenceInput = ServerWorld ? ServerWorld->GetSubsystem<UCadenceInputSubsystem>() : nullptr;
				const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
				const APlayerState* ServerPS = ServerPC ? ServerPC->PlayerState.Get() : nullptr;
				if (CadenceInput == nullptr || ServerPS == nullptr)
				{
					AddError(TEXT("The server has no Cadence input subsystem or no player state for the client"));
					return;
				}

				/** A level the player holds over the gap and past it: one entry a step, as a client that kept sending would leave. The action is one every side can name. */
				const UInputAction* Action = ACadenceTestPawn::GetMoveAction();
				FCadenceInputEntry Held;
				Held.Value = FInputActionValue(FVector2D(1.0, 0.0));
				Held.TriggerEventMask = ETriggerEvent::Triggered;
				const int64 FirstHeldStep = static_cast<int64>(UCadenceSubsystem::GetCadenceServerFrameNumber(ServerWorld)) + 2;
				for (int64 Step = FirstHeldStep; Step < FirstHeldStep + HeldSteps; ++Step)
				{
					CadenceInput->IngestEntry(ServerPS->GetPlayerId(), static_cast<uint64>(Step), Action, Held);
				}

				/** The steps the server applied the action at, shared with the hook that fills it. */
				const TSharedRef<TArray<int64>> AppliedSteps = MakeShared<TArray<int64>>();
				const FDelegateHandle AppliedHandle = CadenceInput->OnServerInputApplied.AddLambda(
					[AppliedSteps, Action](APlayerController&, const UInputAction* AppliedAction, ETriggerEvent, const FCadenceInputEntry&, uint64 ServerFrame)
					{
						if (AppliedAction == Action)
						{
							AppliedSteps->Add(static_cast<int64>(ServerFrame));
						}
					});

				/** On until the server has applied the level's first steps as it reached them. */
				for (int32 Tick = 0; Tick < 60 && AppliedSteps->Num() < 2; ++Tick)
				{
					Fixture.Tick(1);
				}
				const int32 NumAppliedBeforeGap = AppliedSteps->Num();
				const int64 NewestAppliedBeforeGap = AppliedSteps->IsEmpty() ? 0 : FMath::Max(*AppliedSteps);

				Fixture.CVars.SetInt(TEXT("cadence.Input.Enable"), 0);
				const int64 GapStartStep = static_cast<int64>(UCadenceSubsystem::GetCadenceServerFrameNumber(ServerWorld));
				for (int32 Tick = 0; Tick < 400 && static_cast<int64>(UCadenceSubsystem::GetCadenceServerFrameNumber(ServerWorld)) < GapStartStep + GapSteps; ++Tick)
				{
					Fixture.Tick(1);
				}
				const int32 NumAppliedBeforeOnAgain = AppliedSteps->Num();
				const int32 NumAppliedInGap = NumAppliedBeforeOnAgain - NumAppliedBeforeGap;
				const int64 StepWhenOnAgain = static_cast<int64>(UCadenceSubsystem::GetCadenceServerFrameNumber(ServerWorld));
				Fixture.CVars.SetInt(TEXT("cadence.Input.Enable"), 1);
				Fixture.Tick(1);
				const TArray<int64> AppliedInFirstFrame(MakeArrayView(*AppliedSteps).RightChop(NumAppliedBeforeOnAgain));
				Fixture.Tick(3);
				CadenceInput->OnServerInputApplied.Remove(AppliedHandle);
				const TArray<int64> AppliedOnAgain(MakeArrayView(*AppliedSteps).RightChop(NumAppliedBeforeOnAgain));

				const int64 OldestInFirstFrame = AppliedInFirstFrame.IsEmpty() ? StepWhenOnAgain : FMath::Min(AppliedInFirstFrame);
				AddInfo(FString::Printf(TEXT("SERVERGAP|%s|substep %d|held from step %lld|gap from step %lld to %lld|first frame on again applied %d event(s), oldest step %lld|%d in the four frames"),
					FFrameTimes::Name(Mode), SubStepInput, FirstHeldStep, GapStartStep, StepWhenOnAgain, AppliedInFirstFrame.Num(), OldestInFirstFrame, AppliedOnAgain.Num()));
				if (!TestTrue(TEXT("the server applied the held level before the gap"), NumAppliedBeforeGap > 0 && NewestAppliedBeforeGap >= FirstHeldStep)
					|| !TestTrue(FString::Printf(TEXT("the gap lasted %lld steps, inside the steps the level was held for"), GapSteps), StepWhenOnAgain >= GapStartStep + GapSteps && StepWhenOnAgain < FirstHeldStep + HeldSteps - 2))
				{
					return;
				}
				TestEqual(TEXT("with its input off the server applies nothing"), NumAppliedInGap, 0);
				TestTrue(FString::Printf(TEXT("the first frame with input on again applies no step older than the one before the step it is at (%lld): oldest applied %lld"), StepWhenOnAgain, OldestInFirstFrame), OldestInFirstFrame >= StepWhenOnAgain - 1);
				TestTrue(TEXT("and the level held at the step the server is at is applied again"), !AppliedOnAgain.IsEmpty() && FMath::Max(AppliedOnAgain) >= StepWhenOnAgain);
			});
		}
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
