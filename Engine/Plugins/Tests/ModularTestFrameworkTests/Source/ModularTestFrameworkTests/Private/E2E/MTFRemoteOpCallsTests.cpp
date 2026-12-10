// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFRemoteOpCallsTests.h"

#include "E2E/MTFRemoteOpCalls.h"
#include "HAL/PlatformProcess.h"
#include "ModularTestSuite.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFRemoteOpCallsTests)

namespace
{
	void NoteEvent(TArray<FString>* EventLog, const FString& Event)
	{
		if (EventLog)
		{
			EventLog->Add(Event);
		}
	}
}

int32 UMTFRemoteOpCalls_FakeServerOps::Add(int32 A, int32 B)
{
	NoteEvent(EventLog, TEXT("Op"));
	return A + B;
}

void UMTFRemoteOpCalls_FakeServerOps::SetOut(int32& OutValue)
{
	NoteEvent(EventLog, TEXT("Op"));
	OutValue = 77;
}

int32 UMTFRemoteOpCalls_FakeServerOps::TakeOwned(TUniquePtr<int32> Value)
{
	NoteEvent(EventLog, TEXT("Op"));
	return *Value;
}

int32 UMTFRemoteOpCalls_FakeServerOps::SleepThenReturn(double Seconds)
{
	NoteEvent(EventLog, TEXT("Op"));
	FPlatformProcess::Sleep(static_cast<float>(Seconds));
	return 7;
}

int32 UMTFRemoteOpCalls_FakeServerOps::Describe(int32 Offset)
{
	return 100 + Offset;
}

void UMTFRemoteOpCalls_FakeServerOps::Mark(int32 Value)
{
	NoteEvent(EventLog, OpsName + TEXT(".Mark"));
	LastMarked = Value;
}

int32 UMTFRemoteOpCalls_FakeClientOps::Describe(int32 Offset)
{
	return 200 + Offset;
}

void UMTFRemoteOpCalls_FakeClientOps::Mark(int32 Value)
{
	NoteEvent(EventLog, OpsName + TEXT(".Mark"));
	LastMarked = Value;
}

#if !UE_BUILD_SHIPPING
namespace
{
	using FServerOps = UMTFRemoteOpCalls_FakeServerOps;
	using FClientOps = UMTFRemoteOpCalls_FakeClientOps;

	// Records what the call helpers do to the tracker, in order, and hands out the fake ops by class.
	class FFakeRemoteOpsAccess final : public UE::MTF::IMTFRemoteOpsAccess
	{
	public:
		virtual void DropCachedRemoteState() override
		{
			++DropCount;
			Events.Add(TEXT("Drop"));
		}

		virtual void CountOpCall() override
		{
			++CountedCalls;
			Events.Add(TEXT("Count"));
		}

		virtual void NoteOpCall(const UClass* OpsClass, const TCHAR* CallName) override
		{
			NotedClasses.Add(OpsClass);
			NotedNames.Add(CallName);
			Events.Add(TEXT("Note"));
		}

		virtual void AddOpStall(const UClass* OpsClass, const TCHAR* CallName, double Seconds) override
		{
			StallClasses.Add(OpsClass);
			StallSeconds.Add(Seconds);
			Events.Add(TEXT("Stall"));
		}

		virtual UMTFServerOpHandler* GetServerOps(TSubclassOf<UMTFServerOpHandler> HandlerClass) override
		{
			++ServerResolveCount;
			return (ServerOps && ServerOps->IsA(HandlerClass.Get())) ? ServerOps : nullptr;
		}

		virtual UMTFClientOpHandler* GetClientOps(int32 ClientIndex, TSubclassOf<UMTFClientOpHandler> HandlerClass) override
		{
			++ClientResolveCounts.FindOrAdd(ClientIndex);
			return (ClientOps.IsValidIndex(ClientIndex) && ClientOps[ClientIndex]->IsA(HandlerClass.Get())) ? ClientOps[ClientIndex] : nullptr;
		}

