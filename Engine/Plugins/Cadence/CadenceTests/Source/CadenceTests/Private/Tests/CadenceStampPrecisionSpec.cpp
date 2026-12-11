// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestWorlds.h"

#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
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

	It("a server world warns, then stops running Cadence, before its stamps leave their range", [this]()
	{
		if (!TestNotNull(TEXT("cadence.Debug.StampRangeBits exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Debug.StampRangeBits"))) || !SetUpEngaged())
		{
			return;
		}
		UWorld* ServerWorld = Fixture.ServerContext.World;
		const UCadenceSubsystem* Running = UCadenceSubsystem::IsVariableFrame(ServerWorld) ? UCadenceSubsystem::GetActiveFor(ServerWorld) : nullptr;
		if (Running == nullptr)
		{
			AddError(TEXT("the server world does not run the variable frame"));
			return;
		}

		/** A range the world's clock leaves within this spec: at least twice the stamp it has now, so the warning is still ahead, and 512 steps wide, so the sixteen steps the stop keeps clear come after the warning. */
		const uint64 Stamp = FMath::Max<uint64>(Running->GetPhysicsStateFrame(), 1);
		const int32 RangeBits = FMath::Clamp(FMath::Max(static_cast<int32>(FMath::CeilLogTwo64(Stamp)) + 1, UCadenceSubsystem::GetStampFractionBits() + 9), 12, 31);
		const uint64 Range = uint64(1) << RangeBits;
		if (!TestTrue(TEXT("the client runs Cadence too within 300 ticks"), Fixture.TickUntil([this]() { return UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World) != nullptr; }, 300)))
		{
			return;
		}
		AddExpectedMessagePlain(TEXT("have used 90 percent of their range"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessagePlain(TEXT("Cadence stops in this world"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		Fixture.CVars.SetInt(TEXT("cadence.Debug.StampRangeBits"), RangeBits);

		uint64 LastRunningStamp = Stamp;
		const bool bStopped = Fixture.TickUntil([this, &LastRunningStamp]()
		{
			const UCadenceSubsystem* Cadence = UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World);
			LastRunningStamp = Cadence ? Cadence->GetPhysicsStateFrame() : LastRunningStamp;
			return Cadence == nullptr;
		}, 20000);
		TestTrue(FString::Printf(TEXT("the server world stopped running Cadence (range %llu, last stamp while running %llu)"), Range, LastRunningStamp), bStopped);
		TestTrue(FString::Printf(TEXT("before a stamp left the range (range %llu, last stamp while running %llu)"), Range, LastRunningStamp), LastRunningStamp < Range);
		const UCadenceSubsystem* ServerCadence = ServerWorld->GetSubsystem<UCadenceSubsystem>();
		TestTrue(TEXT("as a veto that names the range"), ServerCadence != nullptr && ServerCadence->IsEngagementVetoed() && ServerCadence->GetEngagementVetoReason().Contains(TEXT("range")));
		TestTrue(TEXT("and its client follows within 300 ticks"), Fixture.TickUntil([this]() { return UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World) == nullptr; }, 300));
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
