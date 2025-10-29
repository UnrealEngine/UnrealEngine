// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolsetRegistry.h"

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#include "AIAssistantTestFlags.h"
#include "AIAssistantToolsetHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetDescriptorFromStringValidName,
	"AI.Assistant.ToolsetDescriptor.FromString.ValidName",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetDescriptorFromStringValidName::RunTest(const FString& UnusedParameters)
{
	// Test valid toolset and tool name.
	TValueOrError<FToolDescriptor, FString> Descriptor =
		FToolDescriptor::FromString(TEXT("ToolsetName.ToolName"));
	(void)TestTrue(TEXT("FromString_Valid"), Descriptor.HasValue());
	FToolDescriptor* Value = Descriptor.TryGetValue();
	if (!Value)
	{
		return false;
	}
	(void)TestEqual(TEXT("FromString_Valid_ToolsetName"), Value->ToolsetName, TEXT("ToolsetName"));
	(void)TestEqual(TEXT("FromString_Valid_ToolName"), Value->ToolName, TEXT("ToolName"));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetDescriptorFromStringInvalidToolsetName,
	"AI.Assistant.ToolsetDescriptor.FromString.InvalidToolsetName",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetDescriptorFromStringInvalidToolsetName::RunTest(
	const FString& UnusedParameters)
{
	// Test invalid toolset and tool name (missing dot).
	TValueOrError<FToolDescriptor, FString> Descriptor =
		FToolDescriptor::FromString(TEXT("InvalidToolNameWithoutDot"));
	(void)TestTrue(TEXT("FromString_Invalid_MissingDot"), Descriptor.HasError());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetDescriptorFromStringMissingToolsetName,
	"AI.Assistant.ToolsetDescriptor.FromString.MissingToolsetName",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetDescriptorFromStringMissingToolsetName::RunTest(
	const FString& UnusedParameters)
{
	// Test missing toolset name.
	TValueOrError<FToolDescriptor, FString> Descriptor =
		FToolDescriptor::FromString(TEXT(".ToolNameWithoutToolset"));
	(void)TestTrue(TEXT("FromString_Invalid_MissingToolsetName"), Descriptor.HasError());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetDescriptorFromStringMissingToolName,
	"AI.Assistant.ToolsetDescriptor.FromString.MissingToolName",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetDescriptorFromStringMissingToolName::RunTest(
	const FString& UnusedParameters)
{
	// Test missing tool name.
	TValueOrError<FToolDescriptor, FString> Descriptor =
		FToolDescriptor::FromString(TEXT("ToolsetWithoutToolname."));
	(void)TestTrue(TEXT("FromString_Invalid_MissingToolName"), Descriptor.HasError());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetDescriptorFromStringMultipleDots,
	"AI.Assistant.ToolsetDescriptor.FromString.MultipleDots",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetDescriptorFromStringMultipleDots::RunTest(const FString& UnusedParameters)
{
	// Test valid toolset and tool name with multiple dots.
	TValueOrError<FToolDescriptor, FString> Descriptor =
		FToolDescriptor::FromString(TEXT("Complex.Toolset.Name.ToolName"));
	(void)TestTrue(TEXT("FromString_Valid_MultipleDots"), Descriptor.HasValue());
	FToolDescriptor* Value = Descriptor.TryGetValue();
	if (!Value)
	{
		return false;
	}
	(void)TestEqual(
		TEXT("FromString_Valid_MultipleDots_ToolsetName"),
		Descriptor.TryGetValue()->ToolsetName,
		TEXT("Complex.Toolset.Name"));
	(void)TestEqual(
		TEXT("FromString_Valid_MultipleDots_ToolName"),
		Descriptor.TryGetValue()->ToolName,
		TEXT("ToolName"));

	return true;
}

class FakeToolset : public IToolsetHandler
{
public:
	TFuture<TValueOrError<FJsonObject, FString>> ExecuteTool(
		const FString& ToolName, const FJsonObject& JsonInput) override
	{
		if (ToolName != TEXT("SomeTool"))
		{
			return MakeFulfilledPromise<TValueOrError<FJsonObject, FString>>(
				MakeError(FString(TEXT("Tool not found")))).GetFuture();
		}

		FJsonObject Result;
		Result.SetStringField("result", "success");
		return MakeFulfilledPromise<TValueOrError<FJsonObject, FString>>(
			MakeValue(Result)).GetFuture();
	}

	FJsonObject GetToolsetJsonSchema() const override
	{
		return FJsonObject();
	}

	FString GetToolsetName() const override
	{
		return TEXT("Fake");
	}

	FString GetToolsetVersion() const override
	{
		return TEXT("1.0");
	}
};

class AnotherFakeToolset : public FakeToolset
{
public:
	FString GetToolsetName() const override
	{
		return TEXT("AnotherFake");
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerRegistrationSuccess,
	"AI.Assistant.ToolsetRegistry.Registration.Success",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerRegistrationSuccess::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();

	// Test whether a valid toolset handler is accepted.
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerRegistrationDoubleRegistration,
	"AI.Assistant.ToolsetRegistry.Registration.DoubleRegistration",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerRegistrationDoubleRegistration::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	Registry->RegisterToolset(ValidToolsetHandler);

	// Test whether duplicate registration is rejected.
	AddExpectedError(TEXT("Toolset 'Fake' already registered"));
	(void)TestFalse(
		TEXT("RegisterToolsetHandler_Duplicate"),
		Registry->RegisterToolset(ValidToolsetHandler));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerUnregistrationSuccess,
	"AI.Assistant.ToolsetRegistry.Unregistration.Success",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerUnregistrationSuccess::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	Registry->RegisterToolset(ValidToolsetHandler);

	// Test whether unregistration of a registered toolset handler is accepted.
	(void)TestTrue(
		TEXT("UnregisterToolsetHandler_Valid"),
		Registry->UnregisterToolset(ValidToolsetHandler));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerUnregistrationUnregisteredToolset,
	"AI.Assistant.ToolsetRegistry.Unregistration.UnregisteredToolset",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerUnregistrationUnregisteredToolset::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	Registry->RegisterToolset(MakeShared<FakeToolset>());

	// Test whether unregistration of an non-registered toolset handler is rejected.
	TSharedPtr<IToolsetHandler> UnregisteredToolsetHandler = MakeShared<AnotherFakeToolset>();
	AddExpectedError(TEXT("Toolset 'AnotherFake' not registered"));
	(void)TestFalse(
		TEXT("UnregisterToolsetHandler_NotRegistered"),
		Registry->UnregisterToolset(UnregisteredToolsetHandler));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerUnregistrationDoubleUnregistration,
	"AI.Assistant.ToolsetRegistry.Unregistration.DoubleUnregistration",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerUnregistrationDoubleUnregistration::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	Registry->RegisterToolset(ValidToolsetHandler);
	Registry->UnregisterToolset(ValidToolsetHandler);

	// Test whether unregistration of an already unregistered toolset handler is rejected.
	AddExpectedError(TEXT("Toolset 'Fake' not registered"));
	(void)TestFalse(
		TEXT("UnregisterToolsetHandler_AlreadyUnregistered"),
		Registry->UnregisterToolset(ValidToolsetHandler));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerFindSuccess,
	"AI.Assistant.ToolsetRegistry.Find.Success",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerFindSuccess::RunTest(const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	TSharedPtr<IToolsetHandler> Fake = MakeShared<FakeToolset>();
	TSharedPtr<IToolsetHandler> AnotherFake = MakeShared<AnotherFakeToolset>();
	Registry->RegisterToolset(Fake);
	Registry->RegisterToolset(AnotherFake);

	// Test finding registered toolset handlers.
	TSharedPtr<IToolsetHandler>* FoundToolsetHandler = Registry->Find(TEXT("Fake"));
	(void)TestNotNull(TEXT("FindToolsetHandler_Registered_NotNull"), FoundToolsetHandler);
	if (!FoundToolsetHandler)
	{
		return false;
	}
	(void)TestEqual(TEXT("FindToolsetHandler_Registered_Correct"), *FoundToolsetHandler, Fake);

	FoundToolsetHandler = Registry->Find(TEXT("AnotherFake"));
	(void)TestNotNull(TEXT("FindToolsetHandler_AnotherRegistered_NotNull"), FoundToolsetHandler);
	if (!FoundToolsetHandler)
	{
		return false;
	}
	(void)TestEqual(
		TEXT("FindToolsetHandler_AnotherRegistered_Correct"), *FoundToolsetHandler, AnotherFake);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerFindNonexistentToolsetLogError,
	"AI.Assistant.ToolsetRegistry.Find.NonexistentToolset.LogError",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerFindNonexistentToolsetLogError::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	TSharedPtr<IToolsetHandler> Fake = MakeShared<FakeToolset>();
	Registry->RegisterToolset(Fake);
	
	// Test finding an unregistered toolset handler.
	AddExpectedError(TEXT("Toolset 'NonExistentToolset' not found"));
	TSharedPtr<IToolsetHandler>* FoundToolsetHandler =
		Registry->Find(TEXT("NonExistentToolset"), true);
	(void)TestNull(TEXT("FindToolsetHandler_Unregistered"), FoundToolsetHandler);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerFindNonexistentToolsetReturnErrorMessage,
	"AI.Assistant.ToolsetRegistry.Find.NonexistentToolset.ReturnErrorMessage",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerFindNonexistentToolsetReturnErrorMessage::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	TSharedPtr<IToolsetHandler> Fake = MakeShared<FakeToolset>();
	Registry->RegisterToolset(Fake);

	// Test finding an unregistered toolset handler with error message.
	FString ErrorMessage;
	TSharedPtr<IToolsetHandler>* FoundToolsetHandler =
		Registry->Find(TEXT("NonExistentToolset"), false, &ErrorMessage);
	(void)TestNull(
		TEXT("FindToolsetHandler_UnregisteredWithErrorMessage_Found"),
		FoundToolsetHandler);
	(void)TestEqual(
		TEXT("FindToolsetHandler_UnregisteredWithErrorMessage_ErrorMessage"),
		ErrorMessage,
		TEXT("Toolset 'NonExistentToolset' not found"));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerExecuteToolSuccess,
	"AI.Assistant.ToolsetRegistry.ExecuteTool.Success",
	AIAssistantTest::Flags);
	
bool FAIAssistantToolsetRegistryToolsetHandlerExecuteToolSuccess::RunTest(
const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();

	// Register a valid toolset handler.
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	FJsonObject InputArguments;
	InputArguments.SetStringField(TEXT("input"), TEXT("value"));

	// Test execution of a tool from the registered toolset handler.
	Registry->ExecuteTool(TEXT("Fake.SomeTool"), InputArguments)
		.Next([this](TValueOrError<FJsonObject, FString> Result)
		{
			(void)TestTrue(TEXT("ExecuteTool_SuccessValue"), Result.HasValue());
			(void)TestEqual(
				TEXT("ExecuteTool_ResultJson"),
				*Result.StealValue().GetStringField(TEXT("result")),
				TEXT("success"));
		})
		.Wait();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerExecuteToolNonexistantTool,
	"AI.Assistant.ToolsetRegistry.ExecuteTool.NonexistantTool",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerExecuteToolNonexistantTool::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();

	// Register a valid toolset handler.
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	// Test execution of an invalid tool from the registered toolset handler.
	Registry->ExecuteTool(TEXT("Fake.SomeNonexistantTool"), FJsonObject())
		.Next([this](TValueOrError<FJsonObject, FString> Result)
		{
			(void)TestTrue(TEXT("NonexistantToolset_HasError"), Result.HasError());
			(void)TestEqual(
				TEXT("ExecuteTool_InvalidTool_Message"),
				*Result.GetError(),
				TEXT("Tool not found"));
		})
		.Wait();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerExecuteToolNonexistantToolset,
	"AI.Assistant.ToolsetRegistry.ExecuteTool.NonexistantToolset",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerExecuteToolNonexistantToolset::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();

	// Register a valid toolset handler.
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	// Test execution of an invalid toolset.
	AddExpectedError(TEXT("Toolset 'InvalidTool' not found"));
	Registry->ExecuteTool(TEXT("InvalidTool.SolveHaltingProblem"), FJsonObject())
		.Next([this](TValueOrError<FJsonObject, FString> Result)
			{
				(void)TestTrue(TEXT("ExecuteTool_InvalidToolset_HasError"), Result.HasError());
				(void)TestEqual(
					TEXT("ExecuteTool_InvalidToolset_Message"),
					*Result.GetError(),
					TEXT("Toolset 'InvalidTool' not found"));
			})
		.Wait();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerExecuteToolBadToolnameFormat,
	"AI.Assistant.ToolsetRegistry.ExecuteTool.BadToolnameFormat",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerExecuteToolBadToolnameFormat::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();

	// Register a valid toolset handler.
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FakeToolset>();
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	// Test execution of an incorrectly formatted tool name.
	AddExpectedError(TEXT("Invalid tool name format. Expected format: ToolsetName.ToolName"));
	Registry->ExecuteTool(TEXT("ToolCallThatDoesNotHaveADot"), FJsonObject())
		.Next([this](TValueOrError<FJsonObject, FString> Result)
			{
				(void)TestTrue(TEXT("ExecuteTool_InvalidToolName_HasError"), Result.HasError());
				(void)TestEqual(
					TEXT("ExecuteTool_InvalidToolName_ResultJson"),
					*Result.GetError(),
					TEXT("Invalid tool name format. Expected format: ToolsetName.ToolName"));
			})
		.Wait();


	return true;
}

#endif
