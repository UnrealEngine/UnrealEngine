// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2E/MTFOpRegistry.h"
#include "ModularTest.h"
#include "Templates/UniquePtr.h"

#include "MTFRemoteOpCallsTests.generated.h"

// Fake op handlers for the remote op call tests. Their ops are called directly, so they are not UFUNCTIONs. They note that they ran in EventLog, when set.
UCLASS()
class UMTFRemoteOpCalls_FakeServerOps : public UMTFServerOpHandler
{
	GENERATED_BODY()

public:
	int32 Add(int32 A, int32 B);
	void SetOut(int32& OutValue);
	int32 TakeOwned(TUniquePtr<int32> Value);
	int32 SleepThenReturn(double Seconds);

	// 100 + Offset
	int32 Describe(int32 Offset);

	// Notes "<OpsName>.Mark" and keeps Value
	void Mark(int32 Value);

	TArray<FString>* EventLog = nullptr;
	FString OpsName;
	int32 LastMarked = INDEX_NONE;
};

UCLASS()
class UMTFRemoteOpCalls_FakeClientOps : public UMTFClientOpHandler
{
	GENERATED_BODY()

public:
	// 200 + Offset
	int32 Describe(int32 Offset);

	// Notes "<OpsName>.Mark" and keeps Value
	void Mark(int32 Value);

	TArray<FString>* EventLog = nullptr;
	FString OpsName;
	int32 LastMarked = INDEX_NONE;
};

// A Change call drops the cached remote state before the op runs, a Query call does not.
UCLASS()
class UMTFRemoteOpCalls_ChangeDropsCache : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Without ops: the default result and no counting, but a Change call still drops the cache.
UCLASS()
class UMTFRemoteOpCalls_NullOps : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// One call is one CountOpCall and one NoteOpCall with the ops class (a named scope notes its name), and the result and the arguments pass through.
UCLASS()
class UMTFRemoteOpCalls_CountsOneCall : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A call over OpStallSeconds reports one stall with its ops class, a fast one does not. Takes about 1.1 s.
UCLASS()
class UMTFRemoteOpCalls_Stall : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// TMTFRemoteOps resolves the ops by class once and keeps them weakly, the test client's ops are client 0, the others' are not kept.
UCLASS()
class UMTFRemoteOpCalls_OpsResolution : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// CallOnSide picks the side, CallOnBoth calls both, CallOnClients calls the test client with Type and the others as a Query.
UCLASS()
class UMTFRemoteOpCalls_SideCalls : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// FMTFOpCallCounts::Describe lists the most called names first, only the top ones, in the summary text format.
UCLASS()
class UMTFRemoteOpCalls_DescribeCounts : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};
