// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Features/IModularFeatures.h"
#include "IO/IoHash.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ConfigCacheIni.h"
#include "Virtualization/VirtualizationSystem.h"
#include "IVirtualizationBackend.h"
#include "VirtualizationManager.h"

namespace UE::Virtualization
{

namespace
{

// What a test backend does, read by its config entry name.
struct FQueryBehaviour
{
	TSet<FIoHash> Held;
	bool bFailExists = false;
	bool bFailConnect = false;
};

TMap<FString, FQueryBehaviour>& BehaviourTable()
{
	static TMap<FString, FQueryBehaviour> Table;
	return Table;
}

class FQueryTestBackend : public IVirtualizationBackend
{
public:
	FQueryTestBackend(FStringView ConfigName, FStringView DebugName, EOperations Operations)
		: IVirtualizationBackend(ConfigName, DebugName, Operations)
	{
	}

private:
	virtual bool Initialize(const FString& ConfigEntry) override { return true; }

	virtual EConnectionStatus OnConnect() override
	{
		const FQueryBehaviour* Row = BehaviourTable().Find(GetConfigName());
		return Row && !Row->bFailConnect ? EConnectionStatus::Connected : EConnectionStatus::Error;
	}

	virtual bool PushData(TArrayView<FPushRequest> Requests, EPushFlags Flags) override { return false; }
	virtual bool PullData(TArrayView<FPullRequest> Requests, EPullFlags Flags, FText& OutErrors) override { return false; }

	virtual bool DoesPayloadExist(const FIoHash& Id) override
	{
		const FQueryBehaviour* Row = BehaviourTable().Find(GetConfigName());
		return Row && Row->Held.Contains(Id);
	}

