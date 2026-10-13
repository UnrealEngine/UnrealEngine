// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHarness.h"
#include "UbaHordeDemandUtils.h"

TEST_CASE("UbaCoordinatorHorde::ResourceNeedsBody", "[UbaCoordinatorHorde]")
{
	SECTION("All keys, in the order given, and the sequence")
	{
		const FString Body = UbaHordeDemand::BuildResourceNeedsBody(TEXT("s1"), TEXT("ubapool"),
			{ { TEXT("LogicalCores"), 48 }, { TEXT("LogicalCoresActive"), 32 }, { TEXT("LogicalCoresQueued"), 8 }, { TEXT("LogicalCoresRemaining"), 300 } }, 7, TEXT("w1"));
		CHECK(Body == TEXT(R"({"sessionId":"s1","pool":"ubapool","resourceNeeds":{"LogicalCores":48,"LogicalCoresActive":32,"LogicalCoresQueued":8,"LogicalCoresRemaining":300},"sequence":7,"writerId":"w1"})"));
	}
	SECTION("An empty pool is sent as an empty string")
	{
		const FString Body = UbaHordeDemand::BuildResourceNeedsBody(TEXT("s1"), TEXT(""), { { TEXT("LogicalCores"), 0 } }, 1, TEXT("w1"));
		CHECK(Body == TEXT(R"({"sessionId":"s1","pool":"","resourceNeeds":{"LogicalCores":0},"sequence":1,"writerId":"w1"})"));
	}
	SECTION("Strings are escaped")
	{
		const FString Body = UbaHordeDemand::BuildResourceNeedsBody(TEXT("a\"b\\c"), TEXT("p"), {}, 2, TEXT("w1"));
		CHECK(Body == TEXT(R"({"sessionId":"a\"b\\c","pool":"p","resourceNeeds":{},"sequence":2,"writerId":"w1"})"));
	}
}

TEST_CASE("UbaCoordinatorHorde::AgentSessionStarted", "[UbaCoordinatorHorde]")
{
	// What UbaAgent prints before and after its session with the host starts
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("UbaAgent v5.6.0 (Cpu: 16, MaxCon: 8, Dir: \"/tmp/Uba\", StoreCapacity: 20Gb, Zone: none)")));
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("Listening on 0.0.0.0:7001")));
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("Waiting to connect to 10.0.0.1:7000")));
	CHECK(UbaHordeDemand::IsAgentSessionStarted(TEXT("----------- Session 3f2a started -----------")));
	CHECK(UbaHordeDemand::IsAgentSessionStarted(TEXT("Client session 3f2a started")));
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("Client session 3f2a done")));
	CHECK(UbaHordeDemand::IsAgentSessionStarted(TEXT("[12:00:01] Client session 260101_120000 started")));
	// The markers must come in order, around one session id, on one line
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("Client session 3f2a closed, process started")));
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("Process started - Session 3f2a")));
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("Client session 3f2a startedness")));
	CHECK_FALSE(UbaHordeDemand::IsAgentSessionStarted(TEXT("Connected to server host\nClient session 3f2a\nstarted")));
}

