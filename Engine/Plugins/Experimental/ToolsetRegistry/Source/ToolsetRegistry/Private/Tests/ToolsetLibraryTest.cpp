// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "JsonObjectConverter.h"
#include "Misc/AutomationTest.h"

#include "Animation/AnimNode_Root.h"
#include "Tests/BlueprintLibraryToolsetTest.h"
#include "ToolsetJsonTest.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/ToolsetLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS


BEGIN_DEFINE_SPEC(FToolsetLibrarySpec, "AI.ToolsetRegistry.ToolsetLibrarySpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)	
END_DEFINE_SPEC(FToolsetLibrarySpec)

void FToolsetLibrarySpec::Define()
{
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

	It("Returns false when setting values on non-existent properties.", [this]()
	{
		UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetBoolField(TEXT("doesNotExist"), true);
		FString PropertiesJson = JsonToString(JsonObject.ToSharedRef());
		TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, PropertiesJson));
	});

	It("Gets subclasses of a class.", [this]()
	{
		TArray<UClass*> Subclasses = UToolsetLibrary::GetDerivedClasses(
			UToolsetDefinition::StaticClass());
		TestTrue("Subclass", Subclasses.Contains(UFakeToolset::StaticClass()));
	});

	It("Gets substructs of a struct.", [this]()
	{
		TArray<UScriptStruct*> Substructs = UToolsetLibrary::GetDerivedStructs(
			FAnimNode_Base::StaticStruct());
		TestTrue("Subclass", Substructs.Contains(FAnimNode_Root::StaticStruct()));
	});
}

#endif
