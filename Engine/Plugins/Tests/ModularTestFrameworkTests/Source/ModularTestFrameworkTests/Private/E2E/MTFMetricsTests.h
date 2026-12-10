// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2EAcceptanceTests.h"
#include "ModularTest.h"

#include "E2E/MTFOpRegistry.h"

#include "MTFMetricsTests.generated.h"

// Worker side op that records one value into each kind of metric.
UCLASS()
class UMTFMetrics_ServerOps : public UMTFServerOpHandler
{
	GENERATED_BODY()

public:
	// Adds Delta to the counter, records Candidate into the max metric and sets the last-value metric to Candidate. False when the worker refuses a record.
	UFUNCTION()
	bool RecordMetrics(double Delta, double Candidate);

	// Adds Delta to the counter from a thread pool task 0.2 s after the op returns, so the op reply does not carry it. True when the task is started.
	UFUNCTION()
	bool RecordMetricOffThread(double Delta);

private:
	bool RecordMetrics_Impl(double Delta, double Candidate);
	bool RecordMetricOffThread_Impl(double Delta);
};

// Aggregation of one metric set by kind.
UCLASS()
class UMTFMetrics_Set_Aggregation : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Kind conflicts, merging entries and the sorted entry order.
UCLASS()
class UMTFMetrics_Set_MergeAndOrder : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// The worker record functions and the controller read functions in one process.
UCLASS()
class UMTFMetrics_Registry_RecordAndRead : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Values of one test are gone after the test-end reset.
UCLASS()
class UMTFMetrics_Reset_BetweenTests : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Text of the metrics line.
UCLASS()
class UMTFMetrics_Summary_Text : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// The metrics line comes right after the op stats line, and each appears alone when the other has nothing.
UCLASS()
class UMTFMetrics_Summary_Placement : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Pushed snapshots of several workers combine by kind; replays and older snapshots are ignored.
UCLASS()
class UMTFMetrics_Store_CombinesWorkers : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Last-value metrics take the value with the newest update time, whichever worker it came from or was heard from last.
UCLASS()
class UMTFMetrics_Store_LastByUpdateSeconds : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A name hashes the same in any case.
UCLASS()
class UMTFMetrics_Schema_NameCase : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFMetrics_KillSwitch_Off : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// E2E test. It needs a real worker, so it pins the MultiProcess backend.
UCLASS()
class UMTFMetrics_E2E_WorkerToController : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// Two tests of one suite run on the same worker. The first records metric values; the second must not see them.
// The second is skipped when the first did not run before it (a filter or another order).
UCLASS()
class UMTFMetrics_E2E_LeakPair1Write : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFMetrics_E2E_LeakPair2Read : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// The metrics channel is dirty-only: no push while nothing is recorded, a push for a value recorded off the game thread.
UCLASS()
class UMTFMetrics_E2E_PushOnlyAfterRecord : public UMTFAcc_MultiProcessTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
