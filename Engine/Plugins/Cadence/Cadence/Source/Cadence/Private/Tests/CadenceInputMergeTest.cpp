// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceInputMerge.h"
#include "Cadence/CadenceNetInput.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cadence::Private::InputMergeTest
{
	static FCadenceInputEntry MakeEntry(EInputActionValueType Type, const FVector& Value, ETriggerEvent Events)
	{
		FCadenceInputEntry Entry;
		Entry.Value = FInputActionValue(Type, Value);
		Entry.TriggerEventMask = Events;
		return Entry;
	}

	/** What a frame without input events records: a default entry, whose value type is Boolean. */
	static FCadenceInputEntry MakeStillFrame()
	{
		return FCadenceInputEntry();
	}
}

/** Pure input rules, no world, player or driver; ApplicationContextMask so it also runs in game, commandlet and CI. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputMergeTest, "Cadence.Input.Merge",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputMergeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Private::InputMergeTest;

	/** Mouse-style actions: each frame's value is an amount, so the frames sharing a step add up. */
	{
		FCadenceInputEntry Step = MakeEntry(EInputActionValueType::Axis2D, FVector(1.0, 2.0, 0.0), ETriggerEvent::Triggered);
		CadenceMergeInputEntry(Step, MakeEntry(EInputActionValueType::Axis2D, FVector(3.0, -1.0, 0.0), ETriggerEvent::Triggered), /*bCumulative=*/true);
		TestEqual(TEXT("a cumulative action's frames in one step sum"), Step.Value.Get<FVector>(), FVector(4.0, 1.0, 0.0));
	}

	{
		FCadenceInputEntry Step = MakeStillFrame();
		CadenceMergeInputEntry(Step, MakeEntry(EInputActionValueType::Axis2D, FVector(0.5, 0.25, 0.0), ETriggerEvent::Triggered), /*bCumulative=*/true);
		CadenceMergeInputEntry(Step, MakeEntry(EInputActionValueType::Axis2D, FVector(0.5, 0.25, 0.0), ETriggerEvent::Triggered), /*bCumulative=*/true);
		TestEqual(TEXT("a step that starts with a still frame keeps the moving frames' value type"), Step.Value.GetValueType(), EInputActionValueType::Axis2D);
		TestEqual(TEXT("and sums both axes, not only X"), Step.Value.Get<FVector>(), FVector(1.0, 0.5, 0.0));
	}

	{
		FCadenceInputEntry Step = MakeEntry(EInputActionValueType::Axis2D, FVector(2.0, 1.0, 0.0), ETriggerEvent::Triggered);
		CadenceMergeInputEntry(Step, MakeStillFrame(), /*bCumulative=*/true);
		TestEqual(TEXT("a still frame after a move adds nothing"), Step.Value.Get<FVector>(), FVector(2.0, 1.0, 0.0));
		TestEqual(TEXT("and does not narrow the value type"), Step.Value.GetValueType(), EInputActionValueType::Axis2D);
	}

	/** Level actions (buttons, sticks) keep the existing rule. */
	{
		FCadenceInputEntry Step = MakeEntry(EInputActionValueType::Axis2D, FVector(1.0, 0.0, 0.0), ETriggerEvent::Triggered);
		CadenceMergeInputEntry(Step, MakeEntry(EInputActionValueType::Axis2D, FVector(0.0, 1.0, 0.0), ETriggerEvent::Triggered), /*bCumulative=*/false);
		TestEqual(TEXT("a level action keeps the step's last pressed value"), Step.Value.Get<FVector>(), FVector(0.0, 1.0, 0.0));
	}

	{
		FCadenceInputEntry Step = MakeEntry(EInputActionValueType::Boolean, FVector(1.0, 0.0, 0.0), ETriggerEvent::Started | ETriggerEvent::Triggered);
		CadenceMergeInputEntry(Step, MakeEntry(EInputActionValueType::Boolean, FVector::ZeroVector, ETriggerEvent::Completed), /*bCumulative=*/false);
		TestEqual(TEXT("a same-step tap keeps the press value"), Step.Value.Get<FVector>(), FVector(1.0, 0.0, 0.0));
		TestTrue(TEXT("and every edge"), EnumHasAllFlags(Step.TriggerEventMask, ETriggerEvent::Started | ETriggerEvent::Triggered | ETriggerEvent::Completed));
	}

	/** A cumulative action's amount happened once, on its frame. */
	TestFalse(TEXT("a cumulative action never holds forward (Bounded)"), CadenceCanHoldInputForward(ECadenceInputExtrapolation::Bounded, /*bCumulative=*/true));
	TestFalse(TEXT("a cumulative action never holds forward (Unbounded)"), CadenceCanHoldInputForward(ECadenceInputExtrapolation::Unbounded, /*bCumulative=*/true));
	TestTrue(TEXT("a level action holds forward (Bounded)"), CadenceCanHoldInputForward(ECadenceInputExtrapolation::Bounded, /*bCumulative=*/false));
	TestFalse(TEXT("nothing holds forward with Extrapolation None"), CadenceCanHoldInputForward(ECadenceInputExtrapolation::None, /*bCumulative=*/false));

	/** cadence.Input.CumulativeActions names. */
	{
		const TSet<FName> Names = CadenceParseActionNames(TEXT(" IA_Jump , IA_CursorMove,"));
		TestTrue(TEXT("a listed action matches, spaces around names ignored"), Names.Contains(FName(TEXT("IA_CursorMove"))));
		TestFalse(TEXT("a prefix of a listed name does not match"), Names.Contains(FName(TEXT("IA_Cursor"))));
		TestEqual(TEXT("an empty entry adds no name"), Names.Num(), 2);
		TestEqual(TEXT("an empty list has no names"), CadenceParseActionNames(TEXT("")).Num(), 0);
	}

	return true;
}

