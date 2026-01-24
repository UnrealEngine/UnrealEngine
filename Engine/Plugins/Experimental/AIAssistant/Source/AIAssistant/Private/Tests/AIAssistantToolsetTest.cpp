// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolsetTest.h"

#include "CoreMinimal.h"

#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "JsonDomBuilder.h"
#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"

#include "AIAssistantLog.h"
#include "AIAssistantBPToolsetRegistry.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantToolset.h"
#include "Tests/AIAssistantTestSchemaBuilder.h"
#include "Tests/AIAssistantTestFlags.h"


#if WITH_DEV_AUTOMATION_TESTS
const FString FakeToolsetName(TEXT("FakeToolset"));
const FString FakeToolsetUpdatesVersionName(TEXT("FakeToolsetUpdatesVersion"));
const FString FakeToolsetInput(TEXT(R"({"inString":"hello"})"));
const FString FakeToolName(TEXT("SimpleTool"));
const FString ReturnValueName(TEXT("returnValue"));
const FString ErrorValueName(TEXT("error"));

class ToolsetRegistryContainer
{
  public:
	ToolsetRegistryContainer(UClass* InToolsetClass)
		: ToolsetClass(InToolsetClass)
	{
		UAIAssistantToolsetRegistry::RegisterToolsetClass(ToolsetClass);
	}

	~ToolsetRegistryContainer()
	{
		UAIAssistantToolsetRegistry::UnregisterToolsetClass(ToolsetClass);
	}

	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> ToolsetHandler()
	{
		auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("Test Register"));
		if (AssistantSubsystem.HasValue() && ToolsetClass)
		{
			FString ToolsetName = ToolsetClass->GetName();

			TSharedPtr<UE::AIAssistant::IToolsetHandler>* PtrToHandler =
				AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName);
			if (PtrToHandler)
			{
				return StaticCastSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper>(*PtrToHandler);
			}
		}
		return nullptr;
	}

	UClass* ToolsetClass;
};

TSharedPtr<FJsonObject> GetFakeToolsetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("FakeToolset")), FString("1.0"), FString(TEXT("Fake Toolset that does nothing.")));


	FJsonDomBuilder::FArray ToolsArray;
	// Add SimpleTool
	{
		FJsonDomBuilder::FObject InputSchema = MakeSchema();
		FJsonDomBuilder::FObject Properties;

		FString ParamName = TEXT("inString");
		Properties.Set(ParamName, MakeProperty(TEXT("string")));
		AddPropertiesToSchema(InputSchema, Properties);
		AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName}));

		FJsonDomBuilder::FObject OutputSchema = MakeSchema();
		FJsonDomBuilder::FObject OutputProperties;
		OutputProperties.Set(ReturnValueName, MakeProperty(TEXT("string")));
		OutputProperties.Set(ErrorValueName, MakeProperty(TEXT("string")));
		AddPropertiesToSchema(OutputSchema, OutputProperties);
		AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

		FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
			TEXT("FakeToolset.SimpleTool"), TEXT("Simple tool that does nothing."),
			InputSchema, OutputSchema);

		AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);
	}

	// Add SimpleNoReturnTool
	{
		FJsonDomBuilder::FObject InputSchema = MakeSchema();
		FJsonDomBuilder::FObject Properties;

		FString ParamName = TEXT("inString");
		Properties.Set(ParamName, MakeProperty(TEXT("string")));
		AddPropertiesToSchema(InputSchema, Properties);
		AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName}));

		FJsonDomBuilder::FObject OutputSchema = MakeSchema();
		FJsonDomBuilder::FObject OutputProperties;
		FJsonDomBuilder::FObject NullPropertyType;
		NullPropertyType.Set(TEXT("type"), nullptr);
		OutputProperties.Set(ReturnValueName, NullPropertyType);
		OutputProperties.Set(ErrorValueName, MakeProperty(TEXT("string")));
		AddPropertiesToSchema(OutputSchema, OutputProperties);

		FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
			TEXT("FakeToolset.SimpleNoReturnTool"), TEXT("Simple tool that does nothing and returns nothing."),
			InputSchema, OutputSchema);

		AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);
	}

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> GetFakeToolsetWithDefaultParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("FakeToolsetWithDefaultParams")), FString("1.0"),
		FString(TEXT("Fake Toolset that has method with default parameters.")));

	FJsonDomBuilder::FObject InputSchema = MakeSchema();
	FJsonDomBuilder::FObject Properties;

	FString ParamName1 = TEXT("inString");
	FString ParamName2 = TEXT("inValue");

	Properties.Set(ParamName1, MakeProperty(TEXT("string")));
	Properties.Set(ParamName2, MakeProperty(TEXT("integer"), MakeShared<FJsonValueNumber>(42)));
	AddPropertiesToSchema(InputSchema, Properties);
	AddRequiredListToSchema(InputSchema, TArray<FString>({ParamName1}));

	FJsonDomBuilder::FObject OutputSchema = MakeSchema();
	FJsonDomBuilder::FObject OutputProperties;
	OutputProperties.Set(ReturnValueName, MakeProperty(TEXT("string")));
	OutputProperties.Set(ErrorValueName, MakeProperty(TEXT("string")));
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("FakeToolsetWithDefaultParams.ToolWithDefaults"),
		TEXT("Method with some params with default values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> GetFakeToolsetWithArrayParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("FakeToolsetWithArrayParams")), FString("1.0"),
		FString(TEXT("Fake Toolset that has method with TArray parameters.")));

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
	OutputProperties.Set(ErrorValueName, MakeProperty(TEXT("string")));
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

