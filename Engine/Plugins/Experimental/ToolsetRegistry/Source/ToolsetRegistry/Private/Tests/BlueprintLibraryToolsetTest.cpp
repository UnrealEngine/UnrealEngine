// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintLibraryToolsetTest.h"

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
#include "Templates/SharedPointer.h"

#include "ToolsetRegistry/BlueprintLibraryToolset.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "Tests/ToolsetRegistryTestSchemaBuilder.h"
#include "Tests/ToolsetRegistryTestFlags.h"
#include "Tests/UntilFutureCommand.h"

#if WITH_DEV_AUTOMATION_TESTS
const FString FakeToolsetName(TEXT("ToolsetRegistry.FakeToolset"));
const FString FakeToolsetInput(TEXT(R"({"inString":"hello"})"));
const FString FakeToolName(TEXT("SimpleTool"));
const FString ReturnValueName(TEXT("returnValue"));
const FString ErrorValueName(TEXT("error"));

class ToolsetRegistryContainer
{
  public:
	ToolsetRegistryContainer(TSubclassOf<UToolsetDefinition> InToolsetClass)
		: ToolsetClass(InToolsetClass)
	{
		UToolsetRegistry::RegisterToolsetClass(ToolsetClass);
	}

	~ToolsetRegistryContainer()
	{
		UToolsetRegistry::UnregisterToolsetClass(ToolsetClass);
	}

	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> ToolsetHandler()
	{
		TSharedPtr<UE::ToolsetRegistry::FToolset> Handler;
		auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get(TEXT("Test Register"));
		if (ToolsetRegistrySubsystem.HasValue() && ToolsetClass)
		{
			FString ToolsetName =
				UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(ToolsetClass);
			Handler = ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName);
		}
		return StaticCastSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset>(Handler);
	}

	TSubclassOf<UToolsetDefinition> ToolsetClass;
};