/** The server's bound on received axis input, for a level action and for a cumulative one (a step's summed frames). */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputSanitizeCumulativeTest, "Cadence.Input.SanitizeCumulative",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputSanitizeCumulativeTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* CumulativeActions = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.CumulativeActions"));
	IConsoleVariable* MaxAxis = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.MaxAxisMagnitude"));
	IConsoleVariable* MaxCumulativeAxis = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.MaxCumulativeAxisMagnitude"));
	if (CumulativeActions == nullptr || MaxAxis == nullptr || MaxCumulativeAxis == nullptr)
	{
		AddError(TEXT("cadence.Input.CumulativeActions, MaxAxisMagnitude and MaxCumulativeAxisMagnitude exist"));
		return false;
	}
	/** Set at each variable's current priority so later setters at that priority are not locked out. */
	const EConsoleVariableFlags CumulativeActionsPriority = (EConsoleVariableFlags)(CumulativeActions->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags MaxAxisPriority = (EConsoleVariableFlags)(MaxAxis->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags MaxCumulativeAxisPriority = (EConsoleVariableFlags)(MaxCumulativeAxis->GetFlags() & ECVF_SetByMask);
	const FString SavedCumulativeActions = CumulativeActions->GetString();
	const float SavedMaxAxis = MaxAxis->GetFloat();
	const float SavedMaxCumulativeAxis = MaxCumulativeAxis->GetFloat();
	ON_SCOPE_EXIT
	{
		CumulativeActions->Set(*SavedCumulativeActions, CumulativeActionsPriority);
		MaxAxis->Set(SavedMaxAxis, MaxAxisPriority);
		MaxCumulativeAxis->Set(SavedMaxCumulativeAxis, MaxCumulativeAxisPriority);
	};
	CumulativeActions->Set(TEXT("IA_CadenceTestCumulative"), CumulativeActionsPriority);
	MaxAxis->Set(1000.0f, MaxAxisPriority);
	MaxCumulativeAxis->Set(10000.0f, MaxCumulativeAxisPriority);

	UInputAction* Cumulative = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestCumulative"));
	UInputAction* Level = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestLevel"));
	Cumulative->ValueType = EInputActionValueType::Axis2D;
	Level->ValueType = EInputActionValueType::Axis2D;

	auto Sanitize = [](const UInputAction& Action, const FVector& Value)
	{
		FCadenceNetInputEntry Entry;
		Entry.Value = Value;
		UCadenceInputSubsystem::SanitizeReceivedInput(Action, Entry);
		return Entry.Value;
	};

	TestEqual(TEXT("a level action is bounded per frame"), Sanitize(*Level, FVector(2500.0, -1800.0, 0.0)), FVector(1000.0, -1000.0, 0.0));
	TestEqual(TEXT("a cumulative action's step sum above the per-frame bound is kept"), Sanitize(*Cumulative, FVector(2500.0, -1800.0, 0.0)), FVector(2500.0, -1800.0, 0.0));
	TestEqual(TEXT("and is still bounded per step"), Sanitize(*Cumulative, FVector(50000.0, 0.0, 0.0)), FVector(10000.0, 0.0, 0.0));

	return true;
}

/** cadence.Input.ActionMaxMagnitude bounds the named action in place of the global bound, for the whole entry and for the Verse flow's single value alike. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputSanitizePerActionTest, "Cadence.Input.SanitizePerAction",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputSanitizePerActionTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* PerAction = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.ActionMaxMagnitude"));
	IConsoleVariable* MaxAxis = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.MaxAxisMagnitude"));
	if (PerAction == nullptr || MaxAxis == nullptr)
	{
		AddError(TEXT("cadence.Input.ActionMaxMagnitude and MaxAxisMagnitude exist"));
		return false;
	}
	const EConsoleVariableFlags PerActionPriority = (EConsoleVariableFlags)(PerAction->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags MaxAxisPriority = (EConsoleVariableFlags)(MaxAxis->GetFlags() & ECVF_SetByMask);
	const FString SavedPerAction = PerAction->GetString();
	const float SavedMaxAxis = MaxAxis->GetFloat();
	ON_SCOPE_EXIT
	{
		PerAction->Set(*SavedPerAction, PerActionPriority);
		MaxAxis->Set(SavedMaxAxis, MaxAxisPriority);
	};
	PerAction->Set(TEXT("IA_CadenceTestBounded:0.5, IA_CadenceTestOther:3"), PerActionPriority);
	MaxAxis->Set(1000.0f, MaxAxisPriority);

	UInputAction* Bounded = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestBounded"));
	UInputAction* Unlisted = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestUnlisted"));
	Bounded->ValueType = EInputActionValueType::Axis2D;
	Unlisted->ValueType = EInputActionValueType::Axis2D;

	auto Sanitize = [](const UInputAction& Action, const FVector& Value)
	{
		FCadenceNetInputEntry Entry;
		Entry.Value = Value;
		UCadenceInputSubsystem::SanitizeReceivedInput(Action, Entry);
		return Entry.Value;
	};
	TestEqual(TEXT("a listed action is bounded to its own magnitude"), Sanitize(*Bounded, FVector(2.0, -0.2, 0.0)), FVector(0.5, -0.2, 0.0));
	TestEqual(TEXT("an unlisted action keeps the global bound"), Sanitize(*Unlisted, FVector(2.0, -0.2, 0.0)), FVector(2.0, -0.2, 0.0));

	FVector Single(3.0, 0.0, 0.0);
	uint8 Mask = 0xFF;
	float Processed = 0.5f;
	float Triggered = 2.0f;
	TestTrue(TEXT("the single-value sanitiser accepts a finite entry"), UCadenceInputSubsystem::SanitizeClientInput(*Bounded, Single, Mask, Processed, Triggered));
	TestEqual(TEXT("and bounds it to the action's magnitude"), Single, FVector(0.5, 0.0, 0.0));
	TestTrue(TEXT("and caps the triggered time at the processed time"), Triggered <= Processed);
	FVector NotFinite(FMath::Sqrt(-1.0), 0.0, 0.0);
	TestFalse(TEXT("and rejects a non-finite value"), UCadenceInputSubsystem::SanitizeClientInput(*Bounded, NotFinite, Mask, Processed, Triggered));
	return true;
}

/** cadence.Input.CumulativeActions from an ini lands before the change callback is attached; the later sink call sees it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputCumulativeActionsFromIniTest, "Cadence.Input.CumulativeActionsFromIni",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputCumulativeActionsFromIniTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* CumulativeActions = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.CumulativeActions"));
	IConsoleVariable* MaxAxis = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.MaxAxisMagnitude"));
	IConsoleVariable* MaxCumulativeAxis = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.MaxCumulativeAxisMagnitude"));
	if (CumulativeActions == nullptr || MaxAxis == nullptr || MaxCumulativeAxis == nullptr)
	{
		AddError(TEXT("cadence.Input.CumulativeActions, MaxAxisMagnitude and MaxCumulativeAxisMagnitude exist"));
		return false;
	}
	const EConsoleVariableFlags CumulativeActionsPriority = (EConsoleVariableFlags)(CumulativeActions->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags MaxAxisPriority = (EConsoleVariableFlags)(MaxAxis->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags MaxCumulativeAxisPriority = (EConsoleVariableFlags)(MaxCumulativeAxis->GetFlags() & ECVF_SetByMask);
	const FString SavedCumulativeActions = CumulativeActions->GetString();
	const float SavedMaxAxis = MaxAxis->GetFloat();
	const float SavedMaxCumulativeAxis = MaxCumulativeAxis->GetFloat();
	ON_SCOPE_EXIT
	{
		CumulativeActions->Set(*SavedCumulativeActions, CumulativeActionsPriority);
		MaxAxis->Set(SavedMaxAxis, MaxAxisPriority);
		MaxCumulativeAxis->Set(SavedMaxCumulativeAxis, MaxCumulativeAxisPriority);
		IConsoleManager::Get().CallAllConsoleVariableSinks();
	};
	CumulativeActions->Set(TEXT(""), CumulativeActionsPriority);
	MaxAxis->Set(1000.0f, MaxAxisPriority);
	MaxCumulativeAxis->Set(10000.0f, MaxCumulativeAxisPriority);

	/** What registering does with an ini value: set it while no change callback is attached. */
	{
		const FConsoleVariableMulticastDelegate SavedCallbacks = CumulativeActions->OnChangedDelegate();
		CumulativeActions->OnChangedDelegate().Clear();
		CumulativeActions->Set(TEXT("IA_CadenceTestFromIni"), CumulativeActionsPriority);
		CumulativeActions->OnChangedDelegate() = SavedCallbacks;
	}
	/** What the engine does once the ini settings are in, and at the start of each frame after a change. */
	IConsoleManager::Get().CallAllConsoleVariableSinks();

	UInputAction* Cumulative = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestFromIni"));
	Cumulative->ValueType = EInputActionValueType::Axis2D;
	FCadenceNetInputEntry Entry;
	Entry.Value = FVector(2500.0, 0.0, 0.0);
	UCadenceInputSubsystem::SanitizeReceivedInput(*Cumulative, Entry);
	TestEqual(TEXT("an action listed from an ini is cumulative: its step sum above the per-frame bound is kept"), Entry.Value, FVector(2500.0, 0.0, 0.0));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