TSharedPtr<FJsonObject> GetFakeToolsetWithSetParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("FakeToolsetWithSetParams")), FString("1.0"),
		FString(TEXT("Fake Toolset that has method with TSet parameters.")));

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
	OutputProperties.Set(ErrorValueName, MakeProperty(TEXT("string")));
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

TSharedPtr<FJsonObject> GetFakeToolsetWithMapParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("FakeToolsetWithMapParams")), FString("1.0"),
		FString(TEXT("Fake Toolset that has method with TMap parameters.")));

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
	OutputProperties.Set(ErrorValueName, MakeProperty(TEXT("string")));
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

// Test that registering with null toolset class input fails properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegisterNullClass,
	"AI.Assistant.Toolset.RegisterNullClass",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetRegisterNullClass::RunTest(const FString& UnusedParameters)
{
	AddExpectedError(TEXT("Cannot register null toolset class"), EAutomationExpectedErrorFlags::Contains);
	ToolsetRegistryContainer Container(nullptr);
	TestTrue("Null toolset class", Container.ToolsetClass == nullptr);

	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Null toolset wrapper", Toolset == nullptr);

	return true;
}

// Test that wrapper with null toolset class input fails properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetWrapperNullClass,
	"AI.Assistant.Toolset.WrapperNullClass",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetWrapperNullClass::RunTest(const FString& UnusedParameters)
{
	UE::AIAssistant::FToolsetLibraryWrapper Wrapper(nullptr);
	TestFalse("Invalid toolset wrapper with null toolset", Wrapper.HasValidTools());
	return true;
}

// Test that toolset can unregister and re-register itself properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetRegisterUnregisterToolset,
	"AI.Assistant.Toolset.RegisterUnregisterToolset",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetRegisterUnregisterToolset::RunTest(const FString& UnusedParameters)
{
	UClass* ToolsetClass = UFakeToolset::StaticClass();

	TestFalse("Toolset unregistered before registering itself.",
			  UAIAssistantToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));

	// Scope for registration of ToolsetClass.
	{
		ToolsetRegistryContainer Container(ToolsetClass);
		TestTrue("Toolset registered after registering itself.",
				 UAIAssistantToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));

		UAIAssistantToolsetRegistry::UnregisterToolsetClass(ToolsetClass);
		TestFalse("Toolset unregistered after unregistering itself.",
				  UAIAssistantToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));

		UAIAssistantToolsetRegistry::RegisterToolsetClass(ToolsetClass);
		TestTrue("Toolset registered after re-registering itself.",
				 UAIAssistantToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));
	}
	return true;
}

