// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"
#include "UbaHordeDemandUtils.h"

// FJsonObject does not promise key order, so bodies are compared as parsed JSON
static bool JsonEquals(const FString& Actual, const TCHAR* Expected)
{
	TSharedPtr<FJsonValue> A, E;
	return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Actual), A) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Expected), E) && A && E && *A == *E;
}

TEST_CASE("UbaCoordinatorHorde::ResourceNeedsBody", "[UbaCoordinatorHorde]")
{
	SECTION("All keys and the sequence")
	{
		const FString Body = UbaHordeDemand::BuildResourceNeedsBody(TEXT("s1"), TEXT("ubapool"), uba::DemandReport{ 48, 32, 8, 300 }, 7);
		CHECK(JsonEquals(Body, TEXT(R"({"sessionId":"s1","pool":"ubapool","resourceNeeds":{"LogicalCores":48,"LogicalCoresActive":32,"LogicalCoresQueued":8,"LogicalCoresRemaining":300},"sequence":7,"writerId":"s1"})")));
	}
	SECTION("Unknown remaining is left out and an empty pool is sent as an empty string")
	{
		const FString Body = UbaHordeDemand::BuildResourceNeedsBody(TEXT("s1"), TEXT(""), uba::DemandReport{}, 1);
		CHECK(JsonEquals(Body, TEXT(R"({"sessionId":"s1","pool":"","resourceNeeds":{"LogicalCores":0,"LogicalCoresActive":0,"LogicalCoresQueued":0},"sequence":1,"writerId":"s1"})")));
	}
	SECTION("Strings are escaped")
	{
		const FString Body = UbaHordeDemand::BuildResourceNeedsBody(TEXT("a\"b\\c"), TEXT("p"), uba::DemandReport{}, 2);
		CHECK(JsonEquals(Body, TEXT(R"({"sessionId":"a\"b\\c","pool":"p","resourceNeeds":{"LogicalCores":0,"LogicalCoresActive":0,"LogicalCoresQueued":0},"sequence":2,"writerId":"a\"b\\c"})")));
	}
}

TEST_CASE("UbaCoordinatorHorde::ClusterLookup", "[UbaCoordinatorHorde]")
{
	CHECK(UbaHordeDemand::ParseClusterId(200, TEXT(R"({"clusterId":"farm"})")) == TEXT("farm"));
	// Failures are empty, never a default cluster name
	CHECK(UbaHordeDemand::ParseClusterId(503, TEXT(R"({"clusterId":"farm"})")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(429, TEXT("")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(200, TEXT("not json")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(200, TEXT(R"({"other":1})")).IsEmpty());
	CHECK(UbaHordeDemand::ParseClusterId(500, TEXT("")).IsEmpty());
}
