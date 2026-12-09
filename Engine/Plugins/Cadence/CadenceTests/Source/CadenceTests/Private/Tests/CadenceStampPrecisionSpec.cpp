// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestWorlds.h"

#include "Cadence/CadenceSubsystem.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

/** cadence.VariableFrame.StampFractionBits: how finely a stamp records the instant within a physics step. */
BEGIN_DEFINE_SPEC(FCadenceStampPrecisionSpec, "Cadence.Tests.VariableFrame.StampPrecision", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;

	/** Makes the worlds and waits for Cadence on the server, which latches the precision; false (with an error) if not. */
	bool SetUpEngaged();

	/** The fraction a stamp of Fraction decodes back to. */
	static double RoundTrip(double Fraction);
END_DEFINE_SPEC(FCadenceStampPrecisionSpec)

bool FCadenceStampPrecisionSpec::SetUpEngaged()
{
	if (!Fixture.SetUp(*this, UE::Cadence::Tests::FFixtureOptions()))
	{
		return false;
	}
	if (!Fixture.TickUntil([this]() { return UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World) != nullptr; }, 300))
	{
		AddError(TEXT("Cadence didn't engage on the server within 300 ticks"));
		return false;
	}
	return true;
}

double FCadenceStampPrecisionSpec::RoundTrip(double Fraction)
{
	int64 Step = 0;
	double Decoded = 0.0;
	UCadenceSubsystem::DecodeStamp(UCadenceSubsystem::EncodeStamp(42, Fraction), Step, Decoded);
	return Decoded;
}

void FCadenceStampPrecisionSpec::Define()
{
	AfterEach([this]() { Fixture.TearDown(); });

	It("keeps an instant to 1/1024 of a step with 10 bits", [this]()
	{
		Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.StampFractionBits"), 10);
		if (!SetUpEngaged())
		{
			return;
		}
		const double Fraction = 513.0 / 1024.0;
		TestEqual(TEXT("The fraction to 1/1024 of a step (the default rounds it to a half)"), RoundTrip(Fraction), Fraction, 1e-9);
	});

	/** Runs after the 10-bit case: the precision is latched per engage, so this puts the default back for the specs that follow. */
	It("rounds to the default precision again once a world engages without the cvar", [this]()
	{
		if (!SetUpEngaged())
		{
			return;
		}
		/** The expectation follows the latched default rather than naming it, so a new default keeps the case honest. */
		const int32 Bits = UCadenceSubsystem::GetStampFractionBits();
		TestNotEqual(TEXT("The default is not the 10 bits of the case before"), Bits, 10);
		const double Scale = static_cast<double>(int64(1) << Bits);
		TestEqual(FString::Printf(TEXT("The fraction to 1/%d of a step"), static_cast<int32>(Scale)), RoundTrip(513.0 / 1024.0), FMath::FloorToDouble(513.0 / 1024.0 * Scale) / Scale, 1e-9);
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
