// Copyright Epic Games, Inc. All Rights Reserved. 


#include "JsonUtilitiesTests.h"

#include "Modules/ModuleManager.h"

#if WITH_EDITOR
#include "Tests/AutomationEditorCommon.h"
#endif

#include "JsonSchema/JsonSchemaGenerator.h"


// Expected values.

// Tests.

#if WITH_DEV_AUTOMATION_TESTS

// JsonSchema functions are currently marker 'deprecated' as they are still 'experimental'.
// Remove this later once they are no longer deprecated..
PRAGMA_DISABLE_DEPRECATION_WARNINGS

#define DEBUG_PRINT_JSONS_TO_LOG 0


BEGIN_DEFINE_SPEC(FJsonUtilitiesEditorSpec, "System.Promotion.Editor.JsonUtilities",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FJsonUtilitiesEditorSpec)

void TestBasics(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Type, const FString& Description)
{
	Test.TestTrue("Valid schema", Schema.IsValid());
	if (!Type.IsEmpty())
	{
		FString FieldType;
		Test.TestTrue("Type", Schema->TryGetStringField("type", FieldType));
		Test.TestEqual("Type", Type, FieldType);
	}
	if (!Description.IsEmpty())
	{
		FString FieldDescription;
		Test.TestTrue("Description", Schema->TryGetStringField("description", FieldDescription));
		Test.TestEqual("Description", Description, FieldDescription);
	}
}

void TestFloat(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description,
	TOptional<float> Min = TOptional<float>(), TOptional<float> Max = TOptional<float>(), TOptional<float> Default = TOptional<float>())
{
	TestBasics(Test, Schema, "number", Description);
	if (Min)
	{
		float FieldMin;
		Test.TestTrue("Min", Schema->TryGetNumberField("minimum", FieldMin));
		Test.TestEqual("Min", Min.GetValue(), FieldMin);
	}
	if (Max)
	{
		float FieldMax;
		Test.TestTrue("Max", Schema->TryGetNumberField("maximum", FieldMax));
		Test.TestEqual("Max", Max.GetValue(), FieldMax);
	}
	if (Default)
	{
		float FieldDefault;
		Test.TestTrue("Default", Schema->TryGetNumberField("default", FieldDefault));
		Test.TestEqual("Default", Default.GetValue(), FieldDefault);
	}
}

void TestInteger(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description,
	TOptional<int> Min = TOptional<int>(), TOptional<int> Max = TOptional<int>(), TOptional<int> Default = TOptional<int>())
{
	TestBasics(Test, Schema, "integer", Description);
	if (Min)
	{
		int FieldMin;
		Test.TestTrue("Min", Schema->TryGetNumberField("minimum", FieldMin));
		Test.TestEqual("Min", Min.GetValue(), FieldMin);
	}
	if (Max)
	{
		int FieldMax;
		Test.TestTrue("Max", Schema->TryGetNumberField("maximum", FieldMax));
		Test.TestEqual("Max", Max.GetValue(), FieldMax);
	}
	if (Default)
	{
		int FieldDefault;
		Test.TestTrue("Default", Schema->TryGetNumberField("default", FieldDefault));
		Test.TestEqual("Default", Default.GetValue(), FieldDefault);
	}
}

void TestBoolean(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<bool> Default = TOptional<bool>())
{
	TestBasics(Test, Schema, "boolean", Description);
	if (Default)
	{
		bool FieldDefault;
		Test.TestTrue("Default", Schema->TryGetBoolField("default", FieldDefault));
		Test.TestEqual("Default", Default.GetValue(), FieldDefault);
	}
}

void TestString(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<FString> Default= TOptional<FString>())
{
	TestBasics(Test, Schema, "string", Description);
	if (Default)
	{
		FString FieldDefault;
		Test.TestTrue("Default", Schema->TryGetStringField("default", FieldDefault));
		Test.TestEqual("Default", Default.GetValue(), FieldDefault);
	}
}

