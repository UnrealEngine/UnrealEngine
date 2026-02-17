// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetJsonTest.h"
#include "CoreMinimal.h"

#include "JsonObjectConverter.h"
#include "Misc/AutomationTest.h"
#include "ToolsetJson.h"


#if WITH_DEV_AUTOMATION_TESTS

void TestObjectRefSchema(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, UClass* Class, bool IsClass)
{
	Test.TestTrue("Schema", Schema.IsValid());
	if (!Schema.IsValid())
	{
		return;
	}

	FString Type;
	Test.TestTrue("Type", Schema->TryGetStringField(TEXT("type"), Type));
	Test.TestEqual("Type", Type, FString(TEXT("object")));

	if (Class)
	{
		FString Title;
		Test.TestTrue("Title", Schema->TryGetStringField(TEXT("title"), Title));
		FString ClassPrefix(IsClass ? TEXT("Class@") : TEXT(""));
		Test.TestEqual("Title", Title, ClassPrefix + Class->GetPathName());
	}	
	
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	Test.TestTrue("Properties", Schema->TryGetObjectField(TEXT("properties"), Properties));
	if (Properties)
	{
		const TSharedPtr<FJsonObject>* RefPath = nullptr;
		Test.TestTrue("RefPath", Properties->Get()->TryGetObjectField(TEXT("refPath"), RefPath));
		if (RefPath)
		{
			Test.TestTrue("RefPath", RefPath->Get()->TryGetStringField(TEXT("type"), Type));
			Test.TestEqual("RefPath", Type, FString(TEXT("string")));
		}
	}
}

void TestObjectRefData(
	FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Expected)
{
	Test.TestTrue("Schema", Schema.IsValid());
	if (!Schema.IsValid())
	{
		return;
	}
	
	FString RefPath;
	Test.TestTrue("Unpack", Schema->TryGetStringField(TEXT("refPath"), RefPath));
	Test.TestEqual("RefPath", RefPath, Expected);
}

void TestObjectRefDataInStruct(
	FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& PropertyName,
	const FString& Expected)
{
	Test.TestTrue("Schema", Schema.IsValid());
	if (!Schema.IsValid())
	{
		return;
	}

	const TSharedPtr<FJsonObject>* Property = nullptr;
	Test.TestTrue("Unpack", Schema->TryGetObjectField(PropertyName, Property));
	if (Property)
	{
		TestObjectRefData(Test, *Property, Expected);
	}
}

