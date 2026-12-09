// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceHistoryBudget.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cadence::Tests::Private
{
	/** Sets an int cvar for the test and puts the value it found back when the test ends. */
	struct FScopedIntCVar
	{
		IConsoleVariable* Variable;
		int32 Saved = 0;

		FScopedIntCVar(const TCHAR* Name, int32 Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Variable != nullptr)
			{
				Saved = Variable->GetInt();
				Variable->Set(Value, ECVF_SetByCode);
			}
		}

		~FScopedIntCVar()
		{
			if (Variable != nullptr)
			{
				Variable->Set(Saved, ECVF_SetByCode);
			}
		}
	};
}

/** The history budget alone: the sizes at 30 and 60 Hz under both frame models, the state capture cap and the ring ceiling. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadenceHistoryBudgetTest, "Cadence.HistoryBudget",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCadenceHistoryBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cadence;
	using UE::Cadence::Tests::Private::FScopedIntCVar;
	const FScopedIntCVar Fractions(TEXT("cadence.VariableFrame.CacheFractionsPerFixedStep"), 4);
	const FScopedIntCVar MaxFrameRate(TEXT("cadence.History.MaxFrameRate"), 240);
	const FScopedIntCVar MaxCaptures(TEXT("cadence.History.MaxStateCaptures"), 128);
	const double Step30 = 1.0 / 30.0;
	const double Step60 = 1.0 / 60.0;

	const FCadenceHistoryBudget Variable30 = FCadenceHistoryBudget::Compute(Step30, /*bVariableFrame*/ true, 1.0);
	TestEqual(TEXT("one second of 30 Hz steps is 31 step records, the live one included"), Variable30.StepRecords, 31);
	TestEqual(TEXT("one second at 240 fps is 241 frame records"), Variable30.FrameRecords, 241);
	TestEqual(TEXT("four captures per step give 124 state slots at 30 Hz"), Variable30.StateSlots, 124);
	TestTrue(TEXT("spaced by the depth over the slots"), FMath::IsNearlyEqual(Variable30.CaptureSpacingSeconds, 1.0 / 124.0, 1e-9));
	TestEqual(TEXT("the remote input rings take twice the step depth"), Variable30.RemoteInputRecords, 62);
	TestEqual(TEXT("and the input lead is the step depth"), Variable30.MaxInputFrameLead, static_cast<int64>(31));
	TestEqual(TEXT("the cap is what the cvar says"), Variable30.MaxStateCaptures, 128);

	const FCadenceHistoryBudget Variable60 = FCadenceHistoryBudget::Compute(Step60, true, 1.0);
	TestEqual(TEXT("one second of 60 Hz steps is 61 step records"), Variable60.StepRecords, 61);
	TestEqual(TEXT("244 captures are capped at 128"), Variable60.StateSlots, 128);
	TestTrue(TEXT("and the capped captures spread out to keep covering the depth"), FMath::IsNearlyEqual(Variable60.CaptureSpacingSeconds, 1.0 / 128.0, 1e-9));
	TestEqual(TEXT("the frame records do not follow the step"), Variable60.FrameRecords, 241);

	const FCadenceHistoryBudget Fixed30 = FCadenceHistoryBudget::Compute(Step30, /*bVariableFrame*/ false, 1.0);
	TestEqual(TEXT("the fixed tick captures every step"), Fixed30.StateSlots, 31);
	TestEqual(TEXT("with no spacing"), Fixed30.CaptureSpacingSeconds, 0.0);
	TestEqual(TEXT("and its frame records are the steps"), Fixed30.FrameRecords, 31);

	const FCadenceHistoryBudget Fixed30Deep = FCadenceHistoryBudget::Compute(Step30, false, 5.0);
	TestEqual(TEXT("five seconds of 30 Hz steps is 151 step records"), Fixed30Deep.StepRecords, 151);
	TestEqual(TEXT("the fixed tick's captures stop at the cap"), Fixed30Deep.StateSlots, 128);
	TestEqual(TEXT("while its frame records keep the depth"), Fixed30Deep.FrameRecords, 151);

	const FCadenceHistoryBudget Variable30Deep = FCadenceHistoryBudget::Compute(Step30, true, 2.0);
	TestEqual(TEXT("two seconds at 240 fps clamp to the ring ceiling"), Variable30Deep.FrameRecords, HistoryFrames);
	TestEqual(TEXT("61 steps times four captures cap at 128"), Variable30Deep.StateSlots, 128);
	TestTrue(TEXT("spaced to cover the two seconds"), FMath::IsNearlyEqual(Variable30Deep.CaptureSpacingSeconds, 2.0 / 128.0, 1e-9));

	const FScopedIntCVar HighCap(TEXT("cadence.History.MaxStateCaptures"), 1000);
	const FCadenceHistoryBudget Ceiling = FCadenceHistoryBudget::Compute(Step60, true, 2.0);
	TestEqual(TEXT("a cap above the ring ceiling is the ceiling"), Ceiling.MaxStateCaptures, HistoryFrames);
	TestEqual(TEXT("so 121 steps times four captures stop at 256"), Ceiling.StateSlots, HistoryFrames);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