	virtual bool DoPayloadsExist(TArrayView<const FIoHash> PayloadIds, TArray<bool>& OutResults) override
	{
		const FQueryBehaviour* Row = BehaviourTable().Find(GetConfigName());
		if (!Row || Row->bFailExists)
		{
			return false;
		}
		return IVirtualizationBackend::DoPayloadsExist(PayloadIds, OutResults);
	}
};

// Stands for Perforce.
class FQueryTestPushPullBackend final : public FQueryTestBackend
{
public:
	FQueryTestPushPullBackend(FStringView ProjectName, FStringView ConfigName, FStringView DebugName)
		: FQueryTestBackend(ConfigName, DebugName, EOperations::Push | EOperations::Pull)
	{
	}
};

// Stands for Lore.
class FQueryTestPullOnlyBackend final : public FQueryTestBackend
{
public:
	FQueryTestPullOnlyBackend(FStringView ProjectName, FStringView ConfigName, FStringView DebugName)
		: FQueryTestBackend(ConfigName, DebugName, EOperations::Pull)
	{
	}
};

UE_REGISTER_VIRTUALIZATION_BACKEND_FACTORY(FQueryTestPushPullBackend, QueryTestPushPull);
UE_REGISTER_VIRTUALIZATION_BACKEND_FACTORY(FQueryTestPullOnlyBackend, QueryTestPullOnly);

struct FBackendRow
{
	FString Name;
	bool bPullOnly = false;
	bool bReadOnly = false;
	TArray<int32> Held; // Indices into the three query ids
	bool bFailExists = false;
	bool bFailConnect = false;
};

struct FQueryCase
{
	TArray<FBackendRow> Persistent;
	TArray<FBackendRow> Cache;
	EStorageType StorageType = EStorageType::Persistent;
	EQueryResult ExpectedResult = EQueryResult::Success;
	TArray<EPayloadStatus> ExpectedStatuses; // Checked only on success
};

FBackendRow PushPull(const TCHAR* Name, TArray<int32> Held)
{
	FBackendRow Row;
	Row.Name = Name;
	Row.Held = MoveTemp(Held);
	return Row;
}

FBackendRow PullOnly(const TCHAR* Name, TArray<int32> Held)
{
	FBackendRow Row = PushPull(Name, MoveTemp(Held));
	Row.bPullOnly = true;
	return Row;
}

FString MakeHierarchy(const TArray<FBackendRow>& Rows)
{
	FString Out = TEXT("(");
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		Out += FString::Printf(TEXT("%sEntry=%s"), Index ? TEXT(", ") : TEXT(""), *Rows[Index].Name);
	}
	return Out + TEXT(")");
}

bool RunQueryCase(FAutomationTestBase& Test, const FQueryCase& Case)
{
	// A graph named on the command line replaces the graph of this test, and the manager then stops the process.
	FString CmdLineGraph;
	if (FParse::Value(FCommandLine::Get(), TEXT("-VABackendGraph="), CmdLineGraph)
		|| FParse::Value(FCommandLine::Get(), TEXT("-VA-BackendGraph="), CmdLineGraph))
	{
		Test.AddInfo(TEXT("A backend graph is set on the command line, skipping"));
		return true;
	}

	const FIoHash Ids[] = { FIoHash::HashBuffer("query-a", 7), FIoHash::HashBuffer("query-b", 7), FIoHash::HashBuffer("query-c", 7) };

	FConfigFile ConfigFile;
	ConfigFile.SetString(TEXT("Core.VirtualizationModule"), TEXT("BackendGraph"), TEXT("QueryTestGraph"));

	TMap<FString, FQueryBehaviour>& Table = BehaviourTable();
	Table.Reset();

	auto AddHierarchy = [&](const TCHAR* Key, const TArray<FBackendRow>& Rows)
	{
		if (Rows.IsEmpty())
		{
			return;
		}
		ConfigFile.SetString(TEXT("QueryTestGraph"), Key, *MakeHierarchy(Rows));
		for (const FBackendRow& Row : Rows)
		{
			FQueryBehaviour& Behaviour = Table.Add(Row.Name);
			for (int32 Held : Row.Held)
			{
				Behaviour.Held.Add(Ids[Held]);
			}
			Behaviour.bFailExists = Row.bFailExists;
			Behaviour.bFailConnect = Row.bFailConnect;

			ConfigFile.SetString(TEXT("QueryTestGraph"), *Row.Name,
				*FString::Printf(TEXT("(Type=%s%s)"), Row.bPullOnly ? TEXT("QueryTestPullOnly") : TEXT("QueryTestPushPull"),
					Row.bReadOnly ? TEXT(", ReadOnly=true") : TEXT("")));
		}
	};
	AddHierarchy(TEXT("CacheStorageHierarchy"), Case.Cache);
	AddHierarchy(TEXT("PersistentStorageHierarchy"), Case.Persistent);

	bool bPassed = false;
	{
		FVirtualizationManager Manager;
		IVirtualizationSystem& System = Manager;
		System.Initialize(FInitParams(TEXT("Test"), ConfigFile));

		TArray<EPayloadStatus> Statuses;
		const EQueryResult Result = System.QueryPayloadStatuses(Ids, Case.StorageType, Statuses);

		bPassed = Test.TestEqual(TEXT("Query result"), Result, Case.ExpectedResult);
		if (Case.ExpectedResult == EQueryResult::Success)
		{
			bPassed &= Test.TestEqual(TEXT("Status count"), Statuses.Num(), Case.ExpectedStatuses.Num());
			for (int32 Index = 0; Index < Statuses.Num() && Index < Case.ExpectedStatuses.Num(); ++Index)
			{
				bPassed &= Test.TestEqual(*FString::Printf(TEXT("Status %d"), Index), Statuses[Index], Case.ExpectedStatuses[Index]);
			}
		}
	}

	Table.Reset();
	return bPassed;
}

#define QUERY_CASE(CaseName) \
	static FQueryCase Make##CaseName##Case(); \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(F##CaseName##QueryTest, "System.Virtualization.Manager.Query." #CaseName, \
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter) \
	bool F##CaseName##QueryTest::RunTest(const FString& Parameters) { return RunQueryCase(*this, Make##CaseName##Case()); } \
	static FQueryCase Make##CaseName##Case()

constexpr EPayloadStatus NF = EPayloadStatus::NotFound;
constexpr EPayloadStatus FA = EPayloadStatus::FoundAll;
constexpr EPayloadStatus FP = EPayloadStatus::FoundPartial;

FQueryCase Failure(TArray<FBackendRow> Persistent)
{
	FQueryCase Case;
	Case.Persistent = MoveTemp(Persistent);
	Case.ExpectedResult = EQueryResult::Failure_Unknown;
	return Case;
}