TSharedPtr<FJsonObject> GetFakeToolsetExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(FakeToolsetName), FString("1.0"), FString(TEXT("Fake Toolset that does nothing.")));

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
		AddPropertiesToSchema(OutputSchema, OutputProperties);
		AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

		FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
			TEXT("ToolsetRegistry.FakeToolset.SimpleTool"), TEXT("Simple tool that does nothing."),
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

		FJsonDomBuilder::FObject ToolEntry;
		ToolEntry.Set(TEXT("description"), TEXT("Simple tool that does nothing and returns nothing."));
		ToolEntry.Set(TEXT("name"), TEXT("ToolsetRegistry.FakeToolset.SimpleNoReturnTool"));
		ToolEntry.Set(TEXT("inputSchema"), InputSchema);

		AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);
	}

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> GetFakeToolsetWithDefaultParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("ToolsetRegistry.FakeToolsetWithDefaultParams")), FString("1.0"),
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
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("ToolsetRegistry.FakeToolsetWithDefaultParams.ToolWithDefaults"),
		TEXT("Method with some params with default values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> GetFakeToolsetWithArrayParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("ToolsetRegistry.FakeToolsetWithArrayParams")), FString("1.0"),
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
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("ToolsetRegistry.FakeToolsetWithArrayParams.ToolWithArrays"),
		TEXT("Method with some params with TArray values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> GetFakeToolsetWithSetParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("ToolsetRegistry.FakeToolsetWithSetParams")), FString("1.0"),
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
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("ToolsetRegistry.FakeToolsetWithSetParams.ToolWithSets"),
		TEXT("Method with some params with TSet values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

TSharedPtr<FJsonObject> GetFakeToolsetWithMapParamsExpectedSchema()
{
	FJsonDomBuilder::FObject SchemaBuilder = MakeSchemaBuilder(
		FString(TEXT("ToolsetRegistry.FakeToolsetWithMapParams")), FString("1.0"),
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
	AddPropertiesToSchema(OutputSchema, OutputProperties);
	AddRequiredListToSchema(OutputSchema, TArray<FString>({ReturnValueName}));

	FJsonDomBuilder::FObject ToolEntry = MakeToolSchemaEntry(
		TEXT("ToolsetRegistry.FakeToolsetWithMapParams.ToolWithMaps"),
		TEXT("Method with some params with TMap values."),
		InputSchema, OutputSchema);

	FJsonDomBuilder::FArray ToolsArray;
	AddToolSchema(SchemaBuilder, ToolsArray, ToolEntry);

	return SchemaBuilder.AsJsonObject();
}

// Test that registering with null toolset class input fails properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestRegisterNullClass,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.RegisterNullClass",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestRegisterNullClass::RunTest(const FString& UnusedParameters)
{
	AddExpectedError(
		TEXT("Cannot register null toolset class"), EAutomationExpectedErrorFlags::Contains);
	ToolsetRegistryContainer Container(nullptr);
	TestTrue("Null toolset class", Container.ToolsetClass == nullptr);

	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset =
		Container.ToolsetHandler();
	TestTrue("Null toolset wrapper", Toolset == nullptr);

	return true;
}

// Test the blueprint library toolset with null toolset class input fails properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestConstructWithNullClass,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ConstructWithNullClass",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestConstructWithNullClass::RunTest(
	const FString& UnusedParameters)
{
	UE::ToolsetRegistry::FBlueprintLibraryToolset Toolset(nullptr);
	TestFalse("Invalid blueprint library toolset with null class", Toolset.HasValidTools());
	return true;
}

// Test that toolset can unregister and re-register itself properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestRegisterUnregisterToolset,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.RegisterUnregisterToolset",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestRegisterUnregisterToolset::RunTest(const FString& UnusedParameters)
{
	UClass* ToolsetClass = UFakeToolset::StaticClass();

	TestFalse("Toolset unregistered before registering itself.",
			  UToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));

	// Scope for registration of ToolsetClass.
	{
		ToolsetRegistryContainer Container(ToolsetClass);
		TestTrue("Toolset registered after registering itself.",
				 UToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));

		UToolsetRegistry::UnregisterToolsetClass(ToolsetClass);
		TestFalse("Toolset unregistered after unregistering itself.",
				  UToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));

		UToolsetRegistry::RegisterToolsetClass(ToolsetClass);
		TestTrue("Toolset registered after re-registering itself.",
				 UToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));
	}
	return true;
}

// Test that toolset with no tools fails to register.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestNoToolsRegistrationRejected,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.NoToolsRegistrationRejected",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestNoToolsRegistrationRejected::RunTest(
	const FString& UnusedParameters)
{
	UClass* ToolsetClass = UFakeToolsetWithNoTools::StaticClass();

	ToolsetRegistryContainer Container(ToolsetClass);
	TestFalse("Toolset with no tools is not registered.",
			  UToolsetRegistry::IsToolsetClassRegistered(ToolsetClass));
	return true;
}

// Test that toolset can return its name, version, and description.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestCanGetValues,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.CanGetValues",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestCanGetValues::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid())) return false;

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
	FBlueprintLibraryToolsetTestGetSchema,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.GetSchema",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestGetSchema::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid())) return false;

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetExpectedSchema();

	FString ExpectedSchemaJson =
		UE::ToolsetRegistry::Internal::JsonToString(ExpectedSchema.ToSharedRef());
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with default values can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestGetSchemaWithDefaultParams,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.GetSchemaWithDefaultParams",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestGetSchemaWithDefaultParams::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithDefaultParams::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid())) return true;

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithDefaultParamsExpectedSchema();

	FString ExpectedSchemaJson =
		UE::ToolsetRegistry::Internal::JsonToString(ExpectedSchema.ToSharedRef());
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with array params can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestGetSchemaWithArrayParams,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.GetSchemaWithArrayParams",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestGetSchemaWithArrayParams::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithArrayParams::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid())) return true;

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithArrayParamsExpectedSchema();

	FString ExpectedSchemaJson =
		UE::ToolsetRegistry::Internal::JsonToString(ExpectedSchema.ToSharedRef());
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with map params can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestGetSchemaWithMapParams,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.GetSchemaWithMapParams",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestGetSchemaWithMapParams::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithMapParams::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid())) return true;

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithMapParamsExpectedSchema();

	FString ExpectedSchemaJson =
		UE::ToolsetRegistry::Internal::JsonToString(ExpectedSchema.ToSharedRef());
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that toolset with method with set params can return a schema properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestGetSchemaWithSetParams,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.GetSchemaWithSetParams",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestGetSchemaWithSetParams::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithSetParams::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid())) return true;

	TSharedPtr<FJsonObject> ExpectedSchema = GetFakeToolsetWithSetParamsExpectedSchema();

	FString ExpectedSchemaJson =
		UE::ToolsetRegistry::Internal::JsonToString(ExpectedSchema.ToSharedRef());
	FString OutputSchemaJson = Toolset->GetToolsetJsonSchema();
	TestEqual("Toolset schema matches expected", OutputSchemaJson, ExpectedSchemaJson);
	return true;
}

