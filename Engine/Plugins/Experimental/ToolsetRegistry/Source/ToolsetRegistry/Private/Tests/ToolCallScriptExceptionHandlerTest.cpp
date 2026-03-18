// Copyright Epic Games, Inc. All Rights Reserved.


#include "Misc/AutomationTest.h"

#include "Tests/ToolsetJsonTest.h"
#include "Tests/ToolCallTestHelpers.h"
#include "Tests/ToolsetRegistryTestFlags.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#include "ToolsetRegistry/ToolCallScriptExceptionHandler.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::ToolsetRegistry;

BEGIN_DEFINE_SPEC(FToolCallScriptExceptionHandlerSpec,
	"AI.ToolsetRegistry.ToolCallScriptExceptionHandler",
	ToolsetRegistryTest::Flags)
END_DEFINE_SPEC(FToolCallScriptExceptionHandlerSpec)

void FToolCallScriptExceptionHandlerSpec::Define()
{
	It("Accumulates multiple parameter errors with newlines", [this]()
	{
		TObjectPtr<UToolsetJsonTestObject> TestObject = NewObject<UToolsetJsonTestObject>();

		// Pass two invalid references to trigger multiple RaiseScriptError calls
		FString InvalidJson = FString::Printf(
			TEXT(R"({"firstObject": {"refPath": "%s"}, "secondObject": {"refPath": "%s"}})"),
			*UObject::StaticClass()->GetPathName(),  // Wrong type for FirstObject
			*UClass::StaticClass()->GetPathName());  // Wrong type for SecondObject

		FJsonValueOrError Result = TestHelpers::ExecuteToolCallWithJson(
			TestObject, TEXT("TestMultipleRefs"), InvalidJson);

		if (!TestTrue("Should have error", Result.HasError())) return;

		FString ErrorMessage = Result.GetError();

		// Verify both errors are present
		TestTrue("Contains first param type validation error",
				 ErrorMessage.Contains(TEXT("is not valid ToolsetJsonTestObject for property 'FirstObject'")));
		TestTrue("Contains second param type validation error",
				 ErrorMessage.Contains(TEXT("is not valid ToolsetJsonTestObject for property 'SecondObject'")));

		// Verify errors are accumulated with newlines
		TestTrue("Contains newline separator",
				 ErrorMessage.Contains(TEXT("\n")));

		// Verify parameter error prefix
		TestTrue("Contains parameter error prefix",
				 ErrorMessage.Contains(TEXT("Parameter error")));
	});

	It("Captures single parameter error correctly", [this]()
	{
		TObjectPtr<UToolsetJsonTestObject> TestObject = NewObject<UToolsetJsonTestObject>();

		// Pass one invalid reference
		FString InvalidJson = FString::Printf(
			TEXT(R"({"testObject": {"refPath": "%s"}})"),
			*UObject::StaticClass()->GetPathName());  // Wrong type

		FJsonValueOrError Result = TestHelpers::ExecuteToolCallWithJson(
			TestObject, TEXT("TestSpecObjectParam"), InvalidJson);

		if (!TestTrue("Should have error", Result.HasError())) return;

		FString ErrorMessage = Result.GetError();

		// Verify error message format
		TestTrue("Contains type validation error",
				 ErrorMessage.Contains(TEXT("is not valid ToolsetJsonTestObject")));
		TestTrue("Error has parameter prefix",
				 ErrorMessage.Contains(TEXT("Parameter error")));
	});

	It("Returns no error when all parameters are valid", [this]()
	{
		TObjectPtr<UToolsetJsonTestObject> TestObject = NewObject<UToolsetJsonTestObject>();
		TObjectPtr<UToolsetJsonTestObject> ValidObject1 = NewObject<UToolsetJsonTestObject>();
		TObjectPtr<UToolsetJsonTestObject> ValidObject2 = NewObject<UToolsetJsonTestObject>();

		// Pass valid references
		FString ValidJson = FString::Printf(
			TEXT(R"({"firstObject": {"refPath": "%s"}, "secondObject": {"refPath": "%s"}})"),
			*ValidObject1->GetPathName(),
			*ValidObject2->GetPathName());

		FJsonValueOrError Result = TestHelpers::ExecuteToolCallWithJson(
			TestObject, TEXT("TestMultipleRefs"), ValidJson);

		// Should succeed with no error
		TestFalse("Should not have error", Result.HasError());
	});

	It("Returns a fallback message when an empty error message is raised", [this]()
	{
		TObjectPtr<UToolsetJsonTestObject> TestObject = NewObject<UToolsetJsonTestObject>();

		UFunction* Function = TestObject->GetClass()->FindFunctionByName(TEXT("TestEmptyError"));
		if (!TestNotNull("Function exists", Function)) return;

		auto ToolCall = MakeShared<FObjectFunctionToolCall>(TestObject, Function);
		TSharedPtr<UE::ToolsetRegistry::Internal::FToolCallScriptExceptionHandler> ExceptionHandler =
			MakeShared<UE::ToolsetRegistry::Internal::FToolCallScriptExceptionHandler>();

		ToolCall->Execute(
			FObjectFunctionToolCall::FFunctionInputParamsJson(TInPlaceType<FString>(), FString()),
			ExceptionHandler);

		FString ErrorMessage = ExceptionHandler->GetException();

		if (TestFalse("Should have error", ErrorMessage.IsEmpty())) return;

		// Verify error message format
		TestTrue("Error has fallback format", ErrorMessage.Contains(TEXT("UserRaisedError in ")));
	});
}

#endif

PRAGMA_ENABLE_DEPRECATION_WARNINGS
