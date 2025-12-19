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

#include "AIAssistantBPToolsetRegistry.h"
#include "AIAssistantLog.h"
#include "Tests/AIAssistantTestSchemaBuilder.h"
#include "Tests/AIAssistantTestFlags.h"


#if WITH_DEV_AUTOMATION_TESTS

const FString FakeToolsetName(TEXT("FakeToolset"));
const FString FakeToolsetUpdatesVersionName(TEXT("FakeToolsetUpdatesVersion"));
const FString FakeToolsetInput(TEXT(R"({"inString":"hello"})"));
const FString FakeToolName(TEXT("SimpleTool"));
const FString ReturnValueName(TEXT("returnValue"));

// Wrapper for creating and cleaning up UObjects.
template<typename T>class ToolsetContainer
{
public:
	ToolsetContainer()
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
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

	FString Input;
	FString Result;
	FString Error;

private:
	TObjectPtr<T> Instance;
};

TSharedPtr<FJsonObject> UFakeToolset::GetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(GetName(), GetVersion(), GetDescription());

	FJsonDomBuilder::FObject InputSchema = MakeSchema();
	FJsonDomBuilder::FObject Properties;

	FString ParamName = TEXT("inString");

	Properties.Set(ParamName, MakeProperty(TEXT("string")));
	AddPropertiesToSchema(InputSchema, Properties);
	AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName}));

	FJsonDomBuilder::FObject OutputSchema = MakeSchema();
	AddPropertiesToSchema(OutputSchema, MakeNamedProperty(ReturnValueName, TEXT("string")));
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("FakeToolset.SimpleTool"), TEXT("Simple tool that does nothing."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> UFakeToolsetWithDefaultParams::GetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(GetName(), GetVersion(), GetDescription());

	FJsonDomBuilder::FObject InputSchema = MakeSchema();
	FJsonDomBuilder::FObject Properties;

	FString ParamName1 = TEXT("inString");
	FString ParamName2 = TEXT("inValue");

	Properties.Set(ParamName1, MakeProperty(TEXT("string")));
	Properties.Set(ParamName2, MakeProperty(TEXT("integer"), MakeShared<FJsonValueNumber>(42)));
	AddPropertiesToSchema(InputSchema, Properties);
	AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName1}));

	FJsonDomBuilder::FObject OutputSchema = MakeSchema();
	AddPropertiesToSchema(OutputSchema, MakeNamedProperty(ReturnValueName, TEXT("string")));
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("FakeToolsetWithDefaultParams.ToolWithDefaults"),
		TEXT("Method with some params with default values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> UFakeToolsetWithNoTools::GetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(GetName(), GetVersion(), GetDescription());

	FJsonDomBuilder::FArray ToolsArray;
	SchemaBuilder.Set(TEXT("tools"), ToolsArray);
	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> UFakeToolsetWithArrayParams::GetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(GetName(), GetVersion(), GetDescription());

	FJsonDomBuilder::FObject InputSchema = MakeSchema();

	FString ParamName1 = TEXT("arrayParamOne");
	FString ParamName2 = TEXT("arrayParamTwo");

	FJsonDomBuilder::FObject InputProperties;
	InputProperties.Set(ParamName1, MakeArrayProperty(TEXT("integer")));
	InputProperties.Set(ParamName2, MakeArrayProperty(TEXT("string")));
	AddPropertiesToSchema(InputSchema, InputProperties);
	AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName1, ParamName2}));

	FJsonDomBuilder::FObject OutputSchema = MakeSchema();
	FJsonDomBuilder::FObject OutputProperties;
	OutputProperties.Set(ReturnValueName, MakeArrayProperty(TEXT("number")));
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("FakeToolsetWithArrayParams.ToolWithArrays"),
		TEXT("Method with some params with TArray values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> UFakeToolsetWithSetParams::GetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(GetName(), GetVersion(), GetDescription());

	FJsonDomBuilder::FObject InputSchema = MakeSchema();

	FString ParamName1 = TEXT("setParamOne");
	FString ParamName2 = TEXT("setParamTwo");

	FJsonDomBuilder::FObject InputProperties;
	InputProperties.Set(ParamName1, MakeSetProperty(TEXT("integer")));
	InputProperties.Set(ParamName2, MakeSetProperty(TEXT("string")));
	AddPropertiesToSchema(InputSchema, InputProperties);
	AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName1, ParamName2}));

	FJsonDomBuilder::FObject OutputSchema = MakeSchema();
	FJsonDomBuilder::FObject OutputProperties;
	OutputProperties.Set(ReturnValueName, MakeSetProperty(TEXT("number")));
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("FakeToolsetWithSetParams.ToolWithSets"),
		TEXT("Method with some params with TSet values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> UFakeToolsetWithMapParams::GetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(GetName(), GetVersion(), GetDescription());

	FJsonDomBuilder::FObject InputSchema = MakeSchema();

	FString ParamName1 = TEXT("mapParamOne");
	FString ParamName2 = TEXT("mapParamTwo");

	FJsonDomBuilder::FObject InputProperties;
	InputProperties.Set(ParamName1, MakeMapProperty(TEXT("integer")));
	InputProperties.Set(ParamName2, MakeMapProperty(TEXT("string")));
	AddPropertiesToSchema(InputSchema, InputProperties);
	AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName1, ParamName2}));

	FJsonDomBuilder::FObject OutputSchema = MakeSchema();
	FJsonDomBuilder::FObject OutputProperties;
	OutputProperties.Set(ReturnValueName, MakeMapProperty(TEXT("number")));
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("FakeToolsetWithMapParams.ToolWithMaps"),
		TEXT("Method with some params with TMap values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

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

// Test that toolset with no tools fails to register.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetNoToolsRegistrationRejected,
	"AI.Assistant.Toolset.NoToolsRegistrationRejected",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetNoToolsRegistrationRejected::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetWithNoTools> Container;
	TObjectPtr<UFakeToolsetWithNoTools> Instance = *Container;
	TestFalse("Toolset with no tools is not registered.",
			  UAIAssistantToolsetRegistry::IsToolsetRegistered(Instance->GetName()));
	Instance->Register();
	TestFalse("Toolset with no tools is not registered when asking explicitly.",
			  UAIAssistantToolsetRegistry::IsToolsetRegistered(Instance->GetName()));
	return true;
}

