// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolsetRegistry.h"

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#include "AIAssistantTestFlags.h"
#include "AIAssistantToolsetHandler.h"
#include "AIAssistantFakeToolsetHandler.h"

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
	if (TestNotNull(TEXT("FromString_Valid_FoundValue"), Value))
	{
		(void)TestEqual(TEXT("FromString_Valid_ToolsetName"), Value->ToolsetName, TEXT("ToolsetName"));
		(void)TestEqual(TEXT("FromString_Valid_ToolName"), Value->ToolName, TEXT("ToolName"));
	}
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
	(void)TestEqual(
		TEXT("FromString_Invalid_MissingDot_String"),
		Descriptor.GetError(),
		TEXT("Invalid tool name format. Expected format: ")
		TEXT("ToolsetName.ToolName, got InvalidToolNameWithoutDot"));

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
	(void)TestEqual(
		TEXT("FromString_Invalid_MissingToolsetName_String"),
		Descriptor.GetError(),
		TEXT("Invalid tool name format. Expected format: ")
		TEXT("ToolsetName.ToolName, got .ToolNameWithoutToolset"));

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
	(void)TestEqual(
		TEXT("FromString_Invalid_MissingToolName_String"),
		Descriptor.GetError(),
		TEXT("Invalid tool name format. Expected format: ")
		TEXT("ToolsetName.ToolName, got ToolsetWithoutToolname."));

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistryToolsetHandlerRegistrationSuccess,
	"AI.Assistant.ToolsetRegistry.Registration.Success",
	AIAssistantTest::Flags);