// Test that toolset with no tools fails to register.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetNoToolsRegistrationRejected,
	"AI.Assistant.Toolset.NoToolsRegistrationRejected",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetNoToolsRegistrationRejected::RunTest(const FString& UnusedParameters)
{
	UClass* ToolsetClass = UFakeToolsetWithNoTools::StaticClass();

	ToolsetRegistryContainer Container(ToolsetClass);
	TestFalse("Toolset with no tools is not registered.",
			  UAIAssistantToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));
	return true;
}

// Test that toolset can return its name, version, and description.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetCanGetValues,
	"AI.Assistant.Toolset.CanGetValues",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetCanGetValues::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	TestEqual("Toolset returns its own name",
			  Toolset->GetToolsetName(), FakeToolsetName);
	TestEqual("Toolset returns default non-overridden version",
			  Toolset->GetToolsetVersion(), FString("1.0"));
	TestEqual("Toolset returns description from class definition",
			  Toolset->GetToolsetDescription(), FString(TEXT("Fake Toolset that does nothing.")));
	return true;
}

// Test that toolset can return a basic schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetGetSchema,
	"AI.Assistant.Toolset.GetSchema",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetGetSchema::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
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
	ToolsetRegistryContainer Container(UFakeToolsetWithDefaultParams::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithDefaultParamsExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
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
	ToolsetRegistryContainer Container(UFakeToolsetWithArrayParams::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithArrayParamsExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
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
	ToolsetRegistryContainer Container(UFakeToolsetWithMapParams::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithMapParamsExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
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
	ToolsetRegistryContainer Container(UFakeToolsetWithSetParams::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithSetParamsExpectedSchema();

	FString ExpectedSchemaJson;
	FJsonSerializer::Serialize(
		ExpectedSchema.ToSharedRef(),
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ExpectedSchemaJson));
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that invoking a tool from a toolset calls the right method and returns the expected result.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteTool,
	"AI.Assistant.Toolset.ExecuteTool",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteTool::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Result;
	FString Error;

	Toolset->InvokeTool(FakeToolName, FakeToolsetInput, Result, Error);
	TestTrue("Tool execution returns no error", Error.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":"hello"})"));
	TestEqual("Tool execution returns expected output", Result, ExpectedOutput);
	return true;
}

// Test that invoking a tool from an invalid named toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolInvalidToolsetName,
	"AI.Assistant.Toolset.ExecuteToolInvalidToolsetName",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolInvalidToolsetName::RunTest(const FString& UnusedParameters)
{
	FString Result;
	FString Error;
	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UAIAssistantToolsetRegistry::ExecuteTool(
		FString("FakeToolsetInvalid"), FakeToolName, FakeToolsetInput, Result, Error);
	TestFalse("Tool execution with invalid toolset name returns error", Error.IsEmpty());
	return true;
}

// Test that invoking a tool with an invalid tool name errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolInvalidToolname,
	"AI.Assistant.Toolset.ExecuteToolInvalidToolname",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolInvalidToolname::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Result;
	FString Error;
	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("SimpleToolInvalid"), FakeToolsetInput, Result, Error);
	TestFalse("Tool execution with invalid tool name returns error", Error.IsEmpty());
	return true;
}

// Test that invoking a tool with a valid but unregistered toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolUnregisteredToolset,
	"AI.Assistant.Toolset.ExecuteToolUnregisteredToolset",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolUnregisteredToolset::RunTest(const FString& UnusedParameters)
{
	FString Result;
	FString Error;
	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, FakeToolsetInput, Result, Error);
	TestFalse("Tool execution with unregistered toolset returns error", Error.IsEmpty());
	return true;
}

