// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceInputMerge.h"
#include "Cadence/CadenceNetInput.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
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

	/** cadence.Input.BooleanThreeLevels for one test, set at its current priority and put back after. */
	struct FScopedBooleanThreeLevels
	{
		explicit FScopedBooleanThreeLevels(int32 Value)
			: CVar(IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Input.BooleanThreeLevels")))
		{
			if (CVar != nullptr)
			{
				Priority = static_cast<EConsoleVariableFlags>(CVar->GetFlags() & ECVF_SetByMask);
				Saved = CVar->GetInt();
				CVar->Set(Value, Priority);
			}
		}

		~FScopedBooleanThreeLevels()
		{
			if (CVar != nullptr)
			{
				CVar->Set(Saved, Priority);
			}
		}

		IConsoleVariable* CVar = nullptr;
		EConsoleVariableFlags Priority = ECVF_SetByCode;
		int32 Saved = 1;
	};

	/** A batch of one Boolean window holding Values, through Cadence's wire and back; empty if the round trip fails. */
	static TArray<double> RoundTripBooleans(TConstArrayView<double> Values)
	{
		FCadenceNetInputBatch Sent;
		FCadenceNetInputActionWindow& Window = Sent.Windows.AddDefaulted_GetRef();
		Window.SubscriptionId = 1;
		for (const double Raw : Values)
		{
			FCadenceNetInputEntry& Entry = Window.Entries.AddDefaulted_GetRef();
			Entry.Frame = 100 + Window.Entries.Num();
			Entry.ValueType = static_cast<uint8>(EInputActionValueType::Boolean);
			Entry.TriggerEventMask = Raw == 0.0 ? 0 : static_cast<uint8>(ETriggerEvent::Triggered);
			Entry.Value = FVector(Raw, 0.0, 0.0);
		}
		FBitWriter Writer(0, /*bAllowResize*/ true);
		bool bSaved = false;
		Sent.NetSerialize(Writer, nullptr, bSaved);
		FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
		FCadenceNetInputBatch Received;
		bool bLoaded = false;
		Received.NetSerialize(Reader, nullptr, bLoaded);
		TArray<double> Out;
		if (bSaved && bLoaded && !Reader.IsError() && Received.Windows.Num() == 1 && Received.Windows[0].Entries.Num() == Values.Num())
		{
			for (const FCadenceNetInputEntry& Entry : Received.Windows[0].Entries)
			{
				Out.Add(Entry.Value.X);
			}
		}
		return Out;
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

	{
		FCadenceInputEntry Step = MakeEntry(EInputActionValueType::Axis2D, FVector::ZeroVector, ETriggerEvent::Completed);
		Step.ElapsedProcessedTime = 1.5f;
		Step.ElapsedTriggeredTime = 1.25f;
		CadenceMergeInputEntry(Step, MakeStillFrame(), /*bCumulative=*/false);
		TestEqual(TEXT("a still frame after a release in one step keeps the release's hold time"), Step.ElapsedProcessedTime, 1.5f);
		TestEqual(TEXT("and its triggered time"), Step.ElapsedTriggeredTime, 1.25f);
		TestEqual(TEXT("and its edge"), Step.TriggerEventMask, ETriggerEvent::Completed);
	}

	{
		/** A level held forward into the step carries no times; the release that ends it there brings the hold's. */
		FCadenceInputEntry Step = MakeEntry(EInputActionValueType::Axis2D, FVector(0.0, 1.0, 0.0), ETriggerEvent::Triggered);
		FCadenceInputEntry Release = MakeEntry(EInputActionValueType::Axis2D, FVector::ZeroVector, ETriggerEvent::Completed);
		Release.ElapsedProcessedTime = 1.25f;
		Release.ElapsedTriggeredTime = 1.0f;
		CadenceMergeInputEntry(Step, Release, /*bCumulative=*/false);
		TestEqual(TEXT("a release that joins a held level keeps the level's value"), Step.Value.Get<FVector>(), FVector(0.0, 1.0, 0.0));
		TestEqual(TEXT("and brings the time the activation lasted"), Step.ElapsedProcessedTime, 1.25f);
		TestEqual(TEXT("and the time it was triggered for"), Step.ElapsedTriggeredTime, 1.0f);
		CadenceMergeInputEntry(Step, MakeStillFrame(), /*bCumulative=*/false);
		TestEqual(TEXT("a still frame after the release leaves that time in the step"), Step.ElapsedProcessedTime, 1.25f);
	}

	{
		/** A step that begins with the release: the frames after it in the step have no times to bring. */
		FCadenceInputEntry Step = MakeEntry(EInputActionValueType::Axis2D, FVector::ZeroVector, ETriggerEvent::Completed);
		Step.ElapsedProcessedTime = 0.75f;
		CadenceMergeInputEntry(Step, MakeStillFrame(), /*bCumulative=*/false);
		TestEqual(TEXT("a still frame after a release that began the step keeps the release's time"), Step.ElapsedProcessedTime, 0.75f);
		FCadenceInputEntry Press = MakeEntry(EInputActionValueType::Axis2D, FVector(1.0, 0.0, 0.0), ETriggerEvent::Started | ETriggerEvent::Triggered);
		Press.ElapsedProcessedTime = 0.0f;
		CadenceMergeInputEntry(Step, Press, /*bCumulative=*/false);
		TestEqual(TEXT("a press after it begins a new activation, with its own time"), Step.ElapsedProcessedTime, 0.0f);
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

/**
 * Why a Boolean needs three levels. An analog key held lightly on a Boolean action fires it every frame with its analog value:
 * Enhanced Input counts it held, Verse reads it as on only above 0.5. What the server's Verse reads, after the server's bounds
 * and Cadence's wire, must be what the owner's Verse read, and a held press must stay held for Cadence or it reads as a release.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputBooleanAgreesWithVerseTest, "Cadence.Input.BooleanAgreesWithVerse",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputBooleanAgreesWithVerseTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Private::InputMergeTest;
	const FScopedBooleanThreeLevels ThreeLevels(1);

	UInputAction* Button = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestLightPress"));
	Button->ValueType = EInputActionValueType::Boolean;

	auto ReadsOnInVerse = [](double X) { return X > 0.5; };
	auto IsHeld = [](double X) { return FInputActionValue(EInputActionValueType::Boolean, FVector(X, 0.0, 0.0)).Get<bool>(); };

	TArray<double> Values = { 0.00005, 0.001, 0.5, 0.50001, -0.5, -0.9, 1.0 };
	for (int32 Step = 1; Step < 20; ++Step)
	{
		Values.Add(0.05 * Step);
	}

	FCadenceNetInputBatch Sent;
	FCadenceNetInputActionWindow& Window = Sent.Windows.AddDefaulted_GetRef();
	Window.SubscriptionId = 1;
	TArray<double> Sanitized;
	for (const double Raw : Values)
	{
		FVector Value(Raw, 0.0, 0.0);
		uint8 Mask = static_cast<uint8>(ETriggerEvent::Triggered);
		float Processed = 0.0f;
		float Triggered = 0.0f;
		UCadenceInputSubsystem::SanitizeClientInput(*Button, Value, Mask, Processed, Triggered);
		Sanitized.Add(Value.X);

		FCadenceNetInputEntry& Entry = Window.Entries.AddDefaulted_GetRef();
		Entry.Frame = 100 + Window.Entries.Num();
		Entry.ValueType = static_cast<uint8>(EInputActionValueType::Boolean);
		Entry.TriggerEventMask = static_cast<uint8>(ETriggerEvent::Triggered);
		Entry.Value = FVector(Raw, 0.0, 0.0);
	}

	FBitWriter Writer(0, /*bAllowResize*/ true);
	bool bSaved = false;
	Sent.NetSerialize(Writer, nullptr, bSaved);
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FCadenceNetInputBatch Received;
	bool bLoaded = false;
	Received.NetSerialize(Reader, nullptr, bLoaded);
	if (!TestTrue(TEXT("the presses round-trip through Cadence's wire"), bSaved && bLoaded && !Reader.IsError() && Received.Windows.Num() == 1 && Received.Windows[0].Entries.Num() == Values.Num()))
	{
		return false;
	}

	for (int32 Index = 0; Index < Values.Num(); ++Index)
	{
		const double Raw = Values[Index];
		const double Wire = Received.Windows[0].Entries[Index].Value.X;
		const TCHAR* Owner = ReadsOnInVerse(Raw) ? TEXT("on") : TEXT("off");
		TestEqual(FString::Printf(TEXT("held at %g, the owner's Verse reads it %s and so does the server's after the server's bounds (%g)"), Raw, Owner, Sanitized[Index]), ReadsOnInVerse(Sanitized[Index]), ReadsOnInVerse(Raw));
		TestEqual(FString::Printf(TEXT("held at %g, the owner's Verse reads it %s and so does a receiver's after Cadence's wire (%g)"), Raw, Owner, Wire), ReadsOnInVerse(Wire), ReadsOnInVerse(Raw));
		TestEqual(FString::Printf(TEXT("held at %g, the press stays held for Cadence after the server's bounds (%g) and the wire (%g)"), Raw, Sanitized[Index], Wire), IsHeld(Sanitized[Index]) && IsHeld(Wire), IsHeld(Raw));
	}
	return true;
}

/** A Boolean keeps three levels through the server's bounds and Cadence's wire: not held, held at half or below (off for Verse, which reads X > 0.5), held above half. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputBooleanLevelsTest, "Cadence.Input.BooleanLevels",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputBooleanLevelsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Private::InputMergeTest;
	const FScopedBooleanThreeLevels ThreeLevels(1);

	UInputAction* Button = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestButton"));
	Button->ValueType = EInputActionValueType::Boolean;

	struct FCase
	{
		double Raw;
		double Level;
	};
	const FCase Cases[] = { { 0.0, 0.0 }, { 0.00005, 0.0 }, { 0.3, 0.5 }, { 0.5, 0.5 }, { 0.5000001, 1.0 }, { 0.9, 1.0 }, { 1.0, 1.0 }, { -0.3, 0.5 }, { -0.9, 0.5 } };

	FCadenceNetInputBatch Sent;
	FCadenceNetInputActionWindow& Window = Sent.Windows.AddDefaulted_GetRef();
	Window.SubscriptionId = 1;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Cases); ++Index)
	{
		const FCase& Case = Cases[Index];
		FVector Value(Case.Raw, 0.0, 0.0);
		uint8 Mask = static_cast<uint8>(ETriggerEvent::Triggered);
		float Processed = 0.0f;
		float Triggered = 0.0f;
		TestTrue(FString::Printf(TEXT("the server's bounds accept a Boolean at %g"), Case.Raw), UCadenceInputSubsystem::SanitizeClientInput(*Button, Value, Mask, Processed, Triggered));
		TestEqual(FString::Printf(TEXT("and take it to level %g"), Case.Level), Value.X, Case.Level, 0.0);

		FCadenceNetInputEntry& Entry = Window.Entries.AddDefaulted_GetRef();
		Entry.Frame = 100 + Index;
		Entry.ValueType = static_cast<uint8>(EInputActionValueType::Boolean);
		Entry.TriggerEventMask = Case.Raw == 0.0 ? 0 : static_cast<uint8>(ETriggerEvent::Triggered);
		Entry.Value = FVector(Case.Raw, 0.0, 0.0);
	}

	FBitWriter Writer(0, /*bAllowResize*/ true);
	bool bSaved = false;
	Sent.NetSerialize(Writer, nullptr, bSaved);
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FCadenceNetInputBatch Received;
	bool bLoaded = false;
	Received.NetSerialize(Reader, nullptr, bLoaded);
	if (!TestTrue(TEXT("a Boolean window round-trips through Cadence's wire"), bSaved && bLoaded && !Reader.IsError() && Received.Windows.Num() == 1 && Received.Windows[0].Entries.Num() == UE_ARRAY_COUNT(Cases)))
	{
		return false;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Cases); ++Index)
	{
		TestEqual(FString::Printf(TEXT("Cadence's wire carries a Boolean at %g as level %g"), Cases[Index].Raw, Cases[Index].Level), Received.Windows[0].Entries[Index].Value.X, Cases[Index].Level, 0.0);
	}
	return true;
}

