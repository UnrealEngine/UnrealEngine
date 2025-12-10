// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolsetTest.h"

#include "CoreMinimal.h"

#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "JsonDomBuilder.h"
#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"

#include "Tests/AIAssistantTestFlags.h"
#include "AIAssistantBPToolsetRegistry.h"
#include "AIAssistantLog.h"


#if WITH_DEV_AUTOMATION_TESTS

const FString FakeToolsetName(TEXT("FakeToolset"));
const FString FakeToolset2Name(TEXT("FakeToolset2"));
const FString FakeToolsetInput(TEXT(R"({"inString":"hello"})"));
const FString FakeToolName(TEXT("SimpleTool"));

// Wrapper for creating and cleaning up UObjects.
template<typename T>class ToolsetContainer
{
public:
	ToolsetContainer()
	{
		Instance = NewObject<T>();
	}

	~ToolsetContainer()
	{
		Instance->MarkAsGarbage();
		Instance = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	TObjectPtr<T> operator*() const
	{
		return Instance;
	}

private:
	TObjectPtr<T> Instance;
};

// Test that toolset class creation registers toolset and destroy unregisters toolset.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegistersOnCreateAndDestroy,
	"AI.Assistant.Toolset.RegistersOnCreateAndDestroy",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetRegistersOnCreateAndDestroy::RunTest(const FString& UnusedParameters)
{
	// Ensure clean registry.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	UAIAssistantToolsetRegistry::UnregisterToolsetByName(FakeToolsetName);

	TestFalse("No toolsets registered to start.",
			  UAIAssistantToolsetRegistry::IsToolsetRegistered(FakeToolsetName));
	{
		ToolsetContainer<UFakeToolset> Container;
		TestTrue("Toolset registered after class instance created.",
				 UAIAssistantToolsetRegistry::IsToolsetRegistered(FakeToolsetName));
	}
	TestFalse("Toolset is unregistered after class instance destroyed.",
			  UAIAssistantToolsetRegistry::IsToolsetRegistered(FakeToolsetName));

	return true;
}

// Test that toolset can return its name, version, and description.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetCanGetValues,
	"AI.Assistant.Toolset.CanGetValues",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetCanGetValues::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	ToolsetContainer<UFakeToolset> Container;
	TObjectPtr<UFakeToolset> Instance = *Container;
	TestEqual("Toolset returns its own name",
			  Instance->GetName(), FakeToolsetName);
	TestEqual("Toolset returns default non-overridden version",
			  Instance->GetVersion(), UAIAssistantToolset::DEFAULT_TOOLSET_VERSION);
	TestEqual("Toolset returns description from class definition",
			  Instance->GetDescription(), FString(TEXT("Fake Toolset that does nothing.")));
	return true;
}

// Test that overriding toolset properties for version works properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetCanOverrideProperties,
	"AI.Assistant.Toolset.CanOverrideProperties",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetCanOverrideProperties::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	ToolsetContainer<UFakeToolset2> Container;
	TObjectPtr<UFakeToolset2> Instance = *Container;
	TestEqual("Toolset returns its own name",
			  Instance->GetName(), FakeToolset2Name);
	TestEqual("Toolset returns overridden version",
			  Instance->GetVersion(), UFakeToolset2::MY_VERSION);
	TestEqual("Toolset returns description from class definition",
			  Instance->GetDescription(),
			  FString(TEXT("Fake Toolset that does nothing except update version.")));
	return true;
}

TSharedPtr<FJsonObject> GetFakeToolsetSchema(const TObjectPtr<UFakeToolset> Toolset)
{
	FJsonDomBuilder::FObject SchemaBuilder;

	SchemaBuilder.Set(TEXT("name"), Toolset->GetName());
	SchemaBuilder.Set(TEXT("version"), Toolset->GetVersion());
	SchemaBuilder.Set(TEXT("description"), Toolset->GetDescription());

	FJsonDomBuilder::FArray ToolsArray;
	{
		FJsonDomBuilder::FObject ToolEntry;
		ToolEntry.Set(TEXT("type"), TEXT("object"));
		ToolEntry.Set(TEXT("description"), TEXT("Simple tool that does nothing."));
		ToolEntry.Set(TEXT("name"), TEXT("FakeToolset.SimpleTool"));
		{
			FJsonDomBuilder::FObject InputSchema;
			InputSchema.Set(TEXT("type"), TEXT("object"));
			FJsonDomBuilder::FObject SchemaProps;
			FJsonDomBuilder::FObject SchemaPropsType;
			SchemaPropsType.Set(TEXT("type"), TEXT("string"));
			SchemaProps.Set(TEXT("inString"), SchemaPropsType);
			InputSchema.Set(TEXT("properties"), SchemaProps);
			FJsonDomBuilder::FArray RequiredArray;
			RequiredArray.Add(TEXT("inString"));
			InputSchema.Set(TEXT("required"), RequiredArray);
			ToolEntry.Set(TEXT("inputSchema"), InputSchema);
		}
		{
			FJsonDomBuilder::FObject OutputSchema;
			OutputSchema.Set(TEXT("type"), TEXT("object"));
			FJsonDomBuilder::FObject SchemaProps;
			FJsonDomBuilder::FObject SchemaPropsType;
			SchemaPropsType.Set(TEXT("type"), TEXT("string"));
			SchemaProps.Set(TEXT("returnValue"), SchemaPropsType);
			OutputSchema.Set(TEXT("properties"), SchemaProps);
			FJsonDomBuilder::FArray RequiredArray;
			RequiredArray.Add(TEXT("returnValue"));
			OutputSchema.Set(TEXT("required"), RequiredArray);
			ToolEntry.Set(TEXT("outputSchema"), OutputSchema);
		}
		ToolsArray.Add(ToolEntry);
	}
	SchemaBuilder.Set(TEXT("tools"), ToolsArray);
	return SchemaBuilder.AsJsonObject();
}