// Test that toolset can return its name, version, and description.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetCanGetValues,
	"AI.Assistant.Toolset.CanGetValues",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetCanGetValues::RunTest(const FString& UnusedParameters)
{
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
	ToolsetContainer<UFakeToolsetUpdatesVersion> Container;
	TObjectPtr<UFakeToolsetUpdatesVersion> Instance = *Container;
	TestEqual("Toolset returns its own name",
			  Instance->GetName(), FakeToolsetUpdatesVersionName);
	TestEqual("Toolset returns overridden version",
			  Instance->GetVersion(), UFakeToolsetUpdatesVersion::MY_VERSION);
	TestEqual("Toolset returns description from class definition",
			  Instance->GetDescription(),
			  FString(TEXT("Fake Toolset that does nothing except update version.")));
	return true;
}

// Test that toolset can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchema,
	"AI.Assistant.Toolset.GetSchema",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchema::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolset> Container;
	TObjectPtr<UFakeToolset> Instance = *Container;

	TSharedPtr<FJsonObject> ExpectedSchema = Instance->GetExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Instance->GetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with default values can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchemaWithDefaultParams,
	"AI.Assistant.Toolset.GetSchemaWithDefaultParams",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchemaWithDefaultParams::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetWithDefaultParams> Container;
	TObjectPtr<UFakeToolsetWithDefaultParams> Instance = *Container;

	TSharedPtr<FJsonObject> ExpectedSchema = Instance->GetExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Instance->GetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with no tools can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchemaWithNoTools,
	"AI.Assistant.Toolset.GetSchemaWithNoTools",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchemaWithNoTools::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetWithNoTools> Container;
	TObjectPtr<UFakeToolsetWithNoTools> Instance = *Container;

	TSharedPtr<FJsonObject> ExpectedSchema = Instance->GetExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Instance->GetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with array params can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchemaWithArrayParams,
	"AI.Assistant.Toolset.GetSchemaWithArrayParams",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchemaWithArrayParams::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetWithArrayParams> Container;
	TObjectPtr<UFakeToolsetWithArrayParams> Instance = *Container;

	TSharedPtr<FJsonObject> ExpectedSchema = Instance->GetExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Instance->GetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with map params can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchemaWithMapParams,
	"AI.Assistant.Toolset.GetSchemaWithMapParams",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchemaWithMapParams::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetWithMapParams> Container;
	TObjectPtr<UFakeToolsetWithMapParams> Instance = *Container;

	TSharedPtr<FJsonObject> ExpectedSchema = Instance->GetExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Instance->GetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with set params can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchemaWithSetParams,
	"AI.Assistant.Toolset.GetSchemaWithSetParams",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchemaWithSetParams::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetWithSetParams> Container;
	TObjectPtr<UFakeToolsetWithSetParams> Instance = *Container;

	TSharedPtr<FJsonObject> ExpectedSchema = Instance->GetExpectedSchema();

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
	ToolsetContainer<UFakeToolset> Container;
	Container.Input = FakeToolsetInput;

	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, Container.Input, Container.Result, Container.Error);
	TestTrue("Tool execution returns no error", Container.Error.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":"hello"})"));
	TestEqual("Tool execution returns expected output", Container.Result, ExpectedOutput);
	return true;
}

