// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePathJsonTest.h"

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Internationalization/Regex.h"
#include "Misc/AutomationTest.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/JsonSchema.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "Tests/ToolCallTestHelpers.h"
#include "UObject/Class.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace
{
	const FString SamplePath(TEXT("/username@domain.com/MyModule/MyClass"));
}

BEGIN_DEFINE_SPEC(FToolsetVersePathJsonSpec, "AIAssistant.ToolsetRegistry.VersePathJsonSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolsetVersePathJsonSpec)

void FToolsetVersePathJsonSpec::Define()
{
	using namespace UE::ToolsetRegistry::Internal;
	using namespace UE::ToolsetRegistry::Internal::ToolsetJson;

	It("Publishes a string-typed schema with the grammar as its pattern", [this]()
	{
		FProperty* Property = FVersePathJsonTest::StaticStruct()->FindPropertyByName("TestVersePath");
		const TSharedPtr<FJsonObject> Schema = PropertyToJsonSchema(Property);
		if (!TestTrue("Schema", Schema.IsValid()))
		{
			return;
		}

		FString Type;
		TestTrue("Type", Schema->TryGetStringField(TEXT("type"), Type));
		TestEqual("Type", Type, FString(TEXT("string")));
		TestFalse("NoProperties", Schema->HasField(TEXT("properties")));
		TestFalse("NoDescription", Schema->HasField(TEXT("description")));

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
		TestTrue("Matches a domain alone", Matches(TEXT("/domain.com")));
		TestTrue("Matches an empty string", Matches(FString()));
		TestFalse("Rejects a missing leading slash", Matches(TEXT("username@domain.com/MyModule")));
		TestFalse("Rejects a trailing slash", Matches(TEXT("/username@domain.com/MyModule/")));
		TestFalse("Rejects an empty segment", Matches(TEXT("/username@domain.com//MyModule")));
		TestFalse("Rejects an identifier starting with a digit", Matches(TEXT("/username@domain.com/1Module")));
		TestFalse("Rejects a dash in an identifier", Matches(TEXT("/username@domain.com/My-Module")));
	});

	It("Serializes a Verse path as its string, and an empty one as an empty string", [this]()
	{
		FProperty* Property = FVersePathJsonTest::StaticStruct()->FindPropertyByName("TestVersePath");

		FVersePathJsonTest TestIn;
		TestTrue("Made", UE::Core::FVersePath::TryMake(TestIn.TestVersePath, SamplePath));
		const TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.TestVersePath);
		if (TestTrue("OutJson", OutJson.IsValid()))
		{
			TestEqual("Type", static_cast<int32>(OutJson->Type), static_cast<int32>(EJson::String));
			TestEqual("Value", OutJson->AsString(), SamplePath);
		}

		FVersePathJsonTest Empty;
		const TSharedPtr<FJsonValue> EmptyJson = PropertyToJsonData(Property, &Empty.TestVersePath);
		if (TestTrue("EmptyJson", EmptyJson.IsValid()))
		{
			TestEqual("Empty value", EmptyJson->AsString(), FString());
		}
	});

	It("Round-trips a Verse path through JSON", [this]()
	{
		FProperty* Property = FVersePathJsonTest::StaticStruct()->FindPropertyByName("TestVersePath");

		FVersePathJsonTest TestIn;
		TestTrue("Made", UE::Core::FVersePath::TryMake(TestIn.TestVersePath, SamplePath));
		const TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.TestVersePath);

		FVersePathJsonTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.TestVersePath));
		TestTrue("Same path", TestOut.TestVersePath == TestIn.TestVersePath);
	});

	It("Accepts a Verse path via tool call and keeps the case of its domain", [this]()
	{
		TObjectPtr<UVersePathJsonTestObject> TestObject = NewObject<UVersePathJsonTestObject>();
		UE::ToolsetRegistry::FJsonValueOrError Result = UE::ToolsetRegistry::TestHelpers::ExecuteToolCallWithJson(
			TestObject, TEXT("TestVersePathParam"),
			TEXT(R"({"testVersePath": "/Username@Domain.com/MyModule/MyClass"})"));

		if (TestFalse("Should not have error", Result.HasError()))
		{
			TestTrue("Returned the path as given",
				UE::ToolsetRegistry::Internal::JsonToString(Result.GetValue().ToSharedRef()).Contains(
					TEXT("/Username@Domain.com/MyModule/MyClass"), ESearchCase::CaseSensitive));
		}
	});

	It("Accepts an empty string as a Verse path that holds no path", [this]()
	{
		TObjectPtr<UVersePathJsonTestObject> TestObject = NewObject<UVersePathJsonTestObject>();
		UE::ToolsetRegistry::FJsonValueOrError Result = UE::ToolsetRegistry::TestHelpers::ExecuteToolCallWithJson(
			TestObject, TEXT("TestVersePathParam"),
			TEXT(R"({"testVersePath": ""})"));

		TestFalse("Should not have error", Result.HasError());
	});

	It("Rejects a string that does not follow the grammar, giving the reason", [this]()
	{
		TObjectPtr<UVersePathJsonTestObject> TestObject = NewObject<UVersePathJsonTestObject>();
		UE::ToolsetRegistry::FJsonValueOrError Result = UE::ToolsetRegistry::TestHelpers::ExecuteToolCallWithJson(
			TestObject, TEXT("TestVersePathParam"),
			TEXT(R"({"testVersePath": "/username@domain.com/1Module"})"));

		if (TestTrue("Should have error", Result.HasError()))
		{
			TestTrue("Error gives the reason", Result.GetError().Contains(TEXT("Invalid Verse path '/username@domain.com/1Module'")));
		}

		FProperty* Property = FVersePathJsonTest::StaticStruct()->FindPropertyByName("TestVersePath");
		FVersePathJsonTest TestOut;
		TestFalse("Import is rejected", JsonDataToProperty(MakeShared<FJsonValueString>(TEXT("/username@domain.com/1Module")), Property, &TestOut.TestVersePath));
	});

	It("Rejects non-string JSON input", [this]()
	{
		TObjectPtr<UVersePathJsonTestObject> TestObject = NewObject<UVersePathJsonTestObject>();
		UE::ToolsetRegistry::FJsonValueOrError Result = UE::ToolsetRegistry::TestHelpers::ExecuteToolCallWithJson(
			TestObject, TEXT("TestVersePathParam"),
			TEXT(R"({"testVersePath": 42})"));

		TestTrue("Should have error", Result.HasError());

		FProperty* Property = FVersePathJsonTest::StaticStruct()->FindPropertyByName("TestVersePath");
		FVersePathJsonTest TestOut;
		TestFalse("Import is rejected", JsonDataToProperty(MakeShared<FJsonValueNumber>(42), Property, &TestOut.TestVersePath));
	});
}

#endif