// Test that toolset can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchema,
	"AI.Assistant.Toolset.GetSchema",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchema::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ToolsetContainer<UFakeToolset> Container;
	TObjectPtr<UFakeToolset> Instance = *Container;

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetSchema(Instance);

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Instance->GetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset can unregister and re-register itself properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegisterUnregisterItself,
	"AI.Assistant.Toolset.RegisterUnregisterItself",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetRegisterUnregisterItself::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ToolsetContainer<UFakeToolset> Container;
	TObjectPtr<UFakeToolset> Instance = *Container;

	TestTrue("Toolset registered after class instance created.",
			  UAIAssistantToolsetRegistry::IsToolsetRegistered(FakeToolsetName));
	Instance->Unregister();
	TestFalse("Toolset unregistered after unregistering itself.",
			  UAIAssistantToolsetRegistry::IsToolsetRegistered(FakeToolsetName));
	Instance->Register();
	TestTrue("Toolset registered after re-registering itself.",
			  UAIAssistantToolsetRegistry::IsToolsetRegistered(FakeToolsetName));
	return true;
}

// Test that invoking a tool from a toolset calls the right method and returns the expected result.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteTool,
	"AI.Assistant.Toolset.ExecuteTool",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteTool::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ToolsetContainer<UFakeToolset> Container;

	FString OutResult;
	FString OutError;
	FString InputString = FakeToolsetInput;

	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, InputString, OutResult, OutError);
	TestTrue("Tool execution returns no error", OutError.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":"hello"})"));
	TestEqual("Tool execution returns expected output", OutResult, ExpectedOutput);
	return true;
}

// Test that invoking a tool from an invalid toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolInvalidToolset,
	"AI.Assistant.Toolset.ExecuteToolInvalidToolset",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolInvalidToolset::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ToolsetContainer<UFakeToolset> Container;

	FString OutResult;
	FString OutError;
	FString InputString = FakeToolsetInput;

	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UAIAssistantToolsetRegistry::ExecuteTool(
		FString("FakeToolsetInvalid"), FakeToolName, InputString, OutResult, OutError);
	TestFalse("Tool execution with invalid toolset name returns error", OutError.IsEmpty());
	return true;
}

// Test that invoking a tool with an invalid tool name errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolInvalidToolname,
	"AI.Assistant.Toolset.ExecuteToolInvalidToolname",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolInvalidToolname::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ToolsetContainer<UFakeToolset> Container;

	FString OutResult;
	FString OutError;
	FString InputString = FakeToolsetInput;

	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("SimpleToolInvalid"), InputString, OutResult, OutError);
	TestFalse("Tool execution with invalid tool name returns error", OutError.IsEmpty());
	return true;
}

// Test that invoking a tool with an existing but invalid tool name errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolExistingButInvalidToolname,
	"AI.Assistant.Toolset.ExecuteToolExistingButInvalidToolname",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolExistingButInvalidToolname::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ToolsetContainer<UFakeToolset> Container;

	FString OutResult;
	FString OutError;
	FString InputString = FakeToolsetInput;

	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("Register"), InputString, OutResult, OutError);
	TestFalse("Tool execution with invalid tool name returns error", OutError.IsEmpty());
	return true;
}

// Test that invoking a tool with a valid but unregistered toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolUnregisteredToolset,
	"AI.Assistant.Toolset.ExecuteToolUnregisteredToolset",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolUnregisteredToolset::RunTest(const FString& UnusedParameters)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ToolsetContainer<UFakeToolset> Container;

	FString OutResult;
	FString OutError;
	FString InputString = FakeToolsetInput;

	TObjectPtr<UFakeToolset> Instance = *Container;
	Instance->Unregister();

	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, InputString, OutResult, OutError);
	TestFalse("Tool execution with unregistered toolset returns error", OutError.IsEmpty());
	return true;
}

// Run python tests
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetPythonTests,
	"AI.Assistant.Toolset.PythonTests",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetPythonTests::RunTest(const FString& UnusedParameters)
{
	if (!IPythonScriptPlugin::Get()->IsPythonAvailable())
	{
		return true;
	}

	FPythonCommandEx PythonCommand = FPythonCommandEx();
	PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;
	PythonCommand.Command = TEXT("import ai_assistant.tests; ai_assistant.tests.run_tests()");
	return IPythonScriptPlugin::Get()->ExecPythonCommandEx(PythonCommand);
}

#endif	// WITH_DEV_AUTOMATION_TESTS