void TestEnum(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, const TArray<FString>& Enums, TOptional<FString> Default = TOptional<FString>())
{
	TestBasics(Test, Schema, "string", Description);
	if (!Enums.IsEmpty())
	{
		TArray<FString> FieldEnums;
		Test.TestTrue("Enums", Schema->TryGetStringArrayField("enum", FieldEnums));
		Test.TestEqual("Enums", Enums, FieldEnums);
	}	
	if (Default)
	{
		FString FieldDefault;
		Test.TestTrue("Default", Schema->TryGetStringField("default", FieldDefault));
		Test.TestEqual("Default", Default.GetValue(), FieldDefault);
	}
}

void TestRequired(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const TArray<FString>& Required)
{
	TArray<FString> RequiredField;	
	Test.TestEqual("Required", Schema->TryGetStringArrayField("required", RequiredField), !Required.IsEmpty());
	if (!Required.IsEmpty())
	{
		Test.TestEqual("Required", Required.Num(), RequiredField.Num());
		for (auto& Item : Required)
		{
			Test.TestTrue("Required", RequiredField.Contains(Item));
		}
	}
}

void TestNumericProperties(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const TArray<FString>& PropertyNames, bool FloatValues = true)
{
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	Test.TestTrue("Properties", Schema->TryGetObjectField("properties", Properties));
	if (Properties)
	{		
		Test.TestEqual("Properties", Properties->Get()->Values.Num(), PropertyNames.Num());
		for (auto& PropertyName : PropertyNames)
		{
			const TSharedPtr<FJsonObject>* Property = nullptr;
			Test.TestTrue("Properties", Properties->Get()->TryGetObjectField(PropertyName, Property));
			if (Property)
			{
				if (FloatValues)
				{
					TestFloat(Test, *Property, "");
				}
				else
				{
					TestInteger(Test, *Property, "");
				}				
			}
		}
	}
}

void TestVector(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<FVector> Default = TOptional<FVector>())
{
	TestBasics(Test, Schema, "object", Description);
	TArray<FString> PropertyNames({ "x", "y", "z" });
	TestNumericProperties(Test, Schema, PropertyNames, true);
	TestRequired(Test, Schema, PropertyNames);
		
	if(Default)
	{
		const TSharedPtr<FJsonObject>* FieldDefault = nullptr;
		Test.TestTrue("Default", Schema->TryGetObjectField("default", FieldDefault));
		if (FieldDefault)
		{
			Test.TestEqual("Default", FieldDefault->Get()->Values.Num(), PropertyNames.Num());
			for (int i = 0; i < PropertyNames.Num(); ++i)
			{
				float PropertyValue;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetNumberField(PropertyNames[i], PropertyValue));
				Test.TestEqual("Default", PropertyValue, (float)Default.GetValue()[i]);
			}
		}
	}
}

void TestQuat(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<FQuat> Default = TOptional<FQuat>())
{
	TestBasics(Test, Schema, "object", Description);
	TArray<FString> PropertyNames({ "x", "y", "z", "w"});
	TestNumericProperties(Test, Schema, PropertyNames, true);
	TestRequired(Test, Schema, PropertyNames);

	if (Default)
	{
		const TSharedPtr<FJsonObject>* FieldDefault = nullptr;
		Test.TestTrue("Default", Schema->TryGetObjectField("default", FieldDefault));
		if (FieldDefault)
		{
			Test.TestEqual("Default", FieldDefault->Get()->Values.Num(), PropertyNames.Num());
			for (auto& PropertyName : PropertyNames)
			{
				double PropertyValue;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetNumberField(PropertyName, PropertyValue));
				if (PropertyName == "x")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().X);
				}
				else if (PropertyName == "y")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().Y);
				}
				else if (PropertyName == "z")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().Z);
				}
				else if (PropertyName == "w")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().W);
				}
			}
		}
	}
}