		FString JoinEvents() const
		{
			return FString::Join(Events, TEXT(","));
		}

		int32 GetClientResolveCount(int32 ClientIndex) const
		{
			return ClientResolveCounts.FindRef(ClientIndex);
		}

		// Drop, Count, Note and Stall by the helpers, Op and "<name>.Mark" by the fake ops
		TArray<FString> Events;
		int32 DropCount = 0;
		int32 CountedCalls = 0;
		TArray<const UClass*> NotedClasses;
		TArray<const TCHAR*> NotedNames;
		TArray<const UClass*> StallClasses;
		TArray<double> StallSeconds;

		FServerOps* ServerOps = nullptr;
		TArray<FClientOps*> ClientOps;
		int32 ServerResolveCount = 0;
		TMap<int32, int32> ClientResolveCounts;
	};

	// TMTFRemoteOps over the fake access, with its protected helpers called through public ones
	class FTestRemoteOps final : public UE::MTF::TMTFRemoteOps<FServerOps, FClientOps>
	{
	public:
		explicit FTestRemoteOps(FFakeRemoteOpsAccess& InAccess)
			: Access(InAccess)
		{
		}

		FServerOps* ResolveServer()
		{
			return GetServerOps();
		}

		FClientOps* ResolveClient()
		{
			return GetClientOps();
		}

		FClientOps* ResolveClientAt(int32 ClientIndex)
		{
			return GetClientOpsAt(ClientIndex);
		}

		int32 DescribeOnSide(bool bOnServer, int32 Offset)
		{
			return CallOnSide(UE::MTF::EMTFOpCallType::Query, bOnServer, &FServerOps::Describe, &FClientOps::Describe, Offset);
		}

		void MarkOnBoth(UE::MTF::EMTFOpCallType Type, int32 Value)
		{
			CallOnBoth(Type, &FServerOps::Mark, &FClientOps::Mark, Value);
		}

		void MarkOnClients(UE::MTF::EMTFOpCallType Type, int32 Value)
		{
			CallOnClients(Type, &FClientOps::Mark, Value);
		}

	protected:
		virtual UE::MTF::IMTFRemoteOpsAccess& GetOpsAccess() override
		{
			return Access;
		}

		virtual int32 GetOpsClientCount() const override
		{
			return Access.ClientOps.Num();
		}

	private:
		FFakeRemoteOpsAccess& Access;
	};

	FServerOps* MakeServerOps(FFakeRemoteOpsAccess& Access, const TCHAR* OpsName)
	{
		FServerOps* Ops = NewObject<FServerOps>(GetTransientPackage());
		Ops->EventLog = &Access.Events;
		Ops->OpsName = OpsName;
		return Ops;
	}

	FClientOps* MakeClientOps(FFakeRemoteOpsAccess& Access, const TCHAR* OpsName)
	{
		FClientOps* Ops = NewObject<FClientOps>(GetTransientPackage());
		Ops->EventLog = &Access.Events;
		Ops->OpsName = OpsName;
		return Ops;
	}
}
#endif

void UMTFRemoteOpCalls_ChangeDropsCache::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FFakeRemoteOpsAccess Access;
	FServerOps* Server = MakeServerOps(Access, TEXT("Server"));

	const int32 ChangeResult = UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Change, Server, &FServerOps::Add, 2, 3);
	TEST_ASSERT_EQUAL_INT(TEXT("a Change call returns the op result"), ChangeResult, 5);
	TEST_ASSERT_EQUAL_STRING(TEXT("a Change call drops the cache first, then counts, runs and notes"), Access.JoinEvents(), TEXT("Drop,Count,Op,Note"));

	Access.Events.Reset();
	const int32 QueryResult = UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Query, Server, &FServerOps::Add, 4, 5);
	TEST_ASSERT_EQUAL_INT(TEXT("a Query call returns the op result"), QueryResult, 9);
	TEST_ASSERT_EQUAL_STRING(TEXT("a Query call does not drop the cache"), Access.JoinEvents(), TEXT("Count,Op,Note"));
	TEST_ASSERT_EQUAL_INT(TEXT("one drop in all"), Access.DropCount, 1);
