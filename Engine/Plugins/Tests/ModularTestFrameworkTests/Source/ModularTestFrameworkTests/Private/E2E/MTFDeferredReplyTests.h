// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2EAcceptanceTests.h"
#include "ModularTest.h"

#include "E2E/MTFOpRegistry.h"

#include "MTFDeferredReplyTests.generated.h"

// Worker side ops that hold their reply with DeferReplyUntil or report the worker frame.
UCLASS()
class UMTFDeferred_ServerOps : public UMTFServerOpHandler
{
	GENERATED_BODY()

public:
	// Returns the worker frame the body ran at; the reply is held until Frames more frames passed.
	UFUNCTION()
	int64 DeferFrames(int32 Frames);

	// Holds the reply until Seconds passed.
	UFUNCTION()
	bool DeferSeconds(double Seconds);

	// Holds the reply with a predicate that never holds, for TimeoutSeconds.
	UFUNCTION()
	bool DeferNever(double TimeoutSeconds);

	// Returns the worker frame the body ran at.
	UFUNCTION()
	int64 ReportFrame();

	// Registers a state channel whose state holds the worker frame and the marker, filled when a reply is built.
	UFUNCTION()
	bool BeginMarkerChannel(FName Channel);

	UFUNCTION()
	bool EndMarkerChannel(FName Channel);

	// Sets the marker to -1, holds the reply Frames frames, and sets the marker to the worker frame in the frame the wait ends. Returns the worker frame the body ran at.
	UFUNCTION()
	int64 DeferMarkFrames(int32 Frames);

	// Like BeginMarkerChannel, but the channel also pushes every worker frame.
	UFUNCTION()
	bool BeginEveryFrameMarkerChannel(FName Channel);

private:
	int64 DeferFrames_Impl(int32 Frames);
	bool DeferSeconds_Impl(double Seconds);
	bool DeferNever_Impl(double TimeoutSeconds);
	int64 ReportFrame_Impl();
	bool BeginMarkerChannel_Impl(FName Channel);
	bool EndMarkerChannel_Impl(FName Channel);
	int64 DeferMarkFrames_Impl(int32 Frames);
	bool BeginEveryFrameMarkerChannel_Impl(FName Channel);
};

// Unit tests of the pending reply and schedule queue (no workers, no engine loop).
UCLASS()
class UMTFDeferred_Queue_RepliesWhenPredicateHolds : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Queue_TimeoutFrames : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Queue_TimeoutSeconds : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Queue_FailuresMerged : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Queue_ResetDropsPending : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Queue_SecondDeferInOpFails : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Schedule_TargetFrames : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Schedule_PastFrameRunsNow : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Schedule_KeepsDispatchOrder : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Schedule_ScopeStampsDispatch : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_KillSwitch_Off : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_InProcessWaiter : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Queue_PredicateAddsPending : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Schedule_BodyKeepsPostLoadGuard : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Schedule_AckedBodyFlag : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Wire_AckSecondsForFrameWaits : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Env_WorkerRepeatTimeout : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Wire_ResendSkippedWhenDeferred : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_Wire_DeferFieldsRoundTrip : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// E2E tests. They need real workers, so they pin the MultiProcess backend.
UCLASS()
class UMTFDeferred_E2E_ReplyAfterFrames : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_TimeoutReported : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_LongerThanResendInterval : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_ScheduleFrames : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_ReplyCarriesStateAtCompletion : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// InProcess has no wire: the same ops block the controller while the worlds tick.
UCLASS()
class UMTFDeferred_E2E_InProcessParity : public UMTFAcc_InProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// Worker-side TickUntilInline (repeat until true), MTF.E2E.WorkerSideTickUntil.
UCLASS()
class UMTFDeferred_RepeatUntilTrue_Register : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_RepeatUntilTrue_Repeats : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_RepeatUntilTrue_ControllerSide : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFDeferred_E2E_WorkerSideTickUntil : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_WorkerSideTickUntilRepeats : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_WorkerSideTickUntilTimeout : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_TickUntilPollsWhenOff : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFDeferred_E2E_InProcessTickUntil : public UMTFAcc_InProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// The worker's deferred reply and the push of the same frame: one WorkerFrame, the push sees the state the completed wait left, nothing dropped.
UCLASS()
class UMTFDeferred_E2E_ReplyAndPushShareFrame : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// The InProcess twin of UMTFDeferred_E2E_ReplyAndPushShareFrame, without the wire message numbers: the reply snapshot taken after the wait and the frame push of the completion frame share one WorkerFrame.
UCLASS()
class UMTFDeferred_IP_ReplyAndPushShareFrame : public UMTFAcc_InProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// A last-eval-only wait keeps the op body's failures and replaces the earlier evaluations'.
UCLASS()
class UMTFDeferred_Queue_LastEvalKeepsBodyFailures : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A wait whose predicate fails every frame keeps the body's failures, one count line and the latest evaluation's, not one copy per frame.
UCLASS()
class UMTFDeferred_Queue_EvalFailuresCapped : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A repeat run that fails to execute completes the reply as failed, not as true.
UCLASS()
class UMTFDeferred_Queue_RepeatRunErrorFailsReply : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A DeferReplyUntil with no cap of its own ends at the deadline the controller stamped on the dispatch; its own cap wins.
UCLASS()
class UMTFDeferred_Wire_ResolveDeferTimeout : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A worker repeat run that fails to execute fails the reply at once, flagged bRepeatRunFailed, not as a timeout.
UCLASS()
class UMTFDeferred_E2E_RepeatRunErrorFailsFast : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// MultiProcess twin of UMTFStatePush_IP_UncappedWaitEndsAtDeadline: a worker wait with no cap of its own ends at the controller's test deadline.
UCLASS()
class UMTFDeferred_E2E_UncappedWaitEndsAtDeadline : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// Test end fails a deferred op the worker still holds, so its extra wait does not stretch the next test's op waits.
UCLASS()
class UMTFDeferred_E2E_TestEndDropsDeferredRecord : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// A local wait (DeferReplyUntil or an op frame schedule) inside a state channel fill is refused: it logs an error and does not wait.
UCLASS()
class UMTFDeferred_LocalWait_RefusedInStateFill : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// An op frame schedule wait marks itself: a local wait inside it is refused, and a nested schedule runs its ops at once.
UCLASS()
class UMTFDeferred_LocalWait_FrameWaitIsGuarded : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A test that ended with no time left for the worker reset ops sends them when the next test starts, before its first op.
UCLASS()
class UMTFDeferred_E2E_SpentDeadlineResetRunsAtNextStart : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