void TestRotator(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<FRotator> Default = TOptional<FRotator>())
{
	TestBasics(Test, Schema, "object", Description);
	TArray<FString> PropertyNames({ "yaw", "pitch", "roll" });
	TestNumericProperties(Test, Schema, PropertyNames, true);
	TestRequired(Test, Schema, PropertyNames);

	if (Default)
	{
		const TSharedPtr<FJsonObject>* FieldDefault = nullptr;
		Test.TestTrue("Default", Schema->TryGetObjectField("default", FieldDefault));
		if (FieldDefault)
		{
			Test.TestEqual("Default", FieldDefault->Get()->Values.Num(), PropertyNames.Num());
			for (auto& PropertyName : PropertyNames)
			{
				double PropertyValue;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetNumberField(PropertyName, PropertyValue));				
				if (PropertyName == "yaw")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().Yaw);
				}
				else if (PropertyName == "pitch")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().Pitch);
				}
				else if (PropertyName == "roll")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().Roll);
				}
			}
		}
	}
}

void TestTransform(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<FTransform> Default = TOptional<FTransform>())
{
	TestBasics(Test, Schema, "object", Description);
	TArray<FString> PropertyNames({ "translation", "rotation", "scale3D" });
	TestRequired(Test, Schema, PropertyNames);

	const TSharedPtr<FJsonObject>* Properties = nullptr;
	Test.TestTrue("Properties", Schema->TryGetObjectField("properties", Properties));
	if (Properties)
	{
		Test.TestEqual("Properties", Properties->Get()->Values.Num(), PropertyNames.Num());
		const TSharedPtr<FJsonObject>* Translation = nullptr;
		Test.TestTrue("Input", Properties->Get()->TryGetObjectField("translation", Translation));
		if (Translation)
		{
			TestVector(Test, *Translation, "");
		}

		const TSharedPtr<FJsonObject>* Quat = nullptr;
		Test.TestTrue("Input", Properties->Get()->TryGetObjectField("rotation", Quat));
		if (Quat)
		{
			TestQuat(Test, *Quat, "");
		}

		const TSharedPtr<FJsonObject>* Scale = nullptr;
		Test.TestTrue("Input", Properties->Get()->TryGetObjectField("scale3D", Scale));
		if (Scale)
		{
			TestVector(Test, *Scale, "");
		}
	}
	
	if (Default)
	{
		const TSharedPtr<FJsonObject>* FieldDefault = nullptr;
		Test.TestTrue("Default", Schema->TryGetObjectField("default", FieldDefault));
		if (FieldDefault)
		{
			Test.TestEqual("Properties", FieldDefault->Get()->Values.Num(), PropertyNames.Num());
			{
				const TSharedPtr<FJsonObject>* Translation = nullptr;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetObjectField("translation", Translation));
				if (Translation)
				{
					UScriptStruct* VectorStruct = TBaseStructure<FVector>::Get();
					FVector ParsedVector;
					FJsonObjectConverter::JsonObjectToUStruct(
						Translation->ToSharedRef(),
						VectorStruct,
						&ParsedVector
					);
					Test.TestEqual("Default", ParsedVector, Default.GetValue().GetLocation());
				}
			}
			
			{
				const TSharedPtr<FJsonObject>* Quat = nullptr;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetObjectField("rotation", Quat));
				if (Quat)
				{
					UScriptStruct* QuatStruct = TBaseStructure<FQuat>::Get();
					FQuat ParsedQuat;
					FJsonObjectConverter::JsonObjectToUStruct(
						Quat->ToSharedRef(),
						QuatStruct,
						&ParsedQuat
					);
					Test.TestEqual("Default", ParsedQuat, Default.GetValue().GetRotation());
				}
			}
			
			{
				const TSharedPtr<FJsonObject>* Scale = nullptr;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetObjectField("scale3D", Scale));
				if (Scale)
				{
					UScriptStruct* VectorStruct = TBaseStructure<FVector>::Get();
					FVector ParsedVector;
					FJsonObjectConverter::JsonObjectToUStruct(
						Scale->ToSharedRef(),
						VectorStruct,
						&ParsedVector
					);
					Test.TestEqual("Default", ParsedVector, Default.GetValue().GetScale3D());
				}
			}			
		}
	}	
}

