// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectToolsetTestFixtures.h"

#include "AssetToolsModule.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/DataAsset.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Engine/World.h"
#include "Factories/BlueprintFactory.h"
#include "GameFramework/Actor.h"
#include "IAssetTools.h"
#include "Materials/MaterialAggregate.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ObjectToolset.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FObjectToolsetSpec, "AIAssistant.Toolsets.EditorToolset.ObjectToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)

	// Captures the error raised by a tool call, or empty if none was raised.
	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	TSharedPtr<FJsonObject> ParseJson(const FString& JsonString)
	{
		TSharedPtr<FJsonObject> Result;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
		FJsonSerializer::Deserialize(Reader, Result);
		return Result;
	}

END_DEFINE_SPEC(FObjectToolsetSpec)

void FObjectToolsetSpec::Define()
{
	Describe(TEXT("GetClass"), [this]()
	{
		It(TEXT("returns the class of an object instance"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			TestEqual(TEXT("Class matches"), UObjectToolset::GetClass(Object.Get()),
				UObjectToolsetTestObject::StaticClass());
		});

		It(TEXT("returns a class unchanged"), [this]()
		{
			TestEqual(TEXT("Class unchanged"),
				UObjectToolset::GetClass(UObjectToolsetTestObject::StaticClass()),
				UObjectToolsetTestObject::StaticClass());
		});
	});

	Describe(TEXT("ListProperties"), [this]()
	{
		It(TEXT("schema lists an object's properties"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			const FString Schema = UObjectToolset::ListProperties(Object.Get(), TEXT(""), 1, true);
			TestTrue(TEXT("Has aNumber"), Schema.Contains(TEXT("aNumber")));
			TestTrue(TEXT("Has aString"), Schema.Contains(TEXT("aString")));
		});

		It(TEXT("schema lists a class's properties"), [this]()
		{
			const FString Schema =
				UObjectToolset::ListProperties(UObjectToolsetTestObject::StaticClass(), TEXT(""), 1, true);
			TestTrue(TEXT("Has aNumber"), Schema.Contains(TEXT("aNumber")));
			TestTrue(TEXT("Has aString"), Schema.Contains(TEXT("aString")));
		});

		It(TEXT("reports index ranges for populated arrays"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			Container->IntArray = {1, 2, 3};
			const FString Listing = UObjectToolset::ListProperties(Container.Get());
			TestTrue(TEXT("Reports range"), Listing.Contains(TEXT("intArray[0..2]")));
		});

		It(TEXT("default depth does not expand nested structs"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			TestTrue(TEXT("Collapsed by default"),
				UObjectToolset::ListProperties(Container.Get()).Contains(TEXT("structProp {...}")));
			TestTrue(TEXT("Expands at depth two"),
				UObjectToolset::ListProperties(Container.Get(), TEXT(""), 2).Contains(TEXT("structProp { name")));
		});

		It(TEXT("root narrows the listing to a subtree"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const FString Listing = UObjectToolset::ListProperties(Container.Get(), TEXT("StructProp"));
			TestTrue(TEXT("Has name"), Listing.Contains(TEXT("name")));
			TestFalse(TEXT("No intArray"), Listing.Contains(TEXT("intArray")));
		});

		It(TEXT("schema depth defaults to one"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const TSharedPtr<FJsonObject> Schema =
				ParseJson(UObjectToolset::ListProperties(Container.Get(), TEXT(""), 1, true));
			if (TestTrue(TEXT("Schema parses"), Schema.IsValid()))
			{
				const TSharedPtr<FJsonObject>* StructPropField = nullptr;
				if (TestTrue(TEXT("Has structProp"), Schema->TryGetObjectField(TEXT("structProp"), StructPropField)))
				{
					TestFalse(TEXT("Not expanded"), (*StructPropField)->HasField(TEXT("properties")));
				}
			}
		});

		It(TEXT("schema root narrows to a subtree"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const FString Schema =
				UObjectToolset::ListProperties(Container.Get(), TEXT("StructProp"), 1, true);
			TestTrue(TEXT("Has name"), Schema.Contains(TEXT("name")));
			TestFalse(TEXT("No intArray"), Schema.Contains(TEXT("intArray")));
		});

		It(TEXT("schema mode refuses a subscript root"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const FString Error = CaptureError([&]()
			{
				UObjectToolset::ListProperties(Container.Get(), TEXT("OuterArray[0]"), 0, true);
			});
			TestTrue(TEXT("Subscript raises"), Error.Contains(TEXT("omit the subscript")));

			const FString Schema = UObjectToolset::ListProperties(Container.Get(), TEXT("OuterArray"), 0, true);
			TestTrue(TEXT("Still works without the bracket"), Schema.Contains(TEXT("innerItems")));
		});

		It(TEXT("a Blueprint lists its CDO's defaults"), [this]()
		{
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
			const FString Name = FString::Printf(
				TEXT("BP_ObjectToolsetTestFixture_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
			UBlueprint* Blueprint = Cast<UBlueprint>(
				AssetTools.CreateAsset(Name, TEXT("/Engine/Transient"), UBlueprint::StaticClass(), Factory));
			if (TestNotNull(TEXT("Blueprint created"), Blueprint))
			{
				const FString Listing = UObjectToolset::ListProperties(Blueprint);
				TestFalse(TEXT("No unresolved entries"), Listing.Contains(TEXT("[?]")));
			}
		});
	});

	Describe(TEXT("GetProperties"), [this]()
	{
		It(TEXT("reads a property's value"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			Object->ANumber = 10.f;
			const FString Result = UObjectToolset::GetProperties(Object.Get(), {FName(TEXT("ANumber"))});
			TestTrue(TEXT("Contains value"), Result.Contains(TEXT("10")));
		});

		It(TEXT("raises when a property does not exist"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			const FString Error = CaptureError([&]()
			{
				UObjectToolset::GetProperties(Object.Get(), {FName(TEXT("DoesNotExist"))});
			});
			TestTrue(TEXT("Names the unreadable property"),
				Error.Contains(TEXT("the following properties could not be read: DoesNotExist")));
		});

		It(TEXT("reads a nested path"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			UObjectToolset::SetProperties(Container.Get(), TEXT("{\"StructProp.Name\":\"deep\"}"));
			const FString Result =
				UObjectToolset::GetProperties(Container.Get(), {FName(TEXT("StructProp.Name"))});
			TestTrue(TEXT("Contains deep"), Result.Contains(TEXT("deep")));
		});
	});

	Describe(TEXT("SetProperties"), [this]()
	{
		It(TEXT("writes a property's value"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			TestTrue(TEXT("Set succeeds"),
				UObjectToolset::SetProperties(Object.Get(), TEXT("{\"ANumber\":10}")));
			TestEqual(TEXT("Value updated"), Object->ANumber, 10.f);
		});

		It(TEXT("raises when a property does not exist"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			const FString Error = CaptureError([&]()
			{
				UObjectToolset::SetProperties(Object.Get(), TEXT("{\"DoesNotExist\":10}"));
			});
			TestTrue(TEXT("Names the unknown property and class"),
				Error.Contains(TEXT("no such property on ObjectToolsetTestObject: 'DoesNotExist'. Valid properties:")));
			TestTrue(TEXT("Suggests aNumber"), Error.Contains(TEXT("aNumber")));
			TestTrue(TEXT("Suggests aString"), Error.Contains(TEXT("aString")));
		});

		// RequireEditable's level-instance gate has no dedicated coverage here yet - it needs a
		// real level instance in a non-editing state, which this spec does not set up. This case
		// only exercises the common fast path: an actor that isn't inside any level instance.
		It(TEXT("does not raise for an actor outside any level instance"), [this]()
		{
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (TestNotNull(TEXT("Editor world available"), World))
			{
				AActor* Actor = World->SpawnActor<AActor>();
				const FString Error = CaptureError([&]()
				{
					UObjectToolset::SetProperties(Actor, TEXT("{}"));
				});
				TestTrue(TEXT("No level-instance error"), Error.IsEmpty());
				Actor->Destroy();
			}
		});
	});

	Describe(TEXT("ResetProperties"), [this]()
	{
		It(TEXT("resets properties to defaults"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			Object->ANumber = 42.f;
			Object->AString = TEXT("modified");
			TestTrue(TEXT("Reset succeeds"),
				UObjectToolset::ResetProperties(Object.Get(), {FName(TEXT("ANumber")), FName(TEXT("AString"))}));
			TestEqual(TEXT("Number reset"), Object->ANumber, 0.f);
			TestEqual(TEXT("String reset"), Object->AString, FString());
		});

		It(TEXT("leaves untouched properties alone"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			Object->ANumber = 42.f;
			Object->AString = TEXT("modified");
			TestTrue(TEXT("Reset succeeds"),
				UObjectToolset::ResetProperties(Object.Get(), {FName(TEXT("ANumber"))}));
			TestEqual(TEXT("Number reset"), Object->ANumber, 0.f);
			TestEqual(TEXT("String untouched"), Object->AString, FString(TEXT("modified")));
		});

		It(TEXT("raises when a property does not exist"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			const FString Error = CaptureError([&]()
			{
				UObjectToolset::ResetProperties(Object.Get(), {FName(TEXT("DoesNotExist"))});
			});
			TestTrue(TEXT("Unknown property raises"), Error.Contains(TEXT("could not be read")));
		});

		It(TEXT("resets a nested path"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			UObjectToolset::SetProperties(Container.Get(), TEXT("{\"StructProp.Name\":\"changed\"}"));
			TestTrue(TEXT("Reset succeeds"),
				UObjectToolset::ResetProperties(Container.Get(), {FName(TEXT("StructProp.Name"))}));
			const TSharedPtr<FJsonObject> Result =
				ParseJson(UObjectToolset::GetProperties(Container.Get(), {FName(TEXT("StructProp.Name"))}));
			if (TestTrue(TEXT("Result parses"), Result.IsValid()))
			{
				FString Value;
				TestTrue(TEXT("Has StructProp.Name"), Result->TryGetStringField(TEXT("StructProp.Name"), Value));
				TestEqual(TEXT("Reset to the exact empty default"), Value, FString());
			}
		});
	});

	Describe(TEXT("SearchSubclasses"), [this]()
	{
		It(TEXT("finds subclasses of a base class"), [this]()
		{
			const TArray<FSoftClassPath> Subclasses =
				UObjectToolset::SearchSubclasses(UPrimaryDataAsset::StaticClass());
			TestTrue(TEXT("Contains PrimaryAssetLabel"),
				Subclasses.Contains(FSoftClassPath(UPrimaryAssetLabel::StaticClass())));
		});

		It(TEXT("filters by name substring"), [this]()
		{
			const TArray<FSoftClassPath> Subclasses =
				UObjectToolset::SearchSubclasses(UDataAsset::StaticClass(), TEXT("Mat"));
			TestTrue(TEXT("Contains MaterialAggregate"),
				Subclasses.Contains(FSoftClassPath(UMaterialAggregate::StaticClass())));
		});

		It(TEXT("returns empty when nothing matches"), [this]()
		{
			const TArray<FSoftClassPath> Subclasses =
				UObjectToolset::SearchSubclasses(UDataAsset::StaticClass(), TEXT("ZZZNoSuchClass"));
			TestEqual(TEXT("No matches"), Subclasses.Num(), 0);
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