/** cadence.Input.BooleanThreeLevels 0 turns a held Boolean back into 1 on the server and after the wire, whatever the sender's level. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceInputBooleanThreeLevelsOffTest, "Cadence.Input.BooleanThreeLevelsOff",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceInputBooleanThreeLevelsOffTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence::Private::InputMergeTest;

	UInputAction* Button = NewObject<UInputAction>(GetTransientPackage(), TEXT("IA_CadenceTestTwoLevels"));
	Button->ValueType = EInputActionValueType::Boolean;
	const double Values[] = { 0.0, 0.3, -0.5, 0.9 };
	const double TwoLevels[] = { 0.0, 1.0, 1.0, 1.0 };

	const TArray<double> SentAtThreeLevels = [&Values]()
	{
		const FScopedBooleanThreeLevels ThreeLevels(1);
		return RoundTripBooleans(Values);
	}();

	const FScopedBooleanThreeLevels TwoLevelsOnly(0);
	if (!TestNotNull(TEXT("cadence.Input.BooleanThreeLevels exists"), TwoLevelsOnly.CVar))
	{
		return false;
	}
	const TArray<double> Received = RoundTripBooleans(Values);
	const int32 NumValues = static_cast<int32>(UE_ARRAY_COUNT(Values));
	if (!TestEqual(TEXT("the presses round-trip through Cadence's wire"), Received.Num(), NumValues) || !TestEqual(TEXT("and did so with three levels too"), SentAtThreeLevels.Num(), NumValues))
	{
		return false;
	}
	for (int32 Index = 0; Index < NumValues; ++Index)
	{
		FVector Value(Values[Index], 0.0, 0.0);
		uint8 Mask = static_cast<uint8>(ETriggerEvent::Triggered);
		float Processed = 0.0f;
		float Triggered = 0.0f;
		UCadenceInputSubsystem::SanitizeClientInput(*Button, Value, Mask, Processed, Triggered);
		TestEqual(FString::Printf(TEXT("with the switch off, the server's bounds take a Boolean at %g to %g"), Values[Index], TwoLevels[Index]), Value.X, TwoLevels[Index], 0.0);
		TestEqual(FString::Printf(TEXT("with the switch off, Cadence's wire carries a Boolean at %g as %g"), Values[Index], TwoLevels[Index]), Received[Index], TwoLevels[Index], 0.0);
	}
	TestEqual(TEXT("with the switch on, a light press still arrives at half, so the switch is what changed it"), SentAtThreeLevels[1], 0.5, 0.0);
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