void TestLinearColor(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<FLinearColor> Default = TOptional<FLinearColor>())
{
	TestBasics(Test, Schema, "object", Description);
	TArray<FString> PropertyNames({ "r", "g", "b", "a" });
	TestNumericProperties(Test, Schema, PropertyNames, true);
	TestRequired(Test, Schema, PropertyNames);

	if (Default)
	{
		const TSharedPtr<FJsonObject>* FieldDefault = nullptr;
		Test.TestTrue("Default", Schema->TryGetObjectField("default", FieldDefault));
		if (FieldDefault)
		{
			Test.TestEqual("Default", FieldDefault->Get()->Values.Num(), PropertyNames.Num());
			for (auto& PropertyName : PropertyNames)
			{
				float PropertyValue;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetNumberField(PropertyName, PropertyValue));
				if (PropertyName == "r")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().R);
				}
				else if (PropertyName == "g")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().G);
				}
				else if (PropertyName == "b")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().B);
				}
				else if (PropertyName == "a")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().A);
				}
			}
		}
	}
}

void TestColor(FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema, const FString& Description, TOptional<FColor> Default = TOptional<FColor>())
{
	TestBasics(Test, Schema, "object", Description);
	TArray<FString> PropertyNames({ "r", "g", "b", "a" });
	TestNumericProperties(Test, Schema, PropertyNames, false);
	TestRequired(Test, Schema, PropertyNames);

	if (Default)
	{
		const TSharedPtr<FJsonObject>* FieldDefault = nullptr;
		Test.TestTrue("Default", Schema->TryGetObjectField("default", FieldDefault));
		if (FieldDefault)
		{
			Test.TestEqual("Default", FieldDefault->Get()->Values.Num(), PropertyNames.Num());
			for (auto& PropertyName : PropertyNames)
			{
				uint8 PropertyValue;
				Test.TestTrue("Default", FieldDefault->Get()->TryGetNumberField(PropertyName, PropertyValue));
				if (PropertyName == "r")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().R);
				}
				else if (PropertyName == "g")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().G);
				}
				else if (PropertyName == "b")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().B);
				}
				else if (PropertyName == "a")
				{
					Test.TestEqual("Default", PropertyValue, Default.GetValue().A);
				}
			}
		}
	}
}

bool TestCustomCallback(const FProperty* Property, const FString& ParameterDefaultString, const TSharedRef<FJsonObject>& OutputSchema)
{
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{	
		if (StructProperty->Struct == TBaseStructure<FSoftClassPath>::Get())
		{
			if (ParameterDefaultString.IsEmpty())
			{
				OutputSchema->SetStringField(TEXT("type"), TEXT("string"));
			}
			else
			{
				OutputSchema->SetStringField(TEXT("default"), ParameterDefaultString);
			}
			return true;
		}		
	}
	return false;
}