#endif
}

void UMTFRemoteOpCalls_NullOps::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FFakeRemoteOpsAccess Access;
	FServerOps* NoOps = nullptr;

	const int32 ChangeResult = UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Change, NoOps, &FServerOps::Add, 2, 3);
	TEST_ASSERT_EQUAL_INT(TEXT("without ops the result is the default"), ChangeResult, 0);
	TEST_ASSERT_EQUAL_STRING(TEXT("without ops a Change call still drops the cache and nothing else happens"), Access.JoinEvents(), TEXT("Drop"));

	Access.Events.Reset();
	const int32 QueryResult = UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Query, NoOps, &FServerOps::Add, 2, 3);
	TEST_ASSERT_EQUAL_INT(TEXT("a Query call without ops returns the default"), QueryResult, 0);
	TEST_ASSERT_EQUAL_INT(TEXT("a Query call without ops touches nothing"), Access.Events.Num(), 0);
	TEST_ASSERT_EQUAL_INT(TEXT("no op call is counted without ops"), Access.CountedCalls, 0);
	TEST_ASSERT_EQUAL_INT(TEXT("no op call is noted without ops"), Access.NotedClasses.Num(), 0);
#endif
}

void UMTFRemoteOpCalls_CountsOneCall::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FFakeRemoteOpsAccess Access;
	FServerOps* Server = MakeServerOps(Access, TEXT("Server"));

	const int32 Result = UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Query, Server, &FServerOps::Add, 20, 22);
	TEST_ASSERT_EQUAL_INT(TEXT("the result passes through"), Result, 42);
	TEST_ASSERT_EQUAL_INT(TEXT("one call is one CountOpCall"), Access.CountedCalls, 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("one call is one NoteOpCall"), Access.NotedClasses.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("the note has the ops class"), Access.NotedClasses[0] == Server->GetClass());
	TEST_ASSERT_TRUE(TEXT("the note has no call name"), Access.NotedNames[0] == nullptr);

	int32 Out = 0;
	UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Query, Server, &FServerOps::SetOut, Out);
	TEST_ASSERT_EQUAL_INT(TEXT("a reference argument reaches the op as the caller's variable"), Out, 77);

	const int32 Owned = UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Query, Server, &FServerOps::TakeOwned, MakeUnique<int32>(42));
	TEST_ASSERT_EQUAL_INT(TEXT("a move-only argument is forwarded"), Owned, 42);

	Access.NotedClasses.Reset();
	Access.NotedNames.Reset();
	{
		const UE::MTF::FMTFScopedOpStallCheck NamedScope(Access, TEXT("MultiOpCall"));
	}
	TEST_REQUIRE_EQUAL_INT(TEXT("a named scope is one NoteOpCall"), Access.NotedNames.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("a named scope has no ops class"), Access.NotedClasses[0] == nullptr);
	TEST_ASSERT_EQUAL_STRING(TEXT("a named scope notes its name"), Access.NotedNames[0], TEXT("MultiOpCall"));
	TEST_ASSERT_EQUAL_INT(TEXT("a named scope does not count a round trip"), Access.CountedCalls, 3);
#endif
}

