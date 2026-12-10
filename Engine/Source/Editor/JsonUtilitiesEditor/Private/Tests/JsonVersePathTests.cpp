// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JsonVersePathTests.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Internationalization/Regex.h"
#include "JsonObjectConverter.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Misc/AutomationTest.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::JsonVersePathTests::Private
{
	const FString SamplePath(TEXT("/username@domain.com/MyModule/MyClass"));
	const FString InvalidPath(TEXT("/username@domain.com/1Module"));
}

BEGIN_DEFINE_SPEC(FJsonVersePathSpec, "System.Engine.JsonUtilities.VersePath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FJsonVersePathSpec)

void FJsonVersePathSpec::Define()
{
	using namespace UE::JsonVersePathTests::Private;

	It("describes a Verse path property as a string whose pattern is the grammar", [this]()
	{
		const FProperty* Property = FJsonVersePathTestStruct::StaticStruct()->FindPropertyByName(TEXT("Path"));
		const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Property);
		if (!TestTrue("Schema", Schema.IsValid()))
		{
			return;
		}

		TestEqual("Type", Schema->GetStringField(TEXT("type")), FString(TEXT("string")));
		TestFalse("No properties", Schema->HasField(TEXT("properties")));

		FString Pattern;
		if (!TestTrue("Pattern", Schema->TryGetStringField(TEXT("pattern"), Pattern)))
		{
			return;
		}
		const FRegexPattern RegexPattern(Pattern);
		auto Matches = [&RegexPattern](const FString& String)
		{
			FRegexMatcher Matcher(RegexPattern, String);
			return Matcher.FindNext();
		};
		TestTrue("Matches a Verse path", Matches(SamplePath));
		TestTrue("Matches an empty string", Matches(FString()));
		TestFalse("Rejects a path that does not follow the grammar", Matches(InvalidPath));
	});

	It("describes an array of Verse paths as an array of strings", [this]()
	{
		const FProperty* Property = FJsonVersePathTestStruct::StaticStruct()->FindPropertyByName(TEXT("Paths"));
		const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Property);
		if (!TestTrue("Schema", Schema.IsValid()))
		{
			return;
		}

		const TSharedPtr<FJsonObject>* Items = nullptr;
		if (TestTrue("Items", Schema->TryGetObjectField(TEXT("items"), Items)))
		{
			TestEqual("Item type", (*Items)->GetStringField(TEXT("type")), FString(TEXT("string")));
			TestTrue("Item pattern", (*Items)->HasField(TEXT("pattern")));
		}
	});

	It("gives a Verse path parameter its declared default as a string, keeping it optional when that default is empty", [this]()
	{
		const UFunction* Function = UJsonVersePathTestClass::StaticClass()->FindFunctionByName(TEXT("TestFunc"));
		const TSharedPtr<FJsonObject> Schema = Function ? FJsonSchemaGenerator::UStructToJsonSchemaObject(Function) : nullptr;
		const TSharedPtr<FJsonObject>* InputSchema = nullptr;
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if (!TestTrue("Schema", Schema.IsValid())
			|| !TestTrue("Input schema", Schema->TryGetObjectField(TEXT("inputSchema"), InputSchema))
			|| !TestTrue("Properties", (*InputSchema)->TryGetObjectField(TEXT("properties"), Properties)))
		{
			return;
		}

		TArray<FString> Required;
		(*InputSchema)->TryGetStringArrayField(TEXT("required"), Required);
		TestTrue("A Verse path without a default is required", Required.Contains(TEXT("requiredPath")));
		TestFalse("A Verse path with an empty default is optional", Required.Contains(TEXT("emptyDefaultPath")));
		TestFalse("A Verse path with a default is optional", Required.Contains(TEXT("defaultPath")));

		auto GetDefault = [Properties](const TCHAR* Name) -> TSharedPtr<FJsonValue>
		{
			const TSharedPtr<FJsonObject>* Property = nullptr;
			return (*Properties)->TryGetObjectField(Name, Property) ? (*Property)->TryGetField(TEXT("default")) : nullptr;
		};
		TestFalse("No default without a declared one", GetDefault(TEXT("requiredPath")).IsValid());
		const TSharedPtr<FJsonValue> EmptyDefault = GetDefault(TEXT("emptyDefaultPath"));
		if (TestTrue("Empty default", EmptyDefault.IsValid()))
		{
			TestEqual("Empty default is an empty string", EmptyDefault->AsString(), FString());
		}
		const TSharedPtr<FJsonValue> Default = GetDefault(TEXT("defaultPath"));
		if (TestTrue("Default", Default.IsValid()))
		{
			TestEqual("Default is the Verse path string", Default->AsString(), FString(TEXT("/username@domain.com/MyModule")));
		}
	});

	It("writes a Verse path as its string, and one that holds no path as an empty string", [this]()
	{
		FJsonVersePathTestStruct In;
		TestTrue("Made", UE::Core::FVersePath::TryMake(In.Path, SamplePath));
		In.Paths.AddDefaulted();

		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		if (!TestTrue("Converted", FJsonObjectConverter::UStructToJsonObject(FJsonVersePathTestStruct::StaticStruct(), &In, Json)))
		{
			return;
		}
		TestEqual("Path", Json->GetStringField(TEXT("path")), SamplePath);

		const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr;
		if (TestTrue("Paths", Json->TryGetArrayField(TEXT("paths"), Paths)) && TestEqual("Paths count", Paths->Num(), 1))
		{
			TestEqual("Empty element", (*Paths)[0]->AsString(), FString());
		}
	});

	It("reads a Verse path back from its string, keeping an empty array element", [this]()
	{
		FJsonVersePathTestStruct Out;
		const FString Json = FString::Printf(TEXT(R"({"path": "%s", "paths": [""]})"), *SamplePath.ToUpper());
		if (!TestTrue("Converted", FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Out)))
		{
			return;
		}
		TestEqualSensitive("Path, keeping its case", Out.Path.ToString(), FString(TEXT("/USERNAME@DOMAIN.COM/MYMODULE/MYCLASS")));
		if (TestEqual("Paths count", Out.Paths.Num(), 1))
		{
			TestFalse("Empty element holds no path", Out.Paths[0].IsValid());
		}
	});

	It("fails to read a string that does not follow the grammar, giving the reason", [this]()
	{
		AddExpectedMessage(FString::Printf(TEXT("Unable to import JSON string into VersePath property Path: Invalid Verse path '%s'"), *InvalidPath),
			ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
		AddExpectedMessage(TEXT("Unable to import JSON value into property Path"),
			ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);

		FJsonVersePathTestStruct Out;
		FText FailReason;
		const FString Json = FString::Printf(TEXT(R"({"path": "%s"})"), *InvalidPath);
		TestFalse("Converted", FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Out, 0, 0, false, &FailReason));
		TestTrue("Reason names the invalid path", FailReason.ToString().Contains(FString::Printf(TEXT("Invalid Verse path '%s'"), *InvalidPath)));
		TestFalse("Nothing imported", Out.Path.IsValid());
	});

	It("fails to read a string with text after the path, rather than reading the path before the space", [this]()
	{
		const FString PathWithSpace = SamplePath + TEXT(" Extra");
		AddExpectedMessage(FString::Printf(TEXT("Unable to import JSON string into VersePath property Path: Invalid Verse path '%s'"), *PathWithSpace),
			ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
		AddExpectedMessage(TEXT("Unable to import JSON value into property Path"),
			ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);

		FJsonVersePathTestStruct Out;
		FText FailReason;
		const FString Json = FString::Printf(TEXT(R"({"path": "%s"})"), *PathWithSpace);
		TestFalse("Converted", FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Out, 0, 0, false, &FailReason));
		TestTrue("Reason names the whole string", FailReason.ToString().Contains(FString::Printf(TEXT("Invalid Verse path '%s'"), *PathWithSpace)));
		TestFalse("Nothing imported", Out.Path.IsValid());
	});

	It("reads a Verse path with whitespace around it", [this]()
	{
		FJsonVersePathTestStruct Out;
		const FString Json = FString::Printf(TEXT(R"({"path": "  %s  "})"), *SamplePath);
		TestTrue("Converted", FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Out));
		TestEqual("Path", Out.Path.ToString(), SamplePath);
	});

	It("round-trips an array holding only an empty Verse path through property text", [this]()
	{
		const FProperty* Property = FJsonVersePathTestStruct::StaticStruct()->FindPropertyByName(TEXT("Paths"));
		FJsonVersePathTestStruct In;
		In.Paths.AddDefaulted();

		FString Text;
		Property->ExportTextItem_Direct(Text, &In.Paths, nullptr, nullptr, PPF_None);
		TestEqual("Exported", Text, FString(TEXT("(\"\")")));

		FJsonVersePathTestStruct Out;
		TestNotNull("Imported", Property->ImportText_Direct(*Text, &Out.Paths, nullptr, PPF_None));
		TestEqual("Paths count", Out.Paths.Num(), 1);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