TEST_CASE("UbaCoordinatorHorde::ClusterLookup", "[UbaCoordinatorHorde]")
{
	CHECK(UbaHordeDemand::ParseClusterId(200, TEXT(R"({"clusterId":"farm"})")) == TEXT("farm"));
	// Every failure is empty, never a default cluster name, so the caller can tell it apart: it then asks the default cluster for a machine but reports no demand
	CHECK(UbaHordeDemand::ParseClusterId(503, TEXT(R"({"clusterId":"farm"})")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(429, TEXT("")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(200, TEXT("not json")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(200, TEXT(R"({"other":1})")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(500, TEXT("")).IsEmpty());
}

TEST_CASE("UbaCoordinatorHorde::AgentOutputLines", "[UbaCoordinatorHorde]")
{
	UbaHordeDemand::FAgentOutputLines Output;
	FString Line;

	SECTION("A session-start line split across two chunks is seen once complete")
	{
		Output.Append(TEXT("Connected to server host\n----------- Session 3f2a "));
		REQUIRE(Output.PopLine(Line));
		CHECK(Line == TEXT("Connected to server host"));
		CHECK_FALSE(Output.PopLine(Line)); // Not complete yet
		Output.Append(TEXT("started -----------\n"));
		REQUIRE(Output.PopLine(Line));
		CHECK(UbaHordeDemand::IsAgentSessionStarted(Line));
	}
	SECTION("Windows line endings")
	{
		Output.Append(TEXT("Listening on 0.0.0.0:7001\r\nClient session 3f2a started\r\n"));
		REQUIRE(Output.PopLine(Line));
		CHECK(Line == TEXT("Listening on 0.0.0.0:7001"));
		REQUIRE(Output.PopLine(Line));
		CHECK(Line == TEXT("Client session 3f2a started"));
		CHECK_FALSE(Output.PopLine(Line));
	}
	SECTION("An endless partial line is dropped, and lines after it are still seen")
	{
		Output.Append(FString::ChrN(UbaHordeDemand::FAgentOutputLines::MaxPartialLineLen + 1, TEXT('x')));
		CHECK_FALSE(Output.PopLine(Line));
		Output.Append(TEXT("tail\nClient session 3f2a started\n"));
		REQUIRE(Output.PopLine(Line));
		CHECK(Line == TEXT("tail"));
		REQUIRE(Output.PopLine(Line));
		CHECK(UbaHordeDemand::IsAgentSessionStarted(Line));
	}
}

TEST_CASE("UbaCoordinatorHorde::RequestRetry", "[UbaCoordinatorHorde]")
{
	constexpr double SecondsPerCycle = 0.001; // A cycle is a millisecond here
	SECTION("No wait after a request that did not fail")
	{
		CHECK(UbaHordeDemand::RetryDelayMs(0, 123456, SecondsPerCycle) == 0);
	}
	SECTION("A failed allocation waits out the 5 s backoff, then asks again")
	{
		const uint64 FailedAt = 10000;
		CHECK(UbaHordeDemand::RetryDelayMs(FailedAt, FailedAt, SecondsPerCycle) == 5000);
		CHECK(UbaHordeDemand::RetryDelayMs(FailedAt, FailedAt + 2000, SecondsPerCycle) == 3000);
		CHECK(UbaHordeDemand::RetryDelayMs(FailedAt, FailedAt + 5000, SecondsPerCycle) == 0);
		CHECK(UbaHordeDemand::RetryDelayMs(FailedAt, FailedAt + 60000, SecondsPerCycle) == 0);
	}
	SECTION("Agents are asked for until the target is met or the worker limit is reached")
	{
		CHECK(UbaHordeDemand::ShouldRequestAnotherAgent(16, 64, 1, 4));
		CHECK_FALSE(UbaHordeDemand::ShouldRequestAnotherAgent(64, 64, 4, 8)); // Target met
		CHECK_FALSE(UbaHordeDemand::ShouldRequestAnotherAgent(16, 64, 4, 4)); // At the worker limit, with the target not met
	}
}

TEST_CASE("UbaCoordinatorHorde::SequencedResponse", "[UbaCoordinatorHorde]")
{
	CHECK(UbaHordeDemand::ResourceNeedsResponseIsSequenced(200, TEXT(R"({"message":"Resource needs set","sequenced":true})")));
	CHECK_FALSE(UbaHordeDemand::ResourceNeedsResponseIsSequenced(200, TEXT(R"({"message":"Resource needs set"})"))); // An older server
	CHECK_FALSE(UbaHordeDemand::ResourceNeedsResponseIsSequenced(200, TEXT("")));
	CHECK_FALSE(UbaHordeDemand::ResourceNeedsResponseIsSequenced(409, TEXT(R"({"sequenced":true})"))); // Not stored
}
