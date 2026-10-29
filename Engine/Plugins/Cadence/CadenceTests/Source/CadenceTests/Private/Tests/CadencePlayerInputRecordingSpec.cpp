// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadencePlayerInput.h"
#include "CadenceTestWorlds.h"

#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

/** CadenceInput.RecordOnlyWhileActive: a game whose player input class derives from UCadencePlayerInput records only while Cadence runs. */
BEGIN_DEFINE_SPEC(FCadencePlayerInputRecordingSpec, "Cadence.Tests.PlayerInputRecording", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;

	/** True when the client's player input holds at least one frame record; an input tick with no events still records an empty frame. */
	bool ClientHasRecord() const
	{
		const APlayerController* PlayerController = Fixture.ClientContext.World ? Fixture.ClientContext.World->GetFirstPlayerController() : nullptr;
		const UCadencePlayerInput* PlayerInput = PlayerController ? Cast<UCadencePlayerInput>(PlayerController->PlayerInput) : nullptr;
		uint64 OldestFrame = 0;
		uint64 NewestFrame = 0;
		return PlayerInput != nullptr && PlayerInput->GetRecordedFrameRange(OldestFrame, NewestFrame);
	}
END_DEFINE_SPEC(FCadencePlayerInputRecordingSpec)

void FCadencePlayerInputRecordingSpec::Define()
{
	BeforeEach([this]()
	{
		// Each case turns Cadence off under a server that runs it, and the client logs that as an error.
		AddExpectedMessagePlain(TEXT("this client has cadence.Enable 0"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
	});

	AfterEach([this]()
	{
		Fixture.TearDown();
	});

	It("records while Cadence runs, then drops the record and records nothing once Cadence stops", [this]()
	{
		if (!Fixture.SetUp(*this, UE::Cadence::Tests::FFixtureOptions()))
		{
			return;
		}
		const bool bRecording = Fixture.TickUntil([this]() { return UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World) != nullptr && ClientHasRecord(); }, 300);
		if (!TestTrue(TEXT("The client's player input records while Cadence runs"), bRecording))
		{
			return;
		}

		Fixture.CVars.SetInt(TEXT("cadence.Enable"), 0);
		const bool bStopped = Fixture.TickUntil([this]() { return UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World) == nullptr; }, 60);
		if (!TestTrue(TEXT("Cadence stops on the client"), bStopped))
		{
			return;
		}
		Fixture.Tick(10);
		TestFalse(TEXT("The record is dropped and nothing new is recorded"), ClientHasRecord());
	});

	for (const bool bRecordOnlyWhileActive : { true, false })
	{
		It(bRecordOnlyWhileActive
			? TEXT("records nothing while Cadence does not run")
			: TEXT("with CadenceInput.RecordOnlyWhileActive 0, records while Cadence does not run, as before the gate"),
			[this, bRecordOnlyWhileActive]()
		{
			if (!Fixture.SetUp(*this, UE::Cadence::Tests::FFixtureOptions()))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.Enable"), 0);
			Fixture.CVars.SetInt(TEXT("CadenceInput.RecordOnlyWhileActive"), bRecordOnlyWhileActive ? 1 : 0);
			Fixture.Tick(30);
			TestNull(TEXT("Cadence does not run on the client"), UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World));
			TestEqual(TEXT("The client's player input records"), ClientHasRecord(), !bRecordOnlyWhileActive);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