void UMTFRemoteOpCalls_Stall::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FFakeRemoteOpsAccess Access;
	FServerOps* Server = MakeServerOps(Access, TEXT("Server"));

	UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Query, Server, &FServerOps::Add, 1, 2);
	TEST_ASSERT_EQUAL_INT(TEXT("a fast call is no stall"), Access.StallClasses.Num(), 0);

	Access.Events.Reset();
	const int32 Result = UE::MTF::CallRemoteOps(Access, UE::MTF::EMTFOpCallType::Query, Server, &FServerOps::SleepThenReturn, UE::MTF::OpStallSeconds + 0.1);
	TEST_ASSERT_EQUAL_INT(TEXT("the slow call returns its result"), Result, 7);
	TEST_REQUIRE_EQUAL_INT(TEXT("a call over OpStallSeconds reports one stall"), Access.StallClasses.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("the stall has the ops class"), Access.StallClasses[0] == Server->GetClass());
	TEST_ASSERT_GT_FLOAT(TEXT("the stall has the seconds the call took"), static_cast<float>(Access.StallSeconds[0]), static_cast<float>(UE::MTF::OpStallSeconds));
	TEST_ASSERT_EQUAL_STRING(TEXT("the stall is reported before the call is noted"), Access.JoinEvents(), TEXT("Count,Op,Stall,Note"));
#endif
}

void UMTFRemoteOpCalls_OpsResolution::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FFakeRemoteOpsAccess Access;
	FServerOps* Server = MakeServerOps(Access, TEXT("Server"));
	FClientOps* TestClient = MakeClientOps(Access, TEXT("Client0"));
	FClientOps* OtherClient = MakeClientOps(Access, TEXT("Client1"));
	Access.ServerOps = Server;
	Access.ClientOps = { TestClient, OtherClient };
	FTestRemoteOps Ops(Access);

	TEST_ASSERT_TRUE(TEXT("the server ops are resolved by class"), Ops.ResolveServer() == Server);
	TEST_ASSERT_TRUE(TEXT("the server ops are kept"), Ops.ResolveServer() == Server);
	TEST_ASSERT_EQUAL_INT(TEXT("the server ops are asked for once"), Access.ServerResolveCount, 1);

	TEST_ASSERT_TRUE(TEXT("the test client's ops are resolved by class"), Ops.ResolveClient() == TestClient);
	TEST_ASSERT_TRUE(TEXT("the test client's ops are kept"), Ops.ResolveClient() == TestClient);
	TEST_ASSERT_TRUE(TEXT("client 0 is the test client's ops"), Ops.ResolveClientAt(0) == TestClient);
	TEST_ASSERT_EQUAL_INT(TEXT("the test client's ops are asked for once"), Access.GetClientResolveCount(0), 1);

	TEST_ASSERT_TRUE(TEXT("client 1's ops are resolved"), Ops.ResolveClientAt(1) == OtherClient);
	TEST_ASSERT_TRUE(TEXT("client 1's ops again"), Ops.ResolveClientAt(1) == OtherClient);
	TEST_ASSERT_EQUAL_INT(TEXT("another client's ops are not kept"), Access.GetClientResolveCount(1), 2);
	TEST_ASSERT_NULL(TEXT("a missing client has no ops"), Ops.ResolveClientAt(5));

	Server->MarkAsGarbage();
	TestClient->MarkAsGarbage();
	FServerOps* NewServer = MakeServerOps(Access, TEXT("NewServer"));
	FClientOps* NewTestClient = MakeClientOps(Access, TEXT("NewClient0"));
	Access.ServerOps = NewServer;
	Access.ClientOps[0] = NewTestClient;
	TEST_ASSERT_TRUE(TEXT("the server ops are resolved again after the handler is gone"), Ops.ResolveServer() == NewServer);
	TEST_ASSERT_EQUAL_INT(TEXT("the server ops are asked for a second time"), Access.ServerResolveCount, 2);
	TEST_ASSERT_TRUE(TEXT("the test client's ops are resolved again after the handler is gone"), Ops.ResolveClient() == NewTestClient);
	TEST_ASSERT_EQUAL_INT(TEXT("the test client's ops are asked for a second time"), Access.GetClientResolveCount(0), 2);
#endif
}