// Test that invoking a tool that doesn't return anything doesn't raise errors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolWithNoReturn,
	"AI.Assistant.Toolset.ExecuteToolWithNoReturn",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolWithNoReturn::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Result;
	FString Error;
	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("SimpleNoReturnTool"), FakeToolsetInput, Result, Error);
	TestTrue("Tool execution with no return value runs without error", Error.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":"null"})"));
	TestEqual("Tool execution returns expected output", Result, ExpectedOutput);

	return true;
}

// Test that invoking a tool with default values for params provides the proper default value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolWithDefaultParam,
	"AI.Assistant.Toolset.ExecuteToolWithDefaultParam",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolWithDefaultParam::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithDefaultParams::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Result;
	FString Error;
	UAIAssistantToolsetRegistry::ExecuteTool(
		FString("FakeToolsetWithDefaultParams"), FString("ToolWithDefaults"), FakeToolsetInput, Result, Error);
	TestTrue("Tool execution with default param returns without error", Error.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":"hello: 42"})"));
	TestEqual("Tool execution returns expected output", Result, ExpectedOutput);

	return true;
}

// Test that invoking a tool with params that don't match input schema errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecuteToolWithBadInput,
	"AI.Assistant.Toolset.ExecuteToolWithBadInput",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecuteToolWithBadInput::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Input = TEXT(R"({"not_expected":"bad_value"})");
	FString Result;
	FString Error;
	UAIAssistantToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, Input, Result, Error);
	TestFalse("Tool execution with invalid param returns with error", Error.IsEmpty());
	return true;
}

// Test that a toolset doesn't include private, internal and non-static methods.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetValidateToolMethods,
	"AI.Assistant.Toolset.ValidateToolMethods",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetValidateToolMethods::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithPrivateMethods::StaticClass());
	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid()))
	{
		return false;
	}

	TArray<FString> ToolNames = Toolset->GetToolNames();

	if (!TestEqual("Only one valid tool should be included", ToolNames.Num(), 1))
	{
		return false;
	}
	TestEqual("Only \"SimpleTool\" should be valid tool", ToolNames[0], FString("SimpleTool"));

	return true;
}

// Invoke python tool that produces errors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantToolsetExecutePythonToolWithError,
	"AI.Assistant.Toolset.ExecutePythonToolWithError",
	AIAssistantTest::Flags)

bool FAIAssistantToolsetExecutePythonToolWithError::RunTest(const FString& UnusedParameters)
{
	if (!IPythonScriptPlugin::Get()->IsPythonAvailable())
	{
		return true;
	}

	FPythonCommandEx PythonCommand = FPythonCommandEx();
	PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
	PythonCommand.Command = TEXT(
		"from ai_assistant.tests.demo_toolset import ErrorProneToolset\n"
		"import unreal; unreal.AIAssistantToolsetRegistry.register_toolset_class(ErrorProneToolset)\n");
	if (!TestTrue("Register ErrorProneToolset", IPythonScriptPlugin::Get()->ExecPythonCommandEx(PythonCommand)))
	{
		return false;
	}

	FString Input = TEXT(R"({"msg":"Hi"})");
	FString Result;
	FString Error;
	UAIAssistantToolsetRegistry::ExecuteTool("ErrorProneToolset", "bad_tool", Input, Result, Error);
	TestTrue("Tool was called correctly", Error.IsEmpty());

	TSharedPtr<FJsonObject> ResultObject;
	if (TestTrue("Deserialized tool output correctly",
				 FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Result), ResultObject) &&
				 ResultObject.IsValid()))
	{
		FString ToolError = ResultObject->GetStringField(TEXT("error"));
		TestFalse("Tool raised internal error", ToolError.IsEmpty());
	}

	PythonCommand.Command = TEXT(
		"from ai_assistant.tests.demo_toolset import ErrorProneToolset\n"
		"import unreal; unreal.AIAssistantToolsetRegistry.unregister_toolset_class(ErrorProneToolset)\n");
	TestTrue("Unregister ErrorProneToolset", IPythonScriptPlugin::Get()->ExecPythonCommandEx(PythonCommand));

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