// Test that invoking a tool from a toolset calls the right method and returns the expected result.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteTool,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteTool",
	ToolsetRegistryTest::Flags)

	bool FBlueprintLibraryToolsetTestExecuteTool::RunTest(const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue(TEXT("Valid toolset handler returned"), Toolset.IsValid())) return false;

	AddCommand(
		UE::ToolsetRegistry::Internal::FUntilFutureCommand::Create<
				TValueOrError<FString, FString>>(
			Toolset->ExecuteTool(FakeToolName, FakeToolsetInput),
			[this](TValueOrError<FString, FString>&& Result) -> void
			{
				if (TestTrue(TEXT("Tool has value"), Result.HasValue()))
				{
					TestEqual(TEXT("Tool execution returns expected output"),
						Result.GetValue(),
						TEXT(R"({"returnValue":"hello"})"));
				}
			}));
	return true;
}

// Test that invoking a tool from an invalid named toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteToolInvalidToolsetName,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteToolInvalidToolsetName",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteToolInvalidToolsetName::RunTest(
	const FString& UnusedParameters)
{
	FString Result;
	FString Error;
	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UToolsetRegistry::ExecuteTool(
		FString("ToolsetRegistry.FakeToolsetInvalid"), FakeToolName, FakeToolsetInput, Result, Error);
	TestFalse("Tool execution with invalid toolset name returns error", Error.IsEmpty());
	return true;
}

// Test that invoking a tool with an invalid tool name errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteToolInvalidToolname,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteToolInvalidToolname",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteToolInvalidToolname::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Result;
	FString Error;
	UToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("SimpleToolInvalid"), FakeToolsetInput, Result, Error);
	TestFalse("Tool execution with invalid tool name returns error", Error.IsEmpty());
	return true;
}

// Test that invoking a tool with a valid but unregistered toolset errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteToolUnregisteredToolset,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteToolUnregisteredToolset",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteToolUnregisteredToolset::RunTest(
	const FString& UnusedParameters)
{
	FString Result;
	FString Error;

	// Ensure it is unregistered
	UToolsetRegistry::UnregisterToolsetClass(UFakeToolset::StaticClass());

	AddExpectedError(TEXT("not found"), EAutomationExpectedErrorFlags::Contains);
	UToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, FakeToolsetInput, Result, Error);
	TestFalse("Tool execution with unregistered toolset returns error", Error.IsEmpty());
	return true;
}

// Test that invoking a tool that doesn't return anything doesn't raise errors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteToolWithNoReturn,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteToolWithNoReturn",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteToolWithNoReturn::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Result;
	FString Error;
	UToolsetRegistry::ExecuteTool(
		FakeToolsetName, FString("SimpleNoReturnTool"), FakeToolsetInput, Result, Error);
	TestTrue("Tool execution with no return value runs without error", Error.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":null})"));
	TestEqual("Tool execution returns expected output", Result, ExpectedOutput);

	return true;
}

