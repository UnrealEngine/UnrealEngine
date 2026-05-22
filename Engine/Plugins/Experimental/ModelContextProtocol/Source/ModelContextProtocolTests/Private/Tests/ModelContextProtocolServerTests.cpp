// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolServerAccessor.h"

#include "HttpResultCallback.h"
#include "HttpServerResponse.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// ---------------------------------------------------------------------------
// FModelContextProtocolServerScheduleToolsListChangedBroadcastTests
//
// Regression coverage for `ScheduleToolsListChangedBroadcast` deferring its SSE
// write to the next `Tick`, so that callers on the stack of an in-flight tool
// handler cannot reenter the HTTP connection state machine mid-write.
// ---------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FModelContextProtocolServerScheduleToolsListChangedBroadcastTests, "AI.ModelContextProtocol.Server.ScheduleToolsListChangedBroadcast", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolServerScheduleToolsListChangedBroadcastTests)

void FModelContextProtocolServerScheduleToolsListChangedBroadcastTests::Define()
{
	using namespace UE::ModelContextProtocol;

	It("must not invoke EventStreamWrite synchronously; the write must happen on the next Tick", [this]()
	{
		FModelContextProtocolServer Server;

		int32 SyncWrites = 0;
		int32 TickedWrites = 0;
		bool bTickPhase = false;

		FHttpResultCallback Spy = [&](TUniquePtr<FHttpServerResponse>&& Response)
		{
			if (bTickPhase) { ++TickedWrites; } else { ++SyncWrites; }
		};

		FServerAccessor::AddInitializedSessionWithEventStream(Server, Spy);

		Server.ScheduleToolsListChangedBroadcast();
		TestEqual("No synchronous write from ScheduleToolsListChangedBroadcast", SyncWrites, 0);
		TestEqual("No ticked write yet", TickedWrites, 0);

		bTickPhase = true;
		FServerAccessor::Tick(Server, 0.016f);
		TestEqual("Synchronous count unchanged after Tick", SyncWrites, 0);
		TestEqual("Ticked write delivered exactly once", TickedWrites, 1);

		// Subsequent ticks must not redeliver the broadcast.
		FServerAccessor::Tick(Server, 0.016f);
		TestEqual("No additional ticked writes from idle ticks", TickedWrites, 1);
	});

	It("must drain the schedule flag on Tick even when there are no sessions", [this]()
	{
		FModelContextProtocolServer Server;

		Server.ScheduleToolsListChangedBroadcast();
		TestTrue("Flag is set after scheduling", FServerAccessor::IsBroadcastScheduled(Server));

		FServerAccessor::Tick(Server, 0.016f);
		TestFalse("Flag is cleared after Tick with no sessions", FServerAccessor::IsBroadcastScheduled(Server));
	});
}

#endif
