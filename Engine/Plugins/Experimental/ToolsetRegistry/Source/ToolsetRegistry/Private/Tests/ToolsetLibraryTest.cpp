// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "JsonObjectConverter.h"
#include "Misc/AutomationTest.h"

#include "Animation/AnimNode_Root.h"
#include "Tests/FunctionLibraryToolsetTest.h"
#include "ToolsetJsonTest.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

#if WITH_DEV_AUTOMATION_TESTS


BEGIN_DEFINE_SPEC(FToolsetLibrarySpec, "AI.ToolsetRegistry.ToolsetLibrarySpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)	
END_DEFINE_SPEC(FToolsetLibrarySpec)

void FToolsetLibrarySpec::Define()
{
	using namespace UE::ToolsetRegistry;
	using namespace UE::ToolsetRegistry::Internal;

	It("Generates schema from properties.", [this]()
	{
		FString PropertiesJson = UToolsetLibrary::ListStructProperties(
			UToolsetJsonTestObject::StaticClass());
		TSharedPtr<FJsonObject> JsonObject = JsonStringToJsonObject(PropertiesJson);
		TestTrue("Schema", JsonObject.IsValid());
		if (!JsonObject.IsValid())
		{
			return;
		}
		TestTrue("Schema", JsonObject->HasField(TEXT("visibleProperty")));
		TestFalse("Schema", JsonObject->HasField(TEXT("hiddenProperty")));
	});

	It("Gets values from properties.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TestObject->VisibleProperty = true;
		FString PropertiesJson = UToolsetLibrary::GetObjectProperties(
			TestObject, TArray<FName>({ FName("visibleProperty") }));
		TSharedPtr<FJsonObject> JsonObject = JsonStringToJsonObject(PropertiesJson);
		TestTrue("Schema", JsonObject.IsValid());
		if (!JsonObject.IsValid())
		{
			return;
		}
		bool IsVisible = false;
		TestTrue("GetProp", JsonObject->TryGetBoolField(TEXT("visibleProperty"), IsVisible));
		TestTrue("GetProp", IsVisible);
	});

	It("Sets values on properties.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TestFalse("SetProp", TestObject->VisibleProperty);
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetBoolField(TEXT("visibleProperty"), true);
		FString PropertiesJson = JsonToString(JsonObject.ToSharedRef());
		TestTrue("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, PropertiesJson));
		TestTrue("SetProp", TestObject->VisibleProperty);
	});

	It(TEXT("GetObjectProperties raises error with null object."), [this]()
	{
		FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(
			[this]()
			{
				FString PropertiesJson = UToolsetLibrary::GetObjectProperties(
					nullptr, TArray<FName>());
				TestTrue(TEXT("No properties"), PropertiesJson.IsEmpty());
			});
		TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
	});

	It("GetObjectProperties omits missing properties from result.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TestObject->VisibleProperty = true;
		FString PropertiesJson = UToolsetLibrary::GetObjectProperties(
			TestObject, { FName("visibleProperty"), FName("doesNotExist") });
		TSharedPtr<FJsonObject> JsonObject = JsonStringToJsonObject(PropertiesJson);
		TestTrue("Accessible property is present", JsonObject->HasField(TEXT("visibleProperty")));
		TestFalse("Missing property is absent", JsonObject->HasField(TEXT("doesNotExist")));
	});

	It("GetObjectProperties omits access-protected properties from result.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TestObject->VisibleProperty = true;
		FString PropertiesJson = UToolsetLibrary::GetObjectProperties(
			TestObject, { FName("visibleProperty"), FName("hiddenProperty") });
		TSharedPtr<FJsonObject> JsonObject = JsonStringToJsonObject(PropertiesJson);
		TestTrue("Accessible property is present", JsonObject->HasField(TEXT("visibleProperty")));
		TestFalse("Protected property is absent", JsonObject->HasField(TEXT("hiddenProperty")));
	});

	It("Returns false when setting values on non-existent properties.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetBoolField(TEXT("doesNotExist"), true);
		FString PropertiesJson = JsonToString(JsonObject.ToSharedRef());
		TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, PropertiesJson));
	});

	It("Returns false when setting access-protected properties.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetBoolField(TEXT("hiddenProperty"), true);
		TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
		TestFalse("Property not modified", TestObject->HiddenProperty);
	});

	It("Returns false when setting read-only properties.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetBoolField(TEXT("readOnlyProperty"), true);
		TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
		TestFalse("Property not modified", TestObject->ReadOnlyProperty);
	});

	It("Returns false when setting defaults-only properties on instances.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetBoolField(TEXT("defaultsOnlyProperty"), true);
		TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
		TestFalse("Property not modified", TestObject->DefaultsOnlyProperty);
	});

	It("Returns false when property value cannot be deserialized.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetStringField(TEXT("structProperty"), TEXT("not-a-vector"));
		AddExpectedError(TEXT("Unable to import JSON string into Vector property StructProperty"),
			EAutomationExpectedErrorFlags::Contains, 1);
		FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(
			[&]()
			{
				TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(
					TestObject, JsonToString(JsonObject.ToSharedRef())));
			});
		TestEqual("Property not modified", TestObject->StructProperty, FVector::ZeroVector);
		TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
	});

	It("Returns false when setting instance-only properties on templates.", [this]()
	{
		UToolsetJsonTestObject* TestObject =
			UToolsetJsonTestObject::StaticClass()->GetDefaultObject<UToolsetJsonTestObject>();
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetBoolField(TEXT("instanceOnlyProperty"), true);
		TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
		TestFalse("Property not modified", TestObject->InstanceOnlyProperty);
	});

	It("Gets subclasses of a class.", [this]()
	{
		TArray<FSoftClassPath> Subclasses = UToolsetLibrary::GetDerivedClasses(
			UToolsetDefinition::StaticClass());
		TestTrue("Subclass", Subclasses.Contains(FSoftClassPath(UFakeToolset::StaticClass())));
	});

	It(TEXT("GetDerivedClasses raises error with null object."), [this]()
	{
		FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(
			[this]()
			{
				TArray<FSoftClassPath> DerivedClasses = UToolsetLibrary::GetDerivedClasses(nullptr);
				TestTrue(TEXT("No classes"), DerivedClasses.IsEmpty());
			});
		TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
	});

	It("Gets substructs of a struct.", [this]()
	{
		TArray<UScriptStruct*> Substructs = UToolsetLibrary::GetDerivedStructs(
			FAnimNode_Base::StaticStruct());
		TestTrue("Subclass", Substructs.Contains(FAnimNode_Root::StaticStruct()));
	});

	It(TEXT("GetDerivedStructs raises error with null object."), [this]()
	{
		FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(
			[this]()
			{
				TArray<UScriptStruct*> DerivedStructs =
					UToolsetLibrary::GetDerivedStructs(nullptr);
				TestTrue(TEXT("No structs"), DerivedStructs.IsEmpty());
			});
		TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
	});
}

#endif