FQueryCase Success(TArray<FBackendRow> Persistent, TArray<EPayloadStatus> Expected)
{
	FQueryCase Case;
	Case.Persistent = MoveTemp(Persistent);
	Case.ExpectedStatuses = MoveTemp(Expected);
	return Case;
}

FBackendRow Failing(FBackendRow Row)
{
	Row.bFailExists = true;
	return Row;
}

FBackendRow Disconnected(FBackendRow Row)
{
	Row.bFailConnect = true;
	return Row;
}

// Cases that fail until pull-only backends are asked.

QUERY_CASE(PullOnlyPresent) { return Success({ PullOnly(TEXT("Pull"), { 0 }) }, { FA, NF, NF }); }

QUERY_CASE(MixedPullOnlyHolds) { return Success({ PushPull(TEXT("Push"), {}), PullOnly(TEXT("Pull"), { 0 }) }, { FP, NF, NF }); }

QUERY_CASE(PushDisconnectedPullHolds)
{
	return Success({ Disconnected(PushPull(TEXT("Push"), { 0 })), PullOnly(TEXT("Pull"), { 0 }) }, { FP, NF, NF });
}

QUERY_CASE(ReadOnlyPersistentCounts)
{
	FBackendRow Row = PushPull(TEXT("Push"), { 0 });
	Row.bReadOnly = true;
	return Success({ Row }, { FA, NF, NF });
}

QUERY_CASE(PullOnlyFailing) { return Failure({ Failing(PullOnly(TEXT("Pull"), { 0 })) }); }

QUERY_CASE(PullOnlyNotConnected) { return Failure({ Disconnected(PullOnly(TEXT("Pull"), { 0 })) }); }

QUERY_CASE(AllPushDisconnected) { return Failure({ Disconnected(PushPull(TEXT("Push"), { 0 })) }); }

// Cases that must keep their result across the change.

QUERY_CASE(PullOnlyMissing) { return Success({ PullOnly(TEXT("Pull"), {}) }, { NF, NF, NF }); }

QUERY_CASE(MixedPullMissing) { return Success({ PushPull(TEXT("Push"), { 0 }), PullOnly(TEXT("Pull"), {}) }, { FA, NF, NF }); }

// A pull-only backend without an answer may hold what the others miss, so a miss is then not reported as NotFound.

QUERY_CASE(MixedPullFailing) { return Failure({ PushPull(TEXT("Push"), { 0 }), Failing(PullOnly(TEXT("Pull"), { 0 })) }); }

QUERY_CASE(MixedPullNotConnected) { return Failure({ PushPull(TEXT("Push"), { 0 }), Disconnected(PullOnly(TEXT("Pull"), { 0 })) }); }

QUERY_CASE(MixedPullFailingAllHeld)
{
	return Success({ PushPull(TEXT("Push"), { 0, 1, 2 }), Failing(PullOnly(TEXT("Pull"), {})) }, { FA, FA, FA });
}

QUERY_CASE(PushOnlyUnchanged) { return Success({ PushPull(TEXT("PushA"), { 0, 1 }), PushPull(TEXT("PushB"), { 0 }) }, { FA, FP, NF }); }

QUERY_CASE(PushFailingAborts) { return Failure({ Failing(PushPull(TEXT("Push"), { 0 })) }); }

QUERY_CASE(EmptyHierarchyUnchanged)
{
	// A cache backend keeps the graph valid; the persistent hierarchy stays empty.
	FQueryCase Case = Success({}, { NF, NF, NF });
	Case.Cache = { PushPull(TEXT("CachePush"), { 0 }) };
	return Case;
}

QUERY_CASE(CacheHierarchyUnaffected)
{
	// A persistent pull-only backend must not show up in a cache query.
	FQueryCase Case = Success({ PullOnly(TEXT("Pull"), { 1 }) }, { FA, NF, NF });
	Case.Cache = { PushPull(TEXT("CachePush"), { 0 }) };
	Case.StorageType = EStorageType::Cache;
	return Case;
}

} // namespace

} // namespace UE::Virtualization

#endif // WITH_DEV_AUTOMATION_TESTS
