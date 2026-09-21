// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolSession.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FModelContextProtocolSessionTests, "AIAssistant.ModelContextProtocol.Session", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FModelContextProtocolSessionTests)

void FModelContextProtocolSessionTests::Define()
{
	Describe("FModelContextProtocolToolRequestId", [this]()
	{
		It("should be invalid when default-constructed", [this]()
		{
			FModelContextProtocolToolRequestId RequestId;
			TestFalse("Default-constructed should be invalid", RequestId.IsValid());
		});

		It("should be valid when constructed with a valid FJsonValue", [this]()
		{
			TSharedPtr<FJsonValue> JsonValue = MakeShared<FJsonValueString>(TEXT("request-1"));
			FModelContextProtocolToolRequestId RequestId(JsonValue);
			TestTrue("Should be valid", RequestId.IsValid());
		});

		It("should compare equal for identical string request IDs", [this]()
		{
			TSharedPtr<FJsonValue> ValueA = MakeShared<FJsonValueString>(TEXT("request-1"));
			TSharedPtr<FJsonValue> ValueB = MakeShared<FJsonValueString>(TEXT("request-1"));
			FModelContextProtocolToolRequestId IdA(ValueA);
			FModelContextProtocolToolRequestId IdB(ValueB);
			TestTrue("Same string IDs should compare equal", IdA == IdB);
		});

		It("should compare equal for identical numeric request IDs", [this]()
		{
			TSharedPtr<FJsonValue> ValueA = MakeShared<FJsonValueNumber>(42);
			TSharedPtr<FJsonValue> ValueB = MakeShared<FJsonValueNumber>(42);
			FModelContextProtocolToolRequestId IdA(ValueA);
			FModelContextProtocolToolRequestId IdB(ValueB);
			TestTrue("Same numeric IDs should compare equal", IdA == IdB);
		});

		It("should not compare equal for different IDs", [this]()
		{
			TSharedPtr<FJsonValue> ValueA = MakeShared<FJsonValueString>(TEXT("request-1"));
			TSharedPtr<FJsonValue> ValueB = MakeShared<FJsonValueString>(TEXT("request-2"));
			FModelContextProtocolToolRequestId IdA(ValueA);
			FModelContextProtocolToolRequestId IdB(ValueB);
			TestFalse("Different IDs should not compare equal", IdA == IdB);
		});

		It("should produce consistent hash values for equal IDs", [this]()
		{
			TSharedPtr<FJsonValue> ValueA = MakeShared<FJsonValueString>(TEXT("request-1"));
			TSharedPtr<FJsonValue> ValueB = MakeShared<FJsonValueString>(TEXT("request-1"));
			FModelContextProtocolToolRequestId IdA(ValueA);
			FModelContextProtocolToolRequestId IdB(ValueB);
			TestEqual("Hashes should match for equal IDs", GetTypeHash(IdA), GetTypeHash(IdB));
		});

		It("keeps equal client ids separate across sessions and invocations", [this]()
		{
			const TSharedPtr<FJsonValue> ClientId = MakeShared<FJsonValueNumber>(1);
			const FModelContextProtocolToolRequestId First(ClientId, TEXT("first-session"), 1);
			const FModelContextProtocolToolRequestId OtherSession(ClientId, TEXT("second-session"), 1);
			const FModelContextProtocolToolRequestId Replacement(ClientId, TEXT("first-session"), 2);
			TMap<FModelContextProtocolToolRequestId, int32> Calls;
			Calls.Add(First, 10);
			Calls.Add(OtherSession, 20);
			Calls.Add(Replacement, 30);
			TestEqual("All three invocations remain addressable", Calls.Num(), 3);
			TestEqual("First session retains its original call", Calls.FindRef(First), 10);
			TestEqual("Second session retains its own call", Calls.FindRef(OtherSession), 20);
			TestEqual("Replacement retains its own call", Calls.FindRef(Replacement), 30);
			const FModelContextProtocolToolRequestId Copy(MakeShared<FJsonValueNumber>(1), TEXT("first-session"), 1);
			TestTrue("A copied invocation compares equal", First == Copy);
			TestEqual("A copied invocation has the same hash", GetTypeHash(First), GetTypeHash(Copy));
			TestFalse("A client wire id does not name a tool invocation", First == FModelContextProtocolToolRequestId(ClientId));
		});
	});

	Describe("FModelContextProtocolSession", [this]()
	{
		It("should default to Initializing status", [this]()
		{
			FModelContextProtocolSession Session;
			TestEqual("Default status should be Initializing",
				Session.Status, EModelContextProtocolSessionStatus::Initializing);
		});

		It("should start with empty ActiveRequests", [this]()
		{
			FModelContextProtocolSession Session;
			TestEqual("ActiveRequests should be empty", Session.ActiveRequests.Num(), 0);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