// Test that invoking a tool with default values for params provides the proper default value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteToolWithDefaultParam,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteToolWithDefaultParam",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteToolWithDefaultParam::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithDefaultParams::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Result;
	FString Error;
	UToolsetRegistry::ExecuteTool(
		FString("ToolsetRegistry.FakeToolsetWithDefaultParams"), FString("ToolWithDefaults"),
		FakeToolsetInput, Result, Error);
	TestTrue("Tool execution with default param returns without error", Error.IsEmpty());

	FString ExpectedOutput = FString(TEXT(R"({"returnValue":"hello: 42"})"));
	TestEqual("Tool execution returns expected output", Result, ExpectedOutput);

	return true;
}

// Test that invoking a tool with params that don't match input schema errors out properly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteToolWithBadInput,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteToolWithBadInput",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteToolWithBadInput::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolset::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	TestTrue("Valid toolset handler returned", Toolset.IsValid());

	FString Input = TEXT(R"({"not_expected":"bad_value"})");
	FString Result;
	FString Error;
	UToolsetRegistry::ExecuteTool(
		FakeToolsetName, FakeToolName, Input, Result, Error);
	TestFalse("Tool execution with invalid param returns with error", Error.IsEmpty());
	return true;
}

// Test that a toolset doesn't include private, internal and non-static methods.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestValidateToolMethods,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ValidateToolMethods",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestValidateToolMethods::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithPrivateMethods::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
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

// Invoke a C++ tool that produces errors, not from bad input.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteCppToolWithError,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteCppToolWithError",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteCppToolWithError::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeErrorProneToolset::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid()))
	{
		return false;
	}

	FString Result;
	FString Error;
	UToolsetRegistry::ExecuteTool(Toolset->GetToolsetName(), TEXT("BuggyTool"), TEXT(""), Result, Error);
	TestFalse("Tool execution with buggy tool returns with error", Error.IsEmpty());
	TestEqual("Tool execution with buggy tool returns correct raised exception",
			  Error, UFakeErrorProneToolset::ErrorMessage);

	return true;
}

// Invoke a C++ tool that produces errors from invalid object param checks.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecuteCppToolWithBadParam,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecuteCppToolWithBadParam",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecuteCppToolWithBadParam::RunTest(
	const FString& UnusedParameters)
{
	ToolsetRegistryContainer Container(UFakeToolsetWithObjectParams::StaticClass());
	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset = Container.ToolsetHandler();
	if (!TestTrue("Valid toolset handler returned", Toolset.IsValid()))
	{
		return false;
	}

	FString Result;
	FString Error;
	UToolsetRegistry::ExecuteTool(
		Toolset->GetToolsetName(), TEXT("TestObjectParam"),
		TEXT(R"({"testObject": {"refPath": "/Invalid/Path/DoesNotExist"}})"), Result, Error);
	TestFalse("Tool call with invalid object param error message", Error.IsEmpty());
	TestTrue("Tool call with invalid object param returns correct raised exception",
			 Error.Contains(TEXT("is not valid")));
	return true;
}