// Test that invoking a tool from an invalid toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolInvalidToolset,
	"AI.Assistant.Toolset.ExecuteToolInvalidToolset",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolInvalidToolset::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolset> Container;
	Container.Input = FakeToolsetInput;

	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UAIAssistantToolsetRegistry::ExecuteTool(
		FString("FakeToolsetInvalid"), FakeToolName, Container.Input, Container.Result, Container.Error);
	TestFalse("Tool execution with invalid toolset name returns error", Container.Error.IsEmpty());
	return true;
}

// Test that invoking a tool with an invalid tool name errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolInvalidToolname,
	"AI.Assistant.Toolset.ExecuteToolInvalidToolname",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolInvalidToolname::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolset> Container;
	Container.Input = FakeToolsetInput;

	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("SimpleToolInvalid"), Container.Input, Container.Result, Container.Error);
	TestFalse("Tool execution with invalid tool name returns error", Container.Error.IsEmpty());
	return true;
}

// Test that invoking a tool with an existing but invalid tool name errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolExistingButInvalidToolname,
	"AI.Assistant.Toolset.ExecuteToolExistingButInvalidToolname",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolExistingButInvalidToolname::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolset> Container;
	Container.Input = FakeToolsetInput;

	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("Register"), Container.Input, Container.Result, Container.Error);
	TestFalse("Tool execution with invalid tool name returns error", Container.Error.IsEmpty());
	return true;
}

// Test that invoking a tool with a valid but unregistered toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolUnregisteredToolset,
	"AI.Assistant.Toolset.ExecuteToolUnregisteredToolset",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolUnregisteredToolset::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolset> Container;
	Container.Input = FakeToolsetInput;

	TObjectPtr<UFakeToolset> Instance = *Container;
	Instance->Unregister();

	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, Container.Input, Container.Result, Container.Error);
	TestFalse("Tool execution with unregistered toolset returns error", Container.Error.IsEmpty());
	return true;
}