void UMTFRemoteOpCalls_SideCalls::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FFakeRemoteOpsAccess Access;
	FServerOps* Server = MakeServerOps(Access, TEXT("Server"));
	FClientOps* Client0 = MakeClientOps(Access, TEXT("Client0"));
	FClientOps* Client1 = MakeClientOps(Access, TEXT("Client1"));
	FClientOps* Client2 = MakeClientOps(Access, TEXT("Client2"));
	Access.ServerOps = Server;
	Access.ClientOps = { Client0, Client1, Client2 };
	FTestRemoteOps Ops(Access);

	TEST_ASSERT_EQUAL_INT(TEXT("CallOnSide on the server calls the server's op"), Ops.DescribeOnSide(true, 5), 105);
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnSide on the client calls the test client's op"), Ops.DescribeOnSide(false, 5), 205);

	Access.Events.Reset();
	Ops.MarkOnBoth(UE::MTF::EMTFOpCallType::Change, 7);
	TEST_ASSERT_EQUAL_STRING(TEXT("CallOnBoth calls the server's, then the test client's op, each with its own drop"), Access.JoinEvents(), TEXT("Drop,Count,Server.Mark,Note,Drop,Count,Client0.Mark,Note"));
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnBoth gives the server's op the argument"), Server->LastMarked, 7);
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnBoth gives the test client's op the argument"), Client0->LastMarked, 7);
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnBoth leaves the other clients alone"), Client1->LastMarked, INDEX_NONE);

	Access.Events.Reset();
	Ops.MarkOnClients(UE::MTF::EMTFOpCallType::Change, 9);
	TEST_ASSERT_EQUAL_STRING(TEXT("CallOnClients calls the test client with Type, the others as a Query"), Access.JoinEvents(), TEXT("Drop,Count,Client0.Mark,Note,Count,Client1.Mark,Note,Count,Client2.Mark,Note"));
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnClients gives the test client the argument"), Client0->LastMarked, 9);
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnClients gives client 1 the argument"), Client1->LastMarked, 9);
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnClients gives client 2 the argument"), Client2->LastMarked, 9);
	TEST_ASSERT_EQUAL_INT(TEXT("CallOnClients leaves the server alone"), Server->LastMarked, 7);
#endif
}

void UMTFRemoteOpCalls_DescribeCounts::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	UE::MTF::FMTFOpCallCounts Counts;
	TEST_ASSERT_EQUAL_STRING(TEXT("no calls"), Counts.Describe(TEXT("server")), TEXT("server 0 ()"));

	for (int32 Index = 0; Index < 4; ++Index)
	{
		Counts.Add(FName(TEXT("A")));
	}
	Counts.Add(FName(TEXT("C")));
	Counts.Add(FName(TEXT("B")));
	Counts.Add(FName(TEXT("B")));
	TEST_ASSERT_EQUAL_INT(TEXT("the total counts every call"), Counts.Total, 7);
	TEST_ASSERT_EQUAL_STRING(TEXT("most called first, with the total"), Counts.Describe(TEXT("client")), TEXT("client 7 (A 4, B 2, C 1)"));

	UE::MTF::FMTFOpCallCounts Many;
	const TCHAR* const Names[] = { TEXT("N1"), TEXT("N2"), TEXT("N3"), TEXT("N4"), TEXT("N5"), TEXT("N6"), TEXT("N7") };
	for (int32 NameIndex = 0; NameIndex < 7; ++NameIndex)
	{
		for (int32 Repeat = 0; Repeat < (7 - NameIndex); ++Repeat)
		{
			Many.Add(FName(Names[NameIndex]));
		}
	}
	TEST_ASSERT_EQUAL_STRING(TEXT("only the five most called names are listed"), Many.Describe(TEXT("client")), TEXT("client 28 (N1 7, N2 6, N3 5, N4 4, N5 3)"));
	TEST_ASSERT_EQUAL_STRING(TEXT("TopCount limits the list"), Many.Describe(TEXT("server"), 2), TEXT("server 28 (N1 7, N2 6)"));
#endif
}
