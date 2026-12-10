// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Store/CborPayload.h"

namespace UE::Trace::Tests
{

////////////////////////////////////////////////////////////////////////////////////////////////////
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStoreClientResponseValueTypeTest, "UnrealInsights.UnitTest.TraceAnalysis.StoreClient.ResponseValueType", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FStoreClientResponseValueTypeTest::RunTest(const FString& Parameters)
{
	const int64 NegativeTimestamp = -8718460804850000000ll;

	TPayloadBuilder<> Builder(EStatusCode::Success);
	Builder.AddInteger("id", 5);
	Builder.AddInteger("size", 3);
	Builder.AddInteger("timestamp", NegativeTimestamp);
	Builder.AddString("name", "Trace");
	FPayload Payload = Builder.Done();

	FResponse Response;
	FMemory::Memcpy(Response.Reserve(Payload.Size), Payload.Data, Payload.Size);

	TestTrue(TEXT("The status is read"), Response.GetStatusCode() == EStatusCode::Success);
	TestEqual(TEXT("An unsigned 32-bit value is read"), Response.GetUint32Checked("id", 0), 5u);
	TestEqual(TEXT("An unsigned 64-bit value is read"), Response.GetUint64Checked("size", 0), uint64(3));
	TestEqual(TEXT("A negative value read as unsigned 64-bit gives the default"), Response.GetUint64Checked("timestamp", 7), uint64(7));
	TestEqual(TEXT("A negative value read as unsigned 32-bit gives the default"), Response.GetUint32Checked("timestamp", 7), 7u);
	TestEqual(TEXT("A negative value is read as signed 64-bit"), Response.GetInt64Checked("timestamp", 0), NegativeTimestamp);
	TestEqual(TEXT("A string read as unsigned 32-bit gives the default"), Response.GetUint32Checked("name", 7), 7u);
	TestEqual(TEXT("A string read as signed 64-bit gives the default"), Response.GetInt64Checked("name", 7), int64(7));
	TestEqual(TEXT("A string read as signed 32-bit gives the default"), Response.GetInt32Checked("name", 7), 7);
	TestEqual(TEXT("A missing key gives the default"), Response.GetUint64Checked("uri", 7), uint64(7));
	return true;
}

} // namespace UE::Trace::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
