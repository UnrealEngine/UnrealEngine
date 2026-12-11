// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestWorlds.h"

#include "Cadence/CadenceClientManager.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

/** The server's config names its stamp precision and its sub-step input switch, and a client runs both as the server does. */
BEGIN_DEFINE_SPEC(FCadenceServerConfigSpec, "Cadence.Tests.VariableFrame.ServerConfig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;

	/** Makes the worlds and waits for Cadence on the server and the client, under the variable frame; false (with an error) if not. */
	bool SetUpEngaged();
	/** Hands the client a server config with these two values; the rest is what it runs under. */
	void HandClientConfig(int32 StampFractionBits, bool bSubStepInput);
END_DEFINE_SPEC(FCadenceServerConfigSpec)

bool FCadenceServerConfigSpec::SetUpEngaged()
{
	if (!Fixture.SetUp(*this, UE::Cadence::Tests::FFixtureOptions()))
	{
		return false;
	}
	const bool bEngaged = Fixture.TickUntil([this]()
	{
		return UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World) != nullptr && UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World) != nullptr;
	}, 300);
	if (!bEngaged)
	{
		AddError(TEXT("Cadence didn't engage on the server and the client within 300 ticks"));
		return false;
	}
	return TestTrue(TEXT("the worlds run the variable frame"), UCadenceSubsystem::IsVariableFrame(Fixture.ServerContext.World));
}

void FCadenceServerConfigSpec::HandClientConfig(int32 StampFractionBits, bool bSubStepInput)
{
	/** UCadenceSubsystem::VariableFrameAnnouncedStep, which is private. */
	static constexpr double VariableFrameAnnouncement = -1.0;
	UCadenceSubsystem* Client = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
	Client->ReceiveServerConfig(UE::Cadence::ProtocolVersion, VariableFrameAnnouncement, Client->GetHistoryBudget().DepthSeconds, 0, StampFractionBits, bSubStepInput);
}

void FCadenceServerConfigSpec::Define()
{
	AfterEach([this]() { Fixture.TearDown(); });

	It("a client whose process already stamps with another precision refuses the server's config", [this]()
	{
		if (!SetUpEngaged())
		{
			return;
		}
		const int32 Latched = UCadenceSubsystem::GetStampFractionBits();
		AddExpectedMessagePlain(TEXT("The server stamps with"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		HandClientConfig((Latched > 6) ? Latched - 1 : Latched + 1, UCadenceSubsystem::IsSubStepInputEnabled());
		Fixture.Tick(4);
		TestFalse(TEXT("the client stopped running Cadence"), UCadenceSubsystem::IsRunning(Fixture.ClientContext.World));
		TestTrue(TEXT("the server still runs it"), UCadenceSubsystem::IsRunning(Fixture.ServerContext.World));
		TestEqual(TEXT("and the process still stamps with the precision it latched"), UCadenceSubsystem::GetStampFractionBits(), Latched);
	});

	It("a client runs the server's sub-step input switch in place of its own cvar, and its own again once it stops", [this]()
	{
		if (!SetUpEngaged())
		{
			return;
		}
		const bool bOwn = UCadenceSubsystem::IsSubStepInputEnabled();
		HandClientConfig(UCadenceSubsystem::GetStampFractionBits(), !bOwn);
		Fixture.Tick(2);
		TestTrue(TEXT("the client runs Cadence again within 300 ticks"), Fixture.TickUntil([this]() { return UCadenceSubsystem::IsRunning(Fixture.ClientContext.World); }, 300));
		TestEqual(TEXT("on the server's switch"), UCadenceSubsystem::IsSubStepInputEnabled(), !bOwn);

		AddExpectedMessagePlain(TEXT("but this client has cadence.Enable 0"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		Fixture.CVars.SetInt(TEXT("cadence.Enable"), 0);
		TestTrue(TEXT("with cadence.Enable 0 the client stops within 300 ticks"), Fixture.TickUntil([this]() { return !UCadenceSubsystem::IsRunning(Fixture.ClientContext.World); }, 300));
		TestEqual(TEXT("and the process reads its own cvar again"), UCadenceSubsystem::IsSubStepInputEnabled(), bOwn);
	});

	It("a client on the server's switch re-engages once when the server returns to the client's own value", [this]()
	{
		if (!SetUpEngaged())
		{
			return;
		}
		const bool bOwn = UCadenceSubsystem::IsSubStepInputEnabled();
		const int32 Bits = UCadenceSubsystem::GetStampFractionBits();
		HandClientConfig(Bits, !bOwn);
		Fixture.Tick(2);
		const bool bFollows = Fixture.TickUntil([this]() { return UCadenceSubsystem::IsRunning(Fixture.ClientContext.World); }, 300) && UCadenceSubsystem::IsSubStepInputEnabled() == !bOwn;
		if (!TestTrue(TEXT("the client runs on the server's switch within 300 ticks"), bFollows))
		{
			return;
		}
		/** The in-process server announces the switch it now reads too; that lands before the server's value changes again. */
		Fixture.Tick(10);

		UCadenceSubsystem* Client = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
		/** Counted by the hook below, shared with it. */
		const TSharedRef<int32> NumStops = MakeShared<int32>(0);
		const FDelegateHandle Handle = Client->OnEngagementChanged().AddLambda([NumStops](bool bRunning) { *NumStops += bRunning ? 0 : 1; });
		HandClientConfig(Bits, bOwn);
		Fixture.Tick(2);
		const bool bRunsAgain = Fixture.TickUntil([this]() { return UCadenceSubsystem::IsRunning(Fixture.ClientContext.World); }, 300);
		Fixture.Tick(30);
		Client->OnEngagementChanged().Remove(Handle);
		TestTrue(TEXT("the client runs Cadence again within 300 ticks"), bRunsAgain);
		TestEqual(TEXT("after it stopped once: the switch did not change under a running history"), *NumStops, 1);
		TestEqual(TEXT("and the process reads its own cvar again"), UCadenceSubsystem::IsSubStepInputEnabled(), bOwn);
	});

	It("a config that names what the client already runs changes nothing", [this]()
	{
		if (!SetUpEngaged())
		{
			return;
		}
		HandClientConfig(UCadenceSubsystem::GetStampFractionBits(), UCadenceSubsystem::IsSubStepInputEnabled());
		Fixture.Tick(4);
		TestTrue(TEXT("the client still runs Cadence"), UCadenceSubsystem::IsRunning(Fixture.ClientContext.World));
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