bool FAIAssistantToolsetRegistryToolsetHandlerRegistrationSuccess::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();

	// Test whether a valid toolset handler is accepted.
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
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
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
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
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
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
	Registry->RegisterToolset(MakeShared<FFakeToolset>(TEXT("Fake")));

	// Test whether unregistration of an non-registered toolset handler is rejected.
	TSharedPtr<IToolsetHandler> UnregisteredToolsetHandler =
		MakeShared<FFakeToolset>(TEXT("AnotherFake"));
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
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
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
	TSharedPtr<IToolsetHandler> Fake = MakeShared<FFakeToolset>(TEXT("Fake"));
	TSharedPtr<IToolsetHandler> AnotherFake = MakeShared<FFakeToolset>(TEXT("AnotherFake"));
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
	TSharedPtr<IToolsetHandler> Fake = MakeShared<FFakeToolset>(TEXT("Fake"));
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
	TSharedPtr<IToolsetHandler> Fake = MakeShared<FFakeToolset>(TEXT("Fake"));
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
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	FString InputArguments(TEXT(R"({\"input\": \"value\"})"));

	// Test execution of a tool from the registered toolset handler.
	Registry->ExecuteTool(TEXT("Fake.SomeTool"), InputArguments)
		.Next([this](TValueOrError<FString, FString> Result)
		{
			(void)TestTrue(TEXT("ExecuteTool_SuccessValue"), Result.HasValue());
			(void)TestEqual(
				TEXT("ExecuteTool_ResultJson"),
				Result.StealValue(),
				FFakeToolset::SUCCESSFUL_RESULT);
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
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	// Test execution of an invalid tool from the registered toolset handler.
	Registry->ExecuteTool(TEXT("Fake.SomeNonexistantTool"), FString())
		.Next([this](TValueOrError<FString, FString> Result)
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
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	// Test execution of an invalid toolset.
	AddExpectedError(TEXT("Toolset 'InvalidTool' not found"));
	Registry->ExecuteTool(TEXT("InvalidTool.SolveHaltingProblem"), FString())
		.Next([this](TValueOrError<FString, FString> Result)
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
	TSharedPtr<IToolsetHandler> ValidToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
	(void)TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ValidToolsetHandler));

	// Test execution of an incorrectly formatted tool name.
	AddExpectedError(TEXT("Invalid tool name format. Expected format: ToolsetName.ToolName"));
	Registry->ExecuteTool(TEXT("ToolCallThatDoesNotHaveADot"), FString())
		.Next([this](TValueOrError<FString, FString> Result)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	AIAssistantToolsetRegistryGetToolsetJsonSchemasEmpty,
	"AI.Assistant.ToolsetRegistry.GetToolsetJsonSchemas.Empty",
	AIAssistantTest::Flags);
bool AIAssistantToolsetRegistryGetToolsetJsonSchemasEmpty::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	// Test getting toolset JSON schemas when no toolsets are registered.
	FString Schemas = Registry->GetToolsetJsonSchemas();
	TestEqual(TEXT("GetToolsetJsonSchemas_Empty"), Schemas, TEXT("[]"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	AIAssistantToolsetRegistryGetToolsetJsonSchemasSingleTool,
	"AI.Assistant.ToolsetRegistry.GetToolsetJsonSchemas.SingleTool",
	AIAssistantTest::Flags);
bool AIAssistantToolsetRegistryGetToolsetJsonSchemasSingleTool::RunTest(
	const FString& UnusedParameters)
{
	auto Registry = MakeUnique<FToolsetRegistry>();
	auto ToolsetHandler = MakeShared<FFakeToolset>(TEXT("Fake"));
	TestTrue(
		TEXT("RegisterToolsetHandler_Valid"),
		Registry->RegisterToolset(ToolsetHandler));
	// Test getting toolset JSON schemas when one toolset is registered.
	TestEqual(
		TEXT("GetToolsetJsonSchemas_Single_ToolsetName"),
		Registry->GetToolsetJsonSchemas(),
		FString(TEXT(R"json([{"name":"Fake","tools":["Fake.SomeTool"]}])json")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	AIAssistantToolsetRegistryGetToolsetJsonSchemasMultipleTools,
	"AI.Assistant.ToolsetRegistry.GetToolsetJsonSchemas.MultipleTools",
	AIAssistantTest::Flags);
bool AIAssistantToolsetRegistryGetToolsetJsonSchemasMultipleTools::RunTest(
	const FString& UnusedParameters)
{
	TUniquePtr<FToolsetRegistry> Registry = MakeUnique<FToolsetRegistry>();
	// Register multiple valid toolset handlers.
	auto ToolsetHandler1 = MakeShared<FFakeToolset>(TEXT("Fake"));
	(void)TestTrue(
		TEXT("RegisterToolsetHandler1_Valid"),
		Registry->RegisterToolset(ToolsetHandler1));
	ToolsetHandler1->ToolPromises.Add(
		TEXT("AnotherTool"),
		MakeFulfilledPromise<TValueOrError<FString, FString>>(
			MakeValue(FFakeToolset::SUCCESSFUL_RESULT)));
	auto ToolsetHandler2 = MakeShared<FFakeToolset>(TEXT("AnotherFake"));
	(void)TestTrue(
		TEXT("RegisterToolsetHandler2_Valid"),
		Registry->RegisterToolset(ToolsetHandler2));
	ToolsetHandler2->ToolPromises.Add(
		TEXT("AnotherTool"),
		MakeFulfilledPromise<TValueOrError<FString, FString>>(
			MakeValue(FFakeToolset::SUCCESSFUL_RESULT)));
	// Test getting toolset JSON schemas when multiple toolsets are registered.
	TestTrue(
		TEXT("GetToolsetJsonSchemas_FakeToolset"),
		Registry->GetToolsetJsonSchemas().Contains(TEXT(R"json({"name":"Fake","tools":)json")));
	TestTrue(
		TEXT("GetToolsetJsonSchemas_AnotherFakeToolset"),
		Registry->GetToolsetJsonSchemas().Contains(TEXT(R"json({"name":"AnotherFake","tools":)json")));
	TestTrue(
		TEXT("GetToolsetJsonSchemas_Fake_SomeTool"),
		Registry->GetToolsetJsonSchemas().Contains(TEXT(R"json("Fake.SomeTool")json")));
	TestTrue(
		TEXT("GetToolsetJsonSchemas_Fake_SomeTool"),
		Registry->GetToolsetJsonSchemas().Contains(TEXT(R"json("Fake.AnotherTool")json")));
	TestTrue(
		TEXT("GetToolsetJsonSchemas_Fake_SomeTool"),
		Registry->GetToolsetJsonSchemas().Contains(TEXT(R"json("AnotherFake.SomeTool")json")));
	TestTrue(
		TEXT("GetToolsetJsonSchemas_Fake_SomeTool"),
		Registry->GetToolsetJsonSchemas().Contains(TEXT(R"json("AnotherFake.AnotherTool")json")));
	return true;
}

BEGIN_DEFINE_SPEC(
	FAIAssistantToolsetRegistryOnToolsetRegisteredCallbackSpec,
	"AI.Assistant.ToolsetRegistry.OnToolsetRegisteredCallback",
	AIAssistantTest::Flags)
	TUniquePtr<FToolsetRegistry> Registry;
END_DEFINE_SPEC(FAIAssistantToolsetRegistryOnToolsetRegisteredCallbackSpec)

void FAIAssistantToolsetRegistryOnToolsetRegisteredCallbackSpec::Define()
{
	BeforeEach([this]()
	{
		Registry = MakeUnique<FToolsetRegistry>();
	});

	AfterEach([this]()
	{
		Registry.Reset();
	});

	Describe("RegisterOnToolsetRegisteredCallback", [this]()
	{
		It("calls registered callbacks when a toolset is registered", [this]()
		{
			int32 CallCount = 0;
			auto RaiiHandle = FDelegateHandleRaii::Create(
				Registry->OnToolsetRegistered(),
				Registry->OnToolsetRegistered().AddLambda([&]() { ++CallCount; }));

			TestEqual(TEXT("CallCount_Initial"), CallCount, 0);

			(void)Registry->RegisterToolset(MakeShared<FFakeToolset>(TEXT("Fake")));

			TestEqual(TEXT("CallCount_AfterRegisterToolset"), CallCount, 1);
		});

		It("calls registered callbacks when a toolset is unregistered", [this]()
		{
			int32 CallCount = 0;
			auto RaiiHandle = FDelegateHandleRaii::Create(
				Registry->OnToolsetRegistered(),
				Registry->OnToolsetRegistered().AddLambda([&]() { ++CallCount; }));

			TSharedPtr<IToolsetHandler> Toolset = MakeShared<FFakeToolset>(TEXT("Fake"));
			(void)Registry->RegisterToolset(Toolset);
			TestEqual(TEXT("CallCount_AfterRegisterToolset"), CallCount, 1);

			(void)Registry->UnregisterToolset(Toolset);
			TestEqual(TEXT("CallCount_AfterUnregisterToolset"), CallCount, 2);
		});
	});
}

#endif