// Test that querying toolsets thru registry handler work as expected.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetQueryFromRegistryHandler,
	"AI.Assistant.Toolset.QueryFromRegistryHandler",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetQueryFromRegistryHandler::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolset> Container;
	TObjectPtr<UFakeToolset> Instance = *Container;

	auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("Registry handler test"));
	TestTrue("Can access AI Assistant subsystem", AssistantSubsystem.HasValue());

	TSharedPtr<UE::AIAssistant::IToolsetHandler>* RegisteredHandlerPtr =
		AssistantSubsystem.GetValue()->ToolsetRegistry.Find(FakeToolsetName);
	TSharedPtr<UE::AIAssistant::IToolsetHandler> RegisteredHandler =
			(RegisteredHandlerPtr) ? *RegisteredHandlerPtr : nullptr;
	TestTrue("Registered toolset handler found", RegisteredHandler.IsValid());

	TestEqual("Toolset registry handler returns name properly",
			  Instance->GetName(), RegisteredHandler->GetToolsetName());
	TestEqual("Toolset registry handler returns version properly",
			  Instance->GetVersion(), RegisteredHandler->GetToolsetVersion());
	TestEqual("Toolset registry handler returns JSON schema properly",
			  Instance->GetJsonSchema(), RegisteredHandler->GetToolsetJsonSchema());
	return true;
}

// Test that using registry handler to query toolsets that update version in postinit work as expected.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetQueryFromRegistryHandlerUpdatedVersion,
	"AI.Assistant.Toolset.QueryFromRegistryHandlerUpdatedVersion",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetQueryFromRegistryHandlerUpdatedVersion::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetUpdatesVersion> Container;
	TObjectPtr<UFakeToolsetUpdatesVersion> Instance = *Container;

	auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("Registry handler test"));
	TestTrue("Can access AI Assistant subsystem", AssistantSubsystem.HasValue());

	TSharedPtr<UE::AIAssistant::IToolsetHandler>* RegisteredHandlerPtr =
		AssistantSubsystem.GetValue()->ToolsetRegistry.Find(FakeToolsetUpdatesVersionName);
	TSharedPtr<UE::AIAssistant::IToolsetHandler> RegisteredHandler =
			(RegisteredHandlerPtr) ? *RegisteredHandlerPtr : nullptr;
	TestTrue("Registered toolset handler found", RegisteredHandler.IsValid());

	TestEqual("Toolset registry handler returns name properly",
			  Instance->GetName(), RegisteredHandler->GetToolsetName());
	TestEqual("Toolset registry handler returns version properly",
			  Instance->GetVersion(), RegisteredHandler->GetToolsetVersion());
	TestEqual("Toolset registry handler returns JSON schema properly",
			  Instance->GetJsonSchema(), RegisteredHandler->GetToolsetJsonSchema());
	return true;
}

// Test that invoking a tool with default values for params provides the proper default value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolWithDefaultParam,
	"AI.Assistant.Toolset.ExecuteToolWithDefaultParam",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolWithDefaultParam::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolsetWithDefaultParams> Container;
	Container.Input = FakeToolsetInput;

	UAIAssistantToolsetRegistry::ExecuteTool(
		FString("FakeToolsetWithDefaultParams"), FString("ToolWithDefaults"), Container.Input, Container.Result, Container.Error);
	TestTrue("Tool execution with default param returns without error", Container.Error.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":"hello: 42"})"));
	TestEqual("Tool execution returns expected output", Container.Result, ExpectedOutput);

	return true;
}

// Test that invoking a tool with params that don't match input schema errors properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolWithBadInput,
	"AI.Assistant.Toolset.ExecuteToolWithBadInput",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolWithBadInput::RunTest(const FString& UnusedParameters)
{
	ToolsetContainer<UFakeToolset> Container;
	Container.Input = TEXT(R"({"not_expected":"bad_value"})");

	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, Container.Input, Container.Result, Container.Error);
	TestFalse("Tool execution with invalid param returns with error", Container.Error.IsEmpty());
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

