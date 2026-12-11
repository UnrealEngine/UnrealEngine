// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceSubStepInput.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cadence::Private::SubStepInputTest
{
	static FCadenceInputEntry MakeEntry(EInputActionValueType Type, const FVector& Value, ETriggerEvent Events)
	{
		FCadenceInputEntry Entry;
		Entry.Value = FInputActionValue(Type, Value);
		Entry.TriggerEventMask = Events;
		return Entry;
	}
}

/** Pure sub-step input rules, no world; ApplicationContextMask so it also runs in game, commandlet and CI. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceSubStepInputTest, "Cadence.Input.SubStep",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceSubStepInputTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Private::SubStepInputTest;
	const FCadenceInputEntry Held = MakeEntry(EInputActionValueType::Axis2D, FVector(0.0, 1.0, 0.0), ETriggerEvent::Triggered);
	const FCadenceInputEntry Idle = MakeEntry(EInputActionValueType::Axis2D, FVector::ZeroVector, ETriggerEvent::None);
	const FCadenceInputEntry Press = MakeEntry(EInputActionValueType::Axis2D, FVector(0.0, 1.0, 0.0), ETriggerEvent::Started | ETriggerEvent::Triggered);

	/** Level actions: the merged value takes effect where the step's last change was. */
	{
		FCadenceInputEntry Step = Held;
		CadenceSubStepAddFrame(Step, &Held, Held, 0.0f, /*bCumulative=*/false);
		CadenceSubStepAddFrame(Step, &Held, Held, 0.5f, /*bCumulative=*/false);
		TestEqual(TEXT("a level held through the whole step takes effect at the step's start"), Step.SubStepFraction, 0.0f);
	}
	{
		FCadenceInputEntry Step = Idle;
		CadenceSubStepAddFrame(Step, &Idle, Idle, 0.0f, /*bCumulative=*/false);
		CadenceSubStepAddFrame(Step, &Idle, Press, 0.5f, /*bCumulative=*/false);
		TestEqual(TEXT("a press in the step's second frame takes effect at that frame's fraction"), Step.SubStepFraction, 0.5f);
	}
	{
		FCadenceInputEntry Step = Press;
		CadenceSubStepAddFrame(Step, &Idle, Press, 0.25f, /*bCumulative=*/false);
		CadenceSubStepAddFrame(Step, &Press, Held, 0.75f, /*bCumulative=*/false);
		TestEqual(TEXT("an edge (Started) is a change even when the next frame holds the same value"), Step.SubStepFraction, 0.25f);
	}
	{
		FCadenceInputEntry Step = Held;
		CadenceSubStepAddFrame(Step, nullptr, Held, 0.4f, /*bCumulative=*/false);
		TestEqual(TEXT("with no frame before it, a step's first frame is where its value took effect"), Step.SubStepFraction, 0.4f);
	}

	/** Cumulative actions: every frame's amount happens at its own fraction. */
	{
		const FCadenceInputEntry LookA = MakeEntry(EInputActionValueType::Axis2D, FVector(1.0, 0.5, 0.0), ETriggerEvent::Triggered);
		const FCadenceInputEntry LookB = MakeEntry(EInputActionValueType::Axis2D, FVector(2.0, 0.0, 0.0), ETriggerEvent::Triggered);
		FCadenceInputEntry Step = LookA;
		CadenceSubStepAddFrame(Step, &Idle, LookA, 0.1f, /*bCumulative=*/true);
		CadenceSubStepAddFrame(Step, &LookA, Idle, 0.4f, /*bCumulative=*/true);
		CadenceSubStepAddFrame(Step, &Idle, LookB, 0.7f, /*bCumulative=*/true);
		if (TestEqual(TEXT("a cumulative step keeps one part per frame that moved"), Step.SubStepParts.Num(), 2))
		{
			TestEqual(TEXT("first part's fraction"), Step.SubStepParts[0].Fraction, 0.1f);
			TestEqual(TEXT("first part's amount"), Step.SubStepParts[0].Value, FVector(1.0, 0.5, 0.0));
			TestEqual(TEXT("second part's fraction"), Step.SubStepParts[1].Fraction, 0.7f);
			TestEqual(TEXT("second part's amount"), Step.SubStepParts[1].Value, FVector(2.0, 0.0, 0.0));
		}
	}

	/** Server scheduling: input at (step, fraction) is due in the first server frame whose span contains that instant. */
	TestTrue(TEXT("due in a frame ending after its instant"), CadenceSubStepIsDue(10, 0.5f, 10, 0.6));
	TestFalse(TEXT("not due in a frame ending exactly at its instant"), CadenceSubStepIsDue(10, 0.5f, 10, 0.5));
	TestTrue(TEXT("due in a frame ending in a later step"), CadenceSubStepIsDue(10, 0.9f, 11, 0.0));
	TestFalse(TEXT("not due in a frame ending earlier in its step"), CadenceSubStepIsDue(10, 0.5f, 10, 0.25));
	TestFalse(TEXT("not due in a frame ending before its step"), CadenceSubStepIsDue(10, 0.0f, 9, 0.99));
	TestTrue(TEXT("a fraction of 0 is due in the frame that crosses its step's start"), CadenceSubStepIsDue(10, 0.0f, 10, 0.1));

	/** The wire carries a fraction in a byte. */
	TestEqual(TEXT("fraction 0 round-trips"), CadenceSubStepDecodeFraction(CadenceSubStepEncodeFraction(0.0f)), 0.0f);
	TestTrue(TEXT("fraction 0.5 round-trips within 1/256"), FMath::Abs(CadenceSubStepDecodeFraction(CadenceSubStepEncodeFraction(0.5f)) - 0.5f) < 1.0f / 256.0f);
	TestTrue(TEXT("an encoded fraction never rounds up past its instant"), CadenceSubStepDecodeFraction(CadenceSubStepEncodeFraction(0.999f)) <= 0.999f);
	TestEqual(TEXT("fractions clamp to [0, 1)"), CadenceSubStepEncodeFraction(1.5f), static_cast<uint8>(255));

	/** The switch is the server's while a client world of the process follows a server, and the cvar's otherwise. */
	{
		const bool bOwn = CadenceIsSubStepInputEnabled();
		CadenceFollowServerSubStepInput(!bOwn);
		TestEqual(TEXT("a followed server's switch is read in place of the cvar"), CadenceIsSubStepInputEnabled(), !bOwn);
		CadenceStopFollowingServerSubStepInput();
		TestEqual(TEXT("the cvar is read again once no world follows a server"), CadenceIsSubStepInputEnabled(), bOwn);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