BEGIN_DEFINE_SPEC(FToolsetJsonSpec, "AI.ToolsetRegistry.ToolsetJsonSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)	
END_DEFINE_SPEC(FToolsetJsonSpec)

void FToolsetJsonSpec::Define()
{
	It("Converts UObject* property to reference schema", [this]()
	{
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Prop = Struct->FindPropertyByName("TestObject");
		const TSharedPtr<FJsonObject> Schema = FToolsetJson::PropertyToJsonSchema(Prop);
		TestObjectRefSchema(*this, Schema, UToolsetJsonTestObject::StaticClass(), false);
	});

	It("Converts UObject* property to and from JSON", [this]()
	{
		FToolsetJsonTest TestIn;
		TObjectPtr<UToolsetJsonTestObject> TestOther = NewObject<UToolsetJsonTestObject>();
		TestIn.TestObject = TestOther;

		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestObject");

		TSharedPtr<FJsonValue> OutJson = FToolsetJson::PropertyToJsonData(Property, &TestIn.TestObject);
		TestObjectRefData(*this, OutJson->AsObject(), TestOther->GetPathName());

		FToolsetJsonTest TestOut;
		TestTrue("Output", FToolsetJson::JsonDataToProperty(OutJson, Property, &TestOut.TestObject));
		TestEqual("RefCheck", TestIn.TestObject, TestOut.TestObject);
	});

	It("Converts SoftPath property to reference schema", [this]()
	{
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Prop = Struct->FindPropertyByName("TestObjectPath");
		const TSharedPtr<FJsonObject> Schema = FToolsetJson::PropertyToJsonSchema(Prop);
		TestObjectRefSchema(*this, Schema, UObject::StaticClass(), false);
	});

	It("Converts SoftPath property to and from JSON", [this]()
	{
		FToolsetJsonTest TestIn;
		TObjectPtr<UToolsetJsonTestObject> TestOther = NewObject<UToolsetJsonTestObject>();
		TestIn.TestObjectPath = TestOther;

		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestObjectPath");

		TSharedPtr<FJsonValue> OutJson = FToolsetJson::PropertyToJsonData(Property, &TestIn.TestObjectPath);
		TestObjectRefData(*this, OutJson->AsObject(), TestOther->GetPathName());

		FToolsetJsonTest TestOut;
		TestTrue("Output", FToolsetJson::JsonDataToProperty(OutJson, Property, &TestOut.TestObjectPath));
		TestEqual("RefCheck", TestIn.TestObjectPath, TestOut.TestObjectPath);
	});

	It("Converts SoftPtr property to reference schema", [this]()
	{
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Prop = Struct->FindPropertyByName("TestObjectSoft");
		const TSharedPtr<FJsonObject> Schema = FToolsetJson::PropertyToJsonSchema(Prop);
		TestObjectRefSchema(*this, Schema, UToolsetJsonTestObject::StaticClass(), false);
	});

	It("Converts SoftPtr property to and from JSON", [this]()
	{
		FToolsetJsonTest TestIn;
		TObjectPtr<UToolsetJsonTestObject> TestOther = NewObject<UToolsetJsonTestObject>();
		TestIn.TestObjectSoft = TestOther;

		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestObjectSoft");

		TSharedPtr<FJsonValue> OutJson = FToolsetJson::PropertyToJsonData(Property, &TestIn.TestObjectSoft);
		TestObjectRefData(*this, OutJson->AsObject(), TestOther->GetPathName());

		FToolsetJsonTest TestOut;
		TestTrue("Output", FToolsetJson::JsonDataToProperty(OutJson, Property, &TestOut.TestObjectSoft));
		TestEqual("RefCheck", TestIn.TestObjectSoft, TestOut.TestObjectSoft);
	});

	It("Converts WeakPtr property to reference schema", [this]()
	{
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Prop = Struct->FindPropertyByName("TestObjectWeak");
		const TSharedPtr<FJsonObject> Schema = FToolsetJson::PropertyToJsonSchema(Prop);
		TestObjectRefSchema(*this, Schema, UToolsetJsonTestObject::StaticClass(), false);
	});

	It("Converts WeakPtr property to and from JSON", [this]()
	{
		FToolsetJsonTest TestIn;
		TObjectPtr<UToolsetJsonTestObject> TestOther = NewObject<UToolsetJsonTestObject>();
		TestIn.TestObjectWeak = TestOther;

		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestObjectWeak");

		TSharedPtr<FJsonValue> OutJson = FToolsetJson::PropertyToJsonData(Property, &TestIn.TestObjectWeak);
		TestObjectRefData(*this, OutJson->AsObject(), TestOther->GetPathName());

		FToolsetJsonTest TestOut;
		TestTrue("Output", FToolsetJson::JsonDataToProperty(OutJson, Property, &TestOut.TestObjectWeak));
		TestEqual("RefCheck", TestIn.TestObjectWeak, TestOut.TestObjectWeak);
	});

	It("Converts UClass* property to reference schema", [this]()
	{
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Prop = Struct->FindPropertyByName("TestClass");
		const TSharedPtr<FJsonObject> Schema = FToolsetJson::PropertyToJsonSchema(Prop);
		TestObjectRefSchema(*this, Schema, UToolsetJsonTestObject::StaticClass(), true);
	});

	It("Converts UClass* property to and from JSON", [this]()
	{
		FToolsetJsonTest TestIn;
		TestIn.TestClass = UToolsetJsonTestObject::StaticClass();

		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestClass");

		TSharedPtr<FJsonValue> OutJson = FToolsetJson::PropertyToJsonData(Property, &TestIn.TestClass);
		TestObjectRefData(*this, OutJson->AsObject(), UToolsetJsonTestObject::StaticClass()->GetPathName());

		FToolsetJsonTest TestOut;
		TestTrue("Output", FToolsetJson::JsonDataToProperty(OutJson, Property, &TestOut.TestClass));
		TestEqual("RefCheck", TestIn.TestClass, TestOut.TestClass);
	});

	It("Converts SoftClassPath property to reference schema", [this]()
	{
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Prop = Struct->FindPropertyByName("TestClassPath");
		const TSharedPtr<FJsonObject> Schema = FToolsetJson::PropertyToJsonSchema(Prop);
		TestObjectRefSchema(*this, Schema, UObject::StaticClass(), true);
	});

	It("Converts SoftClassPath property to and from JSON", [this]()
	{
		FToolsetJsonTest TestIn;
		TestIn.TestClassPath = UToolsetJsonTestObject::StaticClass();

		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestClassPath");

		TSharedPtr<FJsonValue> OutJson = FToolsetJson::PropertyToJsonData(Property, &TestIn.TestClassPath);
		TestObjectRefData(*this, OutJson->AsObject(), UToolsetJsonTestObject::StaticClass()->GetPathName());

		FToolsetJsonTest TestOut;
		TestTrue("Output", FToolsetJson::JsonDataToProperty(OutJson, Property, &TestOut.TestClassPath));
		TestEqual("RefCheck", TestIn.TestClassPath, TestOut.TestClassPath);
	});

	It("Converts struct to reference schema", [this]()
	{		
		TSharedPtr<FJsonObject> Schema = FToolsetJson::StructToJsonSchema(FToolsetJsonTest::StaticStruct());
		TestTrue("Convert", Schema.IsValid());
		if (!Schema.IsValid())
		{
			return;
		}
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		TestTrue("Properties", Schema->TryGetObjectField(TEXT("properties"), Properties));
		if (Properties)
		{
			for (TFieldIterator<FProperty> It(FToolsetJsonTest::StaticStruct()); It; ++It)
			{
				FProperty* Property = *It;
				FString JsonPropertyName = FJsonObjectConverter::StandardizeCase(Property->GetName());
				const TSharedPtr<FJsonObject>* TestProperty = nullptr;
				TestTrue("Object", Properties->Get()->TryGetObjectField(JsonPropertyName, TestProperty));
				if (TestProperty)
				{
					TestObjectRefSchema(*this, *TestProperty, nullptr, false);
				}
			}
		}
	});

	It("Converts struct to and from JSON.", [this]()
	{
		FToolsetJsonTest TestIn;
		TObjectPtr<UToolsetJsonTestObject> TestOther = NewObject<UToolsetJsonTestObject>();
		TestIn.TestObject = TestOther;
		TestIn.TestObjectPath = TestOther;
		TestIn.TestObjectSoft = TestOther;
		TestIn.TestObjectWeak = TestOther;
		TestIn.TestClass = UToolsetJsonTestObject::StaticClass();
		TestIn.TestClassPath = UToolsetJsonTestObject::StaticClass();

		TSharedPtr<FJsonObject> JsonObject = FToolsetJson::StructToJsonData(
			FToolsetJsonTest::StaticStruct(), &TestIn);
		for (TFieldIterator<FProperty> It(FToolsetJsonTest::StaticStruct()); It; ++It)
		{
			FProperty* Property = *It;
			FString JsonPropertyName = FJsonObjectConverter::StandardizeCase(Property->GetName());
			if (JsonPropertyName == "testClass" || JsonPropertyName == "testClassPath")
			{
				TestObjectRefDataInStruct(
					*this, JsonObject, JsonPropertyName, UToolsetJsonTestObject::StaticClass()->GetPathName());
			}
			else
			{
				TestObjectRefDataInStruct(
					*this, JsonObject, JsonPropertyName, TestOther->GetPathName());
			}
		}		

		FToolsetJsonTest TestOut;
		TestTrue("FromJson", FToolsetJson::JsonDataToStruct(
			JsonObject.ToSharedRef(), FToolsetJsonTest::StaticStruct(), &TestOut));
		TestEqual("RefCheck", TestIn.TestObject, TestOut.TestObject);
		TestEqual("RefCheck", TestIn.TestObjectPath, TestOut.TestObjectPath);
		TestEqual("RefCheck", TestIn.TestObjectSoft, TestOut.TestObjectSoft);
		TestEqual("RefCheck", TestIn.TestObjectWeak, TestOut.TestObjectWeak);
		TestEqual("RefCheck", TestIn.TestClass, TestOut.TestClass);
		TestEqual("RefCheck", TestIn.TestClassPath, TestOut.TestClassPath);
	});

	It("Imports from old string style path", [this]()
	{
		TObjectPtr<UToolsetJsonTestObject> TestOther = NewObject<UToolsetJsonTestObject>();
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestObject");

		FToolsetJsonTest TestOut;
		TSharedPtr<FJsonValue> OutJson = MakeShared<TJsonValueString<TCHAR>>(TestOther->GetPathName());
		TestTrue("Output", FToolsetJson::JsonDataToProperty(OutJson, Property, &TestOut.TestObject));
		TestEqual("RefCheck", TestOut.TestObject, TestOther);
	});

	It("Filters user visible properties schema", [this]()
	{
		TSharedPtr<FJsonObject> ClassSchema = FToolsetJson::StructToJsonSchema(
			UToolsetJsonTestObject::StaticClass(), true);
		TestTrue("TestData", ClassSchema.IsValid());
		if (ClassSchema)
		{
			const TSharedPtr<FJsonObject>* Properties = nullptr;
			TestTrue("Properties", ClassSchema->TryGetObjectField(TEXT("properties"), Properties));
			if (Properties)
			{
				TestTrue("Visible", Properties->Get()->HasField(TEXT("visibleProperty")));
				TestFalse("Hidden", Properties->Get()->HasField(TEXT("hiddenProperty")));
			}
		}
	});

	It("Filters user visible properties data", [this]()
	{
		TSharedPtr<FJsonObject> TestData = FToolsetJson::StructToJsonData(
			UToolsetJsonTestObject::StaticClass(), NewObject<UToolsetJsonTestObject>(), true);
		TestTrue("TestData", TestData.IsValid());
		if (TestData)
		{
			TestTrue("Visible", TestData->HasField(TEXT("visibleProperty")));
			TestFalse("Hidden", TestData->HasField(TEXT("hiddenProperty")));
		}
	});

	It("Can read defaults", [this]()
	{
		UFunction* FunctionPtr = UToolsetJsonTestObject::StaticClass()->FindFunctionByName("TestDefault");
		const TSharedPtr<FJsonObject> Schema = FToolsetJson::StructToJsonSchema(FunctionPtr);
		TestTrue("Schema", Schema.IsValid());
		if (!Schema.IsValid())
		{
			return;
		}
		const TSharedPtr<FJsonObject>* InputSchema = nullptr;
		TestTrue("Input", Schema->TryGetObjectField(TEXT("inputSchema"), InputSchema));
		if (InputSchema)
		{
			TestFalse("NoRequired", InputSchema->Get()->HasField(TEXT("required")));
			const TSharedPtr<FJsonObject>* Properties = nullptr;
			TestTrue("Properties", InputSchema->Get()->TryGetObjectField(TEXT("properties"), Properties));
			if (Properties)
			{
				const TSharedPtr<FJsonObject>* TestObject = nullptr;
				TestTrue("Input", Properties->Get()->TryGetObjectField(TEXT("testObject"), TestObject));
				if (TestObject)
				{
					TestTrue("Default", TestObject->Get()->GetField(TEXT("default"), EJson::Null)->IsNull());
				}
			}
		}
	});

}

#endif