// Invoke python tool that produces errors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestExecutePythonToolWithError,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ExecutePythonToolWithError",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestExecutePythonToolWithError::RunTest(
	const FString& UnusedParameters)
{
	if (!IPythonScriptPlugin::Get()->IsPythonAvailable())
	{
		return true;
	}

	FPythonCommandEx PythonCommand = FPythonCommandEx();
	PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;
	PythonCommand.Command = TEXT(
		"from toolset_registry.tests.demo_toolset import ErrorProneToolset; "
		"import unreal; unreal.ToolsetRegistry.register_toolset_class(ErrorProneToolset)");
	if (!TestTrue("Register ErrorProneToolset", IPythonScriptPlugin::Get()->ExecPythonCommandEx(PythonCommand)))
	{
		return false;
	}

	FString Input = TEXT(R"({"msg":"Hi"})");
	FString Result;
	FString Error;
	FString ExpectedError = TEXT("Bad tool bad");
	UToolsetRegistry::ExecuteTool(
		"toolset_registry.tests.demo_toolset.ErrorProneToolset", "bad_tool", Input, Result, Error);

	TestFalse("Tool error was returned", Error.IsEmpty());
	TestEqual("Error is expected exception message", Error, ExpectedError);

	PythonCommand.Command = TEXT(
		"from toolset_registry.tests.demo_toolset import ErrorProneToolset; "
		"import unreal; unreal.ToolsetRegistry.unregister_toolset_class(ErrorProneToolset)");
	TestTrue("Unregister ErrorProneToolset", IPythonScriptPlugin::Get()->ExecPythonCommandEx(PythonCommand));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestToolsetNaming,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ToolsetNaming",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestToolsetNaming::RunTest(
	const FString& UnusedParameters)
{
	UClass* ToolsetClass = UFakeToolset::StaticClass();
	FString ToolsetName = UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(ToolsetClass);
	FString PackageName = ToolsetClass->GetOuter()->GetName();
	FString PathName = ToolsetClass->GetPathName();
	FString ClassName = ToolsetClass->GetName();
	TestNotEqual("Toolset name should not be Class name", ToolsetName, ClassName);
	TestNotEqual("Toolset name should not be same as Path name", ToolsetName, PathName);
	TestTrue("Toolset name should include Class name", ToolsetName.Contains(ClassName));
	int32 DotIndex;
	TestTrue("Toolset name should include a namespace qualifier", ToolsetName.FindLastChar('.', DotIndex));
	FString ToolsetNamespace = ToolsetName.Left(DotIndex);
	FString ToolsetNameClass = ToolsetName.RightChop(DotIndex + 1);
	TestEqual("Toolset name should have class name last", ToolsetNameClass, ClassName);
	int32 SlashIndex;
	TestTrue("Toolset package should be slash-separated", PackageName.FindLastChar('/', SlashIndex));
	FString PackageLast = PackageName.RightChop(SlashIndex + 1);
	TestEqual("Toolset name namespace should be rightmost package part", ToolsetNamespace, PackageLast);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestToolsetNamingNull,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.ToolsetNamingNull",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestToolsetNamingNull::RunTest(
	const FString& UnusedParameters)
{
	FString ToolsetName = UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(nullptr);
	return TestTrue("Toolset name for null UClass should be empty", ToolsetName.IsEmpty());
}

DEFINE_SPEC(FToolsetRegistryToolsetTestGetAllSchemas,
			"AI.ToolsetRegistry.BlueprintLibraryToolset.GetAllSchemas", ToolsetRegistryTest::Flags)

void FToolsetRegistryToolsetTestGetAllSchemas::Define()
{
	Describe("UToolsetRegistry::GetAllToolsetJsonSchemas", [this]()
	{
		It("should return exactly what FToolsetRegistry::GetToolsetJsonSchemas does", [this]()
		{
			auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get();
			if (!ToolsetRegistrySubsystem.HasValue())
			{
				AddError(TEXT("Toolset Registry subsystem unavailable"));
				return;
			}
			FString AllSchemas =
				ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.GetToolsetJsonSchemas();
			TestEqual(TEXT("Schemas text output"), AllSchemas,
					  UToolsetRegistry::GetAllToolsetJsonSchemas());
		});
	});
}

// Run python tests
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBlueprintLibraryToolsetTestPythonTests,
	"AI.ToolsetRegistry.BlueprintLibraryToolset.PythonTests",
	ToolsetRegistryTest::Flags)

bool FBlueprintLibraryToolsetTestPythonTests::RunTest(
	const FString& UnusedParameters)
{
	if (!IPythonScriptPlugin::Get()->IsPythonAvailable())
	{
		return true;
	}

	// Ignore all logged errors while running these tests. Some side effects cause errors to be
	// logged that have nothing to do with the code under test, for example switching back to a
	// level that has errors on load can report errors that aren't related to the code under test.
	AddExpectedError(".*", EAutomationExpectedMessageFlags::MatchType::Contains, 1, true);
	FPythonCommandEx PythonCommand = FPythonCommandEx();
	PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;
	PythonCommand.Command = TEXT("import toolset_registry.tests; toolset_registry.tests.run_tests()");

	return IPythonScriptPlugin::Get()->ExecPythonCommandEx(PythonCommand);
}

#endif	// WITH_DEV_AUTOMATION_TESTS

