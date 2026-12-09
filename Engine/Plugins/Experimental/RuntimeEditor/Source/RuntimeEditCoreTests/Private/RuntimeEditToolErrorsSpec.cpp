// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditToolErrors.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/ScriptExceptionCapture.h"
#include "Misc/AutomationTest.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"

BEGIN_DEFINE_SPEC(FRuntimeEditToolErrorsSpec, "RuntimeEdit.Core.ToolErrors", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FRuntimeEditToolErrorsSpec)

void FRuntimeEditToolErrorsSpec::Define()
{
	using namespace UE::RuntimeEdit;

	It(TEXT("writes every refusal with its reason, message and target"), [this]()
	{
		const FToolRefusal Refusals[] = {
			{ Reasons::InvalidArgument, TEXT("MaxResults must be positive."), FString() },
			{ FName("not_in_catalog"), TEXT("That item cannot be placed here."), TEXT("/Game/Item.Item") },
		};
		const FString Json = MakeToolErrorJson(TEXT("Refused."), Refusals);
		TestEqualSensitive(TEXT("Json"), Json, FString(TEXT(R"({"message":"Refused.","refusals":[{"reason":"invalid_argument","message":"MaxResults must be positive."},{"reason":"not_in_catalog","message":"That item cannot be placed here.","target":"/Game/Item.Item"}]})")));
		TestEqualSensitive(TEXT("Reasons read back in order"), JoinToolErrorReasons(Json), FString(TEXT("invalid_argument, not_in_catalog")));
	});

	It(TEXT("gives one refusal's message as the error's message"), [this]()
	{
		const FString Json = MakeToolErrorJson(FToolRefusal{ Reasons::WrongWorld, TEXT("Not here."), FString() });
		TestEqualSensitive(TEXT("Json"), Json, FString(TEXT(R"({"message":"Not here.","refusals":[{"reason":"wrong_world","message":"Not here."}]})")));
	});

	It(TEXT("writes an empty refusal list"), [this]()
	{
		TestEqualSensitive(TEXT("Json"), MakeToolErrorJson(TEXT("Refused."), {}), FString(TEXT(R"({"message":"Refused.","refusals":[]})")));
	});

	It(TEXT("escapes quotes, backslashes and control characters"), [this]()
	{
		const FString Json = MakeToolErrorJson(FToolRefusal{ Reasons::InvalidArgument, TEXT("Say \"hi\" \\ now\n\tdone"), TEXT("/Game/A\"B") });
		TestEqualSensitive(TEXT("Json"), Json, FString(TEXT(R"({"message":"Say \"hi\" \\ now\n\tdone","refusals":[{"reason":"invalid_argument","message":"Say \"hi\" \\ now\n\tdone","target":"/Game/A\"B"}]})")));
	});

	It(TEXT("writes the reason lowercase whatever the spelling of its name"), [this]()
	{
		const FString Json = MakeToolErrorJson(FToolRefusal{ FName("Not_In_Catalog"), TEXT("Not sold here."), FString() });
		TestEqualSensitive(TEXT("Reason"), JoinToolErrorReasons(Json), FString(TEXT("not_in_catalog")));
	});

	It(TEXT("keeps the contract's reasons for an edit's refusals"), [this]()
	{
		const TArray<FRuntimeEditRefusal> EditRefusals = { MakeRefusal(Reasons::Locked, TEXT("Someone else edits it."), FRuntimeEditTargetId::MakeObjectPath(TEXT("/Game/Map.Map:PersistentLevel.Door"))) };
		const TArray<FToolRefusal> ToolRefusals = MakeToolRefusals(EditRefusals);
		if (TestEqual(TEXT("One"), ToolRefusals.Num(), 1))
		{
			TestEqual(TEXT("Reason"), ToolRefusals[0].Reason, Reasons::Locked);
			TestEqualSensitive(TEXT("Message"), ToolRefusals[0].Message, FString(TEXT("Someone else edits it.")));
			TestEqualSensitive(TEXT("Target"), ToolRefusals[0].Target, FString(TEXT("/Game/Map.Map:PersistentLevel.Door")));
		}
	});

	It(TEXT("fails the running script call with exactly the error"), [this]()
	{
		AddExpectedErrorPlain(TEXT("Not here."), EAutomationExpectedErrorFlags::Contains, -1);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([]()
		{
			RaiseToolRefusal(FToolRefusal{ Reasons::WrongWorld, TEXT("Not here."), FString() });
		});
		TestEqualSensitive(TEXT("Captured error"), Capture.GetCapturedMessage(), FString(TEXT(R"({"message":"Not here.","refusals":[{"reason":"wrong_world","message":"Not here."}]})")));
	});

	It(TEXT("logs an error raised outside a script call"), [this]()
	{
		const FToolRefusal Refusal{ Reasons::WrongWorld, TEXT("Not here."), FString() };
		AddExpectedErrorPlain(FString::Printf(TEXT("Tool error outside a script call on the game thread: %s"), *MakeToolErrorJson(Refusal)), EAutomationExpectedErrorFlags::Contains, 1);
		RaiseToolRefusal(Refusal);
	});

	It(TEXT("collects in the innermost capture and restores the one before"), [this]()
	{
		TestNull(TEXT("No capture before"), FScopedToolErrorCapture::GetCurrent());
		{
			FScopedToolErrorCapture Outer;
			{
				FScopedToolErrorCapture Inner;
				TestSamePtr(TEXT("Innermost"), FScopedToolErrorCapture::GetCurrent(), &Inner);
				RaiseToolRefusal(FToolRefusal{ Reasons::InvalidArgument, TEXT("Inner."), FString() });
				TestEqual(TEXT("Inner errors"), Inner.GetErrors().Num(), 1);
				TestEqualSensitive(TEXT("Inner reasons"), Inner.JoinReasons(), FString(TEXT("invalid_argument")));
			}

			TestSamePtr(TEXT("Restored"), FScopedToolErrorCapture::GetCurrent(), &Outer);
			RaiseToolRefusals(TEXT("Outer."), { FToolRefusal{ Reasons::WrongWorld, TEXT("Not here."), FString() } });
			TestEqual(TEXT("Outer errors"), Outer.GetErrors().Num(), 1);
			TestEqualSensitive(TEXT("Outer reasons"), Outer.JoinReasons(), FString(TEXT("wrong_world")));
		}

		TestNull(TEXT("No capture after"), FScopedToolErrorCapture::GetCurrent());
	});

	It(TEXT("says when a text is not a tool error"), [this]()
	{
		TestEqualSensitive(TEXT("Not json"), JoinToolErrorReasons(TEXT("Could not load asset")), FString(TEXT("<not json>")));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