void FJsonUtilitiesEditorSpec::Define()
{	
	BeforeEach([this]() -> void
		{
			// Loading this module will enable the collection of metadata for the schemas.
			static const TCHAR* JsonUtilitiesEditorModuleName = TEXT("JsonUtilitiesEditor");
			const IModuleInterface* Module = FModuleManager::Get().LoadModule(JsonUtilitiesEditorModuleName);
			TestTrue(
				FString::Printf(TEXT("Load module '%s'."), JsonUtilitiesEditorModuleName), 
				LIKELY(Module));
		});
	
	Describe(
		"Should generate JSON schemas from UClasses/UStructs/UProperties/UFunctions.", 
		[this]() -> void
		{
			It(
				"Should generate valid JSON schema from float property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestFloat");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestFloat(*this, Schema, "TestFloatDesc", -101.f, 102.f);
				});

			It(
				"Should generate valid JSON schema from int property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestInt");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestInteger(*this, Schema, "TestIntDesc", -201, 202);
				});

			It(
				"Should generate valid JSON schema from bool property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestBool");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestBoolean(*this, Schema, "TestBoolDesc");
				});

			It(
				"Should generate valid JSON schema from string property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestString");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestString(*this, Schema, "TestStringDesc");
				});

			It(
				"Should generate valid JSON schema from name property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestName");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestString(*this, Schema, "TestNameDesc");
				});

			It(
				"Should generate valid JSON schema from enum property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestEnum");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestEnum(*this, Schema, "TestEnumDesc", TArray<FString>({ "Zero", "One" }));
				});

			It(
				"Should generate valid JSON schema from UObject property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestObject");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestString(*this, Schema, "TestObjectDesc");
				});

			It(
				"Should generate valid JSON schema from UClass property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestClass");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestString(*this, Schema, "TestClassDesc");
				});

			It(
				"Should generate valid JSON schema from Struct property.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					FProperty* Prop = Struct->FindPropertyByName("TestNestedStruct");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Prop);
					TestBasics(*this, Schema, "object", "TestNestedStructDesc");
					const TSharedPtr<FJsonObject>* Properties = nullptr;
					TestTrue("Properties", Schema->TryGetObjectField("properties", Properties));
					if (Properties)
					{
						const TSharedPtr<FJsonObject>* Property = nullptr;
						TestTrue("Properties", Properties->Get()->TryGetObjectField("TestNestedStructFloat", Property));
						if (Property)
						{
							TestFloat(*this, *Property, "TestNestedFloatDesc", -301.f, 302.f);
							Property = nullptr;
						}
					}
				});

			It(
				"Should generate valid JSON schema from structs.",
				[this]() -> void
				{
					UStruct* Struct = FJsonUtilitiesFakeStruct::StaticStruct();
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject(Struct);
					TestBasics(*this, Schema, "object", "TestStructDesc");
					const TSharedPtr<FJsonObject>* Properties = nullptr;
					TestTrue("Properties", Schema->TryGetObjectField("properties", Properties));
					if (Properties)
					{
						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestFloat", Property));
							if (Property)
							{
								TestFloat(*this, *Property, "TestFloatDesc", -101.f, 102.f);
							}
						}

						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestInt", Property));
							if (Property)
							{
								TestInteger(*this, *Property, "TestIntDesc", -201, 202);
							}
						}

						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestBool", Property));
							if (Property)
							{
								TestBoolean(*this, *Property, "TestBoolDesc");
							}
						}

						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestString", Property));
							if (Property)
							{
								TestString(*this, *Property, "TestStringDesc");
							}
						}

						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestName", Property));
							if (Property)
							{
								TestString(*this, *Property, "TestNameDesc");
							}
						}

						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestObject", Property));
							if (Property)
							{
								TestString(*this, *Property, "TestObjectDesc");
							}
						}

						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestClass", Property));
							if (Property)
							{
								TestString(*this, *Property, "TestClassDesc");
							}
						}

						{
							const TSharedPtr<FJsonObject>* Property = nullptr;
							TestTrue("Properties", Properties->Get()->TryGetObjectField("TestNestedStruct", Property));
							if (Property)
							{
								TestBasics(*this, *Property, "object", "TestNestedStructDesc");
							}
						}
					}
				});

			It(
				"Should generate valid JSON schema from a UClass.",
				[this]() -> void
				{
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject<UJsonUtilitiesFakeClass>();
					TestBasics(*this, Schema, "object", "TestClassDesc");
					const TSharedPtr<FJsonObject>* Properties = nullptr;
					TestTrue("Properties", Schema->TryGetObjectField("properties", Properties));
					if (Properties)
					{
						const TSharedPtr<FJsonObject>* Property = nullptr;
						TestTrue("Properties", Properties->Get()->TryGetObjectField("TestFloat", Property));
						if (Property)
						{
							TestFloat(*this, *Property, "TestFloatDesc", -101.f, 102.f);
						}
					}
				});

			It(
				"Should generate JSON schema from a basic UFunction.",
				[this]() -> void
				{
					UFunction* FunctionPtr = UJsonUtilitiesFakeClass::StaticClass()->FindFunctionByName("TestFunc");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject(FunctionPtr);
					TestTrue("Schema", Schema.IsValid());
					TestBasics(*this, Schema, "", "TestFuncDesc");
					const TSharedPtr<FJsonObject>* InputSchema = nullptr;
					TestTrue("Input", Schema->TryGetObjectField("inputSchema", InputSchema));
					if (InputSchema)
					{
						TestBasics(*this, *InputSchema, "object", "");

						const TSharedPtr<FJsonObject>* Properties = nullptr;
						TestTrue("Input", InputSchema->Get()->TryGetObjectField("properties", Properties));
						if (Properties)
						{
							TestEqual("Input", Properties->Get()->Values.Num(), 12);
							TestRequired(*this, *InputSchema, TArray<FString>({ "requiredParam" }));

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("requiredParam", Property));
								if (Property)
								{
									TestInteger(*this, *Property, "TestRequiredDesc");
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("boolParam", Property));
								if (Property)
								{
									TestBoolean(*this, *Property, "TestBoolDesc", true);
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("floatParam", Property));
								if (Property)
								{
									TestFloat(*this, *Property, "TestFloatDesc", TOptional<float>(), TOptional<float>(), 1.23f);
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("enumParam", Property));
								if (Property)
								{
									TestEnum(*this, *Property, "TestEnumDesc", TArray<FString>(), FString("One"));
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("stringParam", Property));
								if (Property)
								{
									TestString(*this, *Property, "TestStringDesc", FString("foo"));
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("nameParam", Property));
								if (Property)
								{
									TestString(*this, *Property, "TestNameDesc", FString("bar"));
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("objectParam", Property));
								if (Property)
								{
									TestString(*this, *Property, "TestObjectDesc", FString(""));
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("linearColorParam", Property));
								if (Property)
								{
									TestLinearColor(*this, *Property, "TestLinearColorDesc", FLinearColor(0.1f, 0.2f, 0.3f, 0.4f));
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("colorParam", Property));
								if (Property)
								{
									TestColor(*this, *Property, "TestColorDesc", FColor(10, 20, 30, 40));
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("rotatorParam", Property));
								if (Property)
								{
									TestRotator(*this, *Property, "TestRotatorDesc", FRotator(20, 10, 30));
								}
							}

							{
								const TSharedPtr<FJsonObject>* Property = nullptr;
								TestTrue("Input", Properties->Get()->TryGetObjectField("vectorParam", Property));
								if (Property)
								{
									TestVector(*this, *Property, "TestVectorDesc", FVector(1.f, 2.f, 3.f));
								}
							}
						}
					}

					const TSharedPtr<FJsonObject>* OutputSchema = nullptr;
					TestTrue("Output", Schema->TryGetObjectField("outputSchema", OutputSchema));
					if (OutputSchema)
					{
						TestEqual("Output", OutputSchema->Get()->Values.Num(), 3);
						TestBasics(*this, *OutputSchema, "object", "");
						TestRequired(*this, *OutputSchema, TArray<FString>({ "returnValue" }));

						const TSharedPtr<FJsonObject>* Properties = nullptr;
						TestTrue("Output", OutputSchema->Get()->TryGetObjectField("properties", Properties));
						if (Properties)
						{
							TestEqual("Output", Properties->Get()->Values.Num(), 1);
							const TSharedPtr<FJsonObject>* ReturnValue = nullptr;
							TestTrue("Output", Properties->Get()->TryGetObjectField("returnValue", ReturnValue));
							if (ReturnValue)
							{
								TestFloat(*this, *ReturnValue, "TestReturnDesc");
							}
						}
					}
				});

			It(
				"Should generate JSON schema from a UFunction with custom structs with defaults.",
				[this]() -> void
				{
					UFunction* FunctionPtr = UJsonUtilitiesFakeClass::StaticClass()->FindFunctionByName("TestEngineStructFunc");
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject(FunctionPtr);
					TestTrue("Schema", Schema.IsValid());
					TestBasics(*this, Schema, "", "TestEngineStructFuncDesc");

					const TSharedPtr<FJsonObject>* InputSchema = nullptr;
					TestTrue("Input", Schema->TryGetObjectField("inputSchema", InputSchema));
					if (InputSchema)
					{
						TestBasics(*this, *InputSchema, "object", "");
						TestRequired(*this, *InputSchema, TArray<FString>());
						const TSharedPtr<FJsonObject>* Properties = nullptr;
						TestTrue("Input", InputSchema->Get()->TryGetObjectField("properties", Properties));
						if (Properties)
						{
							const TSharedPtr<FJsonObject>* Transform = nullptr;
							TestTrue("Input", Properties->Get()->TryGetObjectField("transform", Transform));
							if (Transform)
							{
								TestTransform(*this, *Transform, "TestEngineStructFuncParamTransformDesc",
									FTransform(FQuat(0.1, 0.2, 0.3, 0.4), FVector(1, 2, 3), FVector(10, 20, 30)));
							}
						}
					}

					const TSharedPtr<FJsonObject>* OutputSchema = nullptr;
					TestTrue("Output", Schema->TryGetObjectField("outputSchema", OutputSchema));
					if (OutputSchema)
					{
						TestEqual("Output", OutputSchema->Get()->Values.Num(), 3);
						TestBasics(*this, *OutputSchema, "object", "");
						TestRequired(*this, *OutputSchema, TArray<FString>({ "returnValue" }));
						const TSharedPtr<FJsonObject>* Properties = nullptr;
						TestTrue("Output", OutputSchema->Get()->TryGetObjectField("properties", Properties));
						if (Properties)
						{
							TestEqual("Output", Properties->Get()->Values.Num(), 1);
							const TSharedPtr<FJsonObject>* ReturnValue = nullptr;
							TestTrue("Output", Properties->Get()->TryGetObjectField("returnValue", ReturnValue));
							if (ReturnValue)
							{
								TestEqual("Output", ReturnValue->Get()->Values.Num(), 4);
								TestBasics(*this, *ReturnValue, "object", "TestEngineStructFuncReturnValueDesc");
								TestRequired(*this, *ReturnValue, TArray<FString>({ "testNestedStructFloat" }));
								TestTrue("Output", ReturnValue->Get()->TryGetObjectField("properties", Properties));
								if (Properties)
								{
									TestEqual("Output", Properties->Get()->Values.Num(), 1);
									const TSharedPtr<FJsonObject>* FloatProperty = nullptr;
									TestTrue("Output", Properties->Get()->TryGetObjectField("testNestedStructFloat", FloatProperty));
									if (FloatProperty)
									{
										TestFloat(*this, *FloatProperty, "TestNestedFloatDesc", -301.f, 302.f);
									}
								}
							}
						}
					}
				});

			It(
				"Should not generate JSON schema from an UFunction with non-Json-able params.",
				[this]() -> void
				{									
					UFunction* FunctionPtr = UJsonUtilitiesFakeClass::StaticClass()->FindFunctionByName("TestIllegalFunc");
					if (!TestTrue("Found named function.", LIKELY(FunctionPtr)))
					{
						return;
					}
				
					AddExpectedError(TEXT(".*unhandled during Json schema generation.*"),
						EAutomationExpectedErrorFlags::Contains, INDEX_NONE);
						
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject(FunctionPtr);
					TestFalse("Schema is invalid.", Schema.IsValid());					
			});

			It(
				"Should support custom callbacks.",
				[this]() -> void
				{
					UFunction* FunctionPtr = UJsonUtilitiesFakeClass::StaticClass()->FindFunctionByName("TestEngineCustomizedFunc");
					FJsonSchemaPropertyFilter::CustomCallback CustomCallback;
					CustomCallback.BindStatic(TestCustomCallback);
					FJsonSchemaPropertyFilter PropertyFilter;
					PropertyFilter.CustomCb = &CustomCallback;
					const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject(FunctionPtr, PropertyFilter);
					TestTrue("Schema", Schema.IsValid());
					TestBasics(*this, Schema, "", "TestCustomizedFuncDesc");
					const TSharedPtr<FJsonObject>* InputSchema = nullptr;
					TestTrue("Input", Schema->TryGetObjectField("inputSchema", InputSchema));
					if (InputSchema)
					{
						TestBasics(*this, *InputSchema, "object", "");
						TestRequired(*this, *InputSchema, TArray<FString>());
						const TSharedPtr<FJsonObject>* Properties = nullptr;
						TestTrue("Input", InputSchema->Get()->TryGetObjectField("properties", Properties));
						if (Properties)
						{
							const TSharedPtr<FJsonObject>* SoftPath = nullptr;
							TestTrue("Input", Properties->Get()->TryGetObjectField("softPath", SoftPath));
							if (SoftPath)
							{
								TestString(*this, *SoftPath, "TestSoftPathDesc", FString("/Engine/StaticMesh.StaticMesh"));
							}
						}
					}
				});
	});
}

// See comment above.
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#endif
