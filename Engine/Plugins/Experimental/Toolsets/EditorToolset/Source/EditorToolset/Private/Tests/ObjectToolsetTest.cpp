// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectToolsetTestFixtures.h"

#include "AssetToolsModule.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/DataAsset.h"
#include "Engine/Level.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Factories/BlueprintFactory.h"
#include "GameFramework/Actor.h"
#include "IAssetTools.h"
#include "Materials/MaterialAggregate.h"
#include "Misc/AutomationTest.h"
#include "ObjectToolset.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ToolsetRegistry/Tests/TestAssetSandbox.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PropertyVisitor.h"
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

	// Whether some element of a names listing contains Fragment.
	bool HasElementContaining(const TArray<FString>& Listing, const TCHAR* Fragment)
	{
		return Listing.ContainsByPredicate([Fragment](const FString& Element)
		{
			return Element.Contains(Fragment);
		});
	}

	// The override FOverridableManager records on an object's ANumber.
	EOverriddenPropertyOperation GetANumberOverride(const UObjectToolsetTestObject* Object)
	{
		const FProperty* Property = FindFieldChecked<FProperty>(
			UObjectToolsetTestObject::StaticClass(), GET_MEMBER_NAME_CHECKED(UObjectToolsetTestObject, ANumber));
		return FOverridableManager::Get().GetOverriddenPropertyOperation(Object, FPropertyVisitorPath{FPropertyVisitorInfo(Property)});
	}

	// Where Blueprint fixtures are created
	TUniquePtr<FTestAssetSandbox> Sandbox;

	UBlueprint* CreateBlueprint(UClass* ParentClass)
	{
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		const FString Name = FTestAssetSandbox::UniqueName(TEXT("BP_ObjectToolsetTestFixture"));
		UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
		Factory->ParentClass = ParentClass;
		return Cast<UBlueprint>(
			AssetTools.CreateAsset(Name, Sandbox->Folder(), UBlueprint::StaticClass(), Factory));
	}

END_DEFINE_SPEC(FObjectToolsetSpec)

void FObjectToolsetSpec::Define()
{
	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FTestAssetSandbox>(TEXT("ObjectToolsetSpecTemp"));
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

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

	Describe(TEXT("GetPropertySchema"), [this]()
	{
		It(TEXT("lists an object's properties"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			const FString Schema = UObjectToolset::GetPropertySchema(Object.Get());
			TestTrue(TEXT("Has aNumber"), Schema.Contains(TEXT("aNumber")));
			TestTrue(TEXT("Has aString"), Schema.Contains(TEXT("aString")));
		});

		It(TEXT("lists a class's properties"), [this]()
		{
			const FString Schema = UObjectToolset::GetPropertySchema(UObjectToolsetTestObject::StaticClass());
			TestTrue(TEXT("Has aNumber"), Schema.Contains(TEXT("aNumber")));
			TestTrue(TEXT("Has aString"), Schema.Contains(TEXT("aString")));
		});

		It(TEXT("depth defaults to one"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const TSharedPtr<FJsonObject> Schema = ParseJson(UObjectToolset::GetPropertySchema(Container.Get()));
			if (TestTrue(TEXT("Schema parses"), Schema.IsValid()))
			{
				const TSharedPtr<FJsonObject>* StructPropField = nullptr;
				if (TestTrue(TEXT("Has structProp"), Schema->TryGetObjectField(TEXT("structProp"), StructPropField)))
				{
					TestFalse(TEXT("Not expanded"), (*StructPropField)->HasField(TEXT("properties")));
				}
			}
		});

		It(TEXT("root narrows to a subtree"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const FString Schema = UObjectToolset::GetPropertySchema(Container.Get(), TEXT("StructProp"));
			TestTrue(TEXT("Has name"), Schema.Contains(TEXT("name")));
			TestFalse(TEXT("No intArray"), Schema.Contains(TEXT("intArray")));
		});

		It(TEXT("refuses a subscript root"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const FString Error = CaptureError([&]()
			{
				UObjectToolset::GetPropertySchema(Container.Get(), TEXT("OuterArray[0]"), 0);
			});
			TestTrue(TEXT("Subscript raises"), Error.Contains(TEXT("omit the subscript")));

			const FString Schema = UObjectToolset::GetPropertySchema(Container.Get(), TEXT("OuterArray"), 0);
			TestTrue(TEXT("Still works without the bracket"), Schema.Contains(TEXT("innerItems")));
		});
	});

	Describe(TEXT("ListProperties"), [this]()
	{
		It(TEXT("lists one element per property as a path relative to the root"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(NewObject<UObjectToolsetTestContainerObject>());
			Container->IntArray = {1, 2, 3};
			const TArray<FString> Listing = UObjectToolset::ListProperties(Container.Get());
			TestTrue(TEXT("A leaf is one element"), Listing.Contains(TEXT("intArray[0..2]")));
			TestTrue(TEXT("A collapsed struct is one element"), Listing.Contains(TEXT("structProp {...}")));
			const TArray<FString> Deeper = UObjectToolset::ListProperties(Container.Get(), TEXT(""), TEXT(""), 2);
			TestTrue(TEXT("An expanded struct is one element"), Deeper.Contains(TEXT("structProp")));
			TestTrue(TEXT("Its field is another, under its path"), Deeper.Contains(TEXT("structProp.name")));
		});

		It(TEXT("returns no element when nothing matches the filter"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(NewObject<UObjectToolsetTestContainerObject>());
			TestTrue(TEXT("Empty"), UObjectToolset::ListProperties(Container.Get(), TEXT(""), TEXT("zzz")).IsEmpty());
		});

		It(TEXT("default depth does not expand nested structs"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			TestTrue(TEXT("Collapsed by default"),
				UObjectToolset::ListProperties(Container.Get()).Contains(TEXT("structProp {...}")));
			TestTrue(TEXT("Expands at depth two"),
				UObjectToolset::ListProperties(Container.Get(), TEXT(""), TEXT(""), 2).Contains(TEXT("structProp.name")));
		});

		It(TEXT("root narrows the listing to a subtree"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(
				NewObject<UObjectToolsetTestContainerObject>());
			const TArray<FString> Listing = UObjectToolset::ListProperties(Container.Get(), TEXT("StructProp"));
			TestTrue(TEXT("Has name"), Listing.Contains(TEXT("name")));
			TestFalse(TEXT("No intArray"), HasElementContaining(Listing, TEXT("intArray")));
		});

		It(TEXT("name filter narrows the names listing"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestContainerObject> Container(NewObject<UObjectToolsetTestContainerObject>());
			const TArray<FString> Listing = UObjectToolset::ListProperties(Container.Get(), TEXT(""), TEXT("intarr"));
			TestTrue(TEXT("Has intArray"), HasElementContaining(Listing, TEXT("intArray")));
			TestFalse(TEXT("No structProp"), HasElementContaining(Listing, TEXT("structProp")));
		});

		It(TEXT("a Blueprint lists its CDO's defaults"), [this]()
		{
			UBlueprint* Blueprint = CreateBlueprint(AActor::StaticClass());
			if (TestNotNull(TEXT("Blueprint created"), Blueprint))
			{
				TestFalse(TEXT("No unresolved entries"), HasElementContaining(UObjectToolset::ListProperties(Blueprint), TEXT("[?]")));
			}
		});
	});

	Describe(TEXT("ListProperties with bChangedOnly"), [this]()
	{
		It(TEXT("maps a Blueprint to its CDO"), [this]()
		{
			UBlueprint* Blueprint = CreateBlueprint(UObjectToolsetTestObject::StaticClass());
			if (!TestNotNull(TEXT("Blueprint created"), Blueprint))
			{
				return;
			}
			UObjectToolsetTestObject* CDO = CastChecked<UObjectToolsetTestObject>(Blueprint->GeneratedClass->GetDefaultObject());
			CDO->Count = 4;

			TestEqual(TEXT("Only the edited default"),
				UObjectToolset::ListProperties(Blueprint, TEXT(""), TEXT(""), 1, true), TArray<FString>{ TEXT("count") });
		});

		It(TEXT("refuses bare fields"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			Object->BareField = 6;
			TestEqual(TEXT("Nothing listed"), UObjectToolset::ListProperties(Object.Get(), TEXT(""), TEXT(""), 1, true).Num(), 0);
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
				Error.Contains(TEXT("the following properties could not be read:\n  - 'DoesNotExist'")));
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
			if (TestNotNull(TEXT("Editor world available"), World) && World)
			{
				// This spawns into the user's open level, so restore its dirty state afterward
				UPackage* LevelPackage = World->GetCurrentLevel()->GetOutermost();
				const bool bLevelWasDirty = LevelPackage->IsDirty();

				AActor* Actor = World->SpawnActor<AActor>();
				UPackage* ExternalActorPackage = Actor->GetExternalPackage();
				const FString Error = CaptureError([&]()
				{
					UObjectToolset::SetProperties(Actor, TEXT("{}"));
				});
				TestTrue(TEXT("No level-instance error"), Error.IsEmpty());
				Actor->Destroy();

				if (ExternalActorPackage)
				{
					ExternalActorPackage->ClearDirtyFlag();
				}
				if (!bLevelWasDirty)
				{
					LevelPackage->ClearDirtyFlag();
				}
			}
		});

		It(TEXT("rejects a native CDO and leaves it unchanged"), [this]()
		{
			UObjectToolsetTestContainerObject* CDO = GetMutableDefault<UObjectToolsetTestContainerObject>();
			const FString Error = CaptureError([CDO]()
			{
				UObjectToolset::SetProperties(CDO, TEXT("{\"StructProp.Name\":\"changed\"}"));
			});
			TestTrue(TEXT("Refused as non-Blueprint default data"), Error.Contains(TEXT("not a Blueprint class")));
			TestEqual(TEXT("CDO unchanged"), CDO->StructProp.Name, FString());
		});

		It(TEXT("rejects a default subobject of a native CDO"), [this]()
		{
			UStaticMeshComponent* Component = GetMutableDefault<AStaticMeshActor>()->GetStaticMeshComponent();
			if (TestNotNull(TEXT("CDO has a mesh component"), Component))
			{
				const FString Error = CaptureError([Component]()
				{
					UObjectToolset::SetProperties(Component, TEXT("{\"bHiddenInGame\":true}"));
				});
				TestTrue(TEXT("Refused as non-Blueprint default data"), Error.Contains(TEXT("not a Blueprint class")));
				TestFalse(TEXT("Component unchanged"), static_cast<bool>(Component->bHiddenInGame));
			}
		});

		It(TEXT("allows a Blueprint CDO directly and through the Blueprint"), [this]()
		{
			UBlueprint* Blueprint = CreateBlueprint(AActor::StaticClass());
			if (TestNotNull(TEXT("Blueprint created"), Blueprint))
			{
				AActor* CDO = CastChecked<AActor>(Blueprint->GeneratedClass->GetDefaultObject());
				TestTrue(TEXT("Set on CDO succeeds"),
					UObjectToolset::SetProperties(CDO, TEXT("{\"InitialLifeSpan\":5.0}")));
				TestEqual(TEXT("CDO updated"), CDO->InitialLifeSpan, 5.f);
				TestTrue(TEXT("Set on Blueprint succeeds"),
					UObjectToolset::SetProperties(Blueprint, TEXT("{\"InitialLifeSpan\":7.0}")));
				TestEqual(TEXT("CDO updated through Blueprint"), CDO->InitialLifeSpan, 7.f);
			}
		});

		It(TEXT("overrides an unchanged value on a tracked object only when asked to"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			Object->ANumber = 42.f;
			FOverridableManager::Get().Enable(Object.Get());

			TestTrue(TEXT("Set succeeds"), UObjectToolset::SetProperties(Object.Get(), TEXT("{\"ANumber\":42}")));
			TestTrue(TEXT("Nothing recorded"), GetANumberOverride(Object.Get()) == EOverriddenPropertyOperation::None);

			TestTrue(TEXT("Set with override succeeds"), UObjectToolset::SetProperties(Object.Get(), TEXT("{\"ANumber\":42}"), true));
			TestEqual(TEXT("Value unchanged"), Object->ANumber, 42.f);
			TestTrue(TEXT("Override recorded"), GetANumberOverride(Object.Get()) == EOverriddenPropertyOperation::Replace);
		});

		It(TEXT("allows a default subobject of a Blueprint CDO"), [this]()
		{
			UBlueprint* Blueprint = CreateBlueprint(AStaticMeshActor::StaticClass());
			if (TestNotNull(TEXT("Blueprint created"), Blueprint))
			{
				UStaticMeshComponent* Component =
					CastChecked<AStaticMeshActor>(Blueprint->GeneratedClass->GetDefaultObject())->GetStaticMeshComponent();
				TestTrue(TEXT("Set succeeds"),
					UObjectToolset::SetProperties(Component, TEXT("{\"bHiddenInGame\":true}")));
				TestTrue(TEXT("Component updated"), static_cast<bool>(Component->bHiddenInGame));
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
			TestTrue(TEXT("Unknown property raises"), Error.Contains(TEXT("could not be reset:\n  - 'DoesNotExist'")));
		});

		It(TEXT("rejects a native CDO"), [this]()
		{
			UObjectToolsetTestContainerObject* CDO = GetMutableDefault<UObjectToolsetTestContainerObject>();
			const FString Error = CaptureError([CDO]()
			{
				UObjectToolset::ResetProperties(CDO, {FName(TEXT("StructProp.Name"))});
			});
			TestTrue(TEXT("Refused as non-Blueprint default data"), Error.Contains(TEXT("not a Blueprint class")));
		});

		It(TEXT("raises for a Blueprint without a generated class"), [this]()
		{
			TStrongObjectPtr<UBlueprint> Blueprint(NewObject<UBlueprint>(GetTransientPackage()));
			const FString Error = CaptureError([&Blueprint]()
			{
				UObjectToolset::ResetProperties(Blueprint.Get(), {FName(TEXT("ANumber"))});
			});
			TestTrue(TEXT("Missing class raises"), Error.Contains(TEXT("no generated class")));
		});

		It(TEXT("resets a Blueprint CDO to its parent Blueprint's value"), [this]()
		{
			UBlueprint* Parent = CreateBlueprint(AActor::StaticClass());
			if (!TestNotNull(TEXT("Parent created"), Parent))
			{
				return;
			}
			CastChecked<AActor>(Parent->GeneratedClass->GetDefaultObject())->InitialLifeSpan = 3.f;
			UBlueprint* Child = CreateBlueprint(Parent->GeneratedClass);
			if (TestNotNull(TEXT("Child created"), Child))
			{
				AActor* ChildCDO = CastChecked<AActor>(Child->GeneratedClass->GetDefaultObject());
				ChildCDO->InitialLifeSpan = 5.f;
				TestTrue(TEXT("Reset succeeds"),
					UObjectToolset::ResetProperties(ChildCDO, {FName(TEXT("InitialLifeSpan"))}));
				TestEqual(TEXT("Inherited value restored"), ChildCDO->InitialLifeSpan, 3.f);

				ChildCDO->InitialLifeSpan = 5.f;
				TestTrue(TEXT("Reset through the asset succeeds"), UObjectToolset::ResetProperties(Child, {FName(TEXT("InitialLifeSpan"))}));
				TestEqual(TEXT("Inherited value restored through the asset"), ChildCDO->InitialLifeSpan, 3.f);
			}
		});

		It(TEXT("resets a Blueprint default subobject to its parent Blueprint's value"), [this]()
		{
			UBlueprint* Parent = CreateBlueprint(AStaticMeshActor::StaticClass());
			if (!TestNotNull(TEXT("Parent created"), Parent))
			{
				return;
			}
			CastChecked<AStaticMeshActor>(Parent->GeneratedClass->GetDefaultObject())
				->GetStaticMeshComponent()->bHiddenInGame = true;
			UBlueprint* Child = CreateBlueprint(Parent->GeneratedClass);
			if (TestNotNull(TEXT("Child created"), Child))
			{
				UStaticMeshComponent* Component =
					CastChecked<AStaticMeshActor>(Child->GeneratedClass->GetDefaultObject())->GetStaticMeshComponent();
				Component->bHiddenInGame = false;
				TestTrue(TEXT("Reset succeeds"),
					UObjectToolset::ResetProperties(Component, {FName(TEXT("bHiddenInGame"))}));
				TestTrue(TEXT("Inherited value restored"), static_cast<bool>(Component->bHiddenInGame));
			}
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

		It(TEXT("clears the override an object that tracks them recorded on the property"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			FOverridableManager::Get().Enable(Object.Get());
			TestTrue(TEXT("Set succeeds"), UObjectToolset::SetProperties(Object.Get(), TEXT("{\"ANumber\":10}")));
			TestTrue(TEXT("Set records an override"), GetANumberOverride(Object.Get()) == EOverriddenPropertyOperation::Replace);

			TestTrue(TEXT("Reset succeeds"), UObjectToolset::ResetProperties(Object.Get(), {FName(TEXT("ANumber"))}));
			TestEqual(TEXT("Number reset"), Object->ANumber, 0.f);
			TestTrue(TEXT("Override cleared"), GetANumberOverride(Object.Get()) == EOverriddenPropertyOperation::None);
		});
	});

	Describe(TEXT("AddElements"), [this]()
	{
		It(TEXT("appends with one ArrayAdd per element, its value in place when the owner is notified, and returns the indices"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1, 2 };
			const TArray<int32> Indices = UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[3, 4]"));
			TestEqual(TEXT("Indices"), Indices, TArray<int32>{ 2, 3 });
			TestEqual(TEXT("Array"), Object->IntArray, TArray<int32>{ 1, 2, 3, 4 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 2"), TEXT("ArrayAdd 3") });
		});

		It(TEXT("inserts at the given index, in the middle, at the start and at the end"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1, 4 };
			const TArray<int32> Indices = UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[2, 3]"), 1);
			TestEqual(TEXT("Indices"), Indices, TArray<int32>{ 1, 2 });
			TestEqual(TEXT("Array"), Object->IntArray, TArray<int32>{ 1, 2, 3, 4 });
			TestEqual(TEXT("Index at the start"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[0]"), 0), TArray<int32>{ 0 });
			TestEqual(TEXT("Array after the start"), Object->IntArray, TArray<int32>{ 0, 1, 2, 3, 4 });
			TestEqual(TEXT("Index at the end"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[5]"), 5), TArray<int32>{ 5 });
			TestEqual(TEXT("Array after the end"), Object->IntArray, TArray<int32>{ 0, 1, 2, 3, 4, 5 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 1"), TEXT("ArrayAdd 2"), TEXT("ArrayAdd 0"), TEXT("ArrayAdd 5") });
		});

		It(TEXT("adds to an array inside an element of another array"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->OuterArray.AddDefaulted();
			const TArray<int32> Indices = UObjectToolset::AddElements(Object.Get(), TEXT("OuterArray[0].InnerItems"), TEXT("[7]"));
			TestEqual(TEXT("Indices"), Indices, TArray<int32>{ 0 });
			TestEqual(TEXT("Inner array"), Object->OuterArray[0].InnerItems, TArray<int32>{ 7 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 0") });
		});

		It(TEXT("adds and removes every element of an array inside an element of an array its owner moves when notified"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->OuterArray.AddDefaulted();
			Object->bMovesOuterArrayWhenNotified = true;
			const TArray<int32> Indices = UObjectToolset::AddElements(Object.Get(), TEXT("OuterArray[0].InnerItems"), TEXT("[7, 8, 9]"));
			TestEqual(TEXT("Indices"), Indices, TArray<int32>{ 0, 1, 2 });
			TestTrue(TEXT("Every element added"), Object->OuterArray.Num() == 1 && Object->OuterArray[0].InnerItems == TArray<int32>{ 7, 8, 9 });
			TestTrue(TEXT("Removed"), UObjectToolset::RemoveElements(Object.Get(), TEXT("OuterArray[0].InnerItems"), TEXT("[0, 2]")));
			TestTrue(TEXT("Other element kept"), Object->OuterArray.Num() == 1 && Object->OuterArray[0].InnerItems == TArray<int32>{ 8 });
		});

		It(TEXT("stops and reports an array whose owner removed the element that holds it when notified"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->OuterArray.AddDefaulted();
			Object->bEmptiesOuterArrayWhenNotified = true;
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("OuterArray[0].InnerItems"), TEXT("[7, 8]")).Num(), 0);
			});
			TestTrue(TEXT("Reports the removal"), Error.Contains(TEXT("was removed by its owner")));
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 0") });
		});

		It(TEXT("refuses a fixed size array, an index past the end and a value of another type, changing nothing"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1 };
			Object->FixedSizeArray = { 1 };
			const FString FixedSizeError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for the fixed size array"), UObjectToolset::AddElements(Object.Get(), TEXT("FixedSizeArray"), TEXT("[2]")).Num(), 0);
			});
			TestTrue(TEXT("Names EditFixedSize"), FixedSizeError.Contains(TEXT("EditFixedSize")));
			TestEqual(TEXT("Fixed size array unchanged"), Object->FixedSizeArray, TArray<int32>{ 1 });

			const FString RangeError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index past the end"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[2]"), 5).Num(), 0);
			});
			TestTrue(TEXT("Names the range"), RangeError.Contains(TEXT("has 1 elements")));

			const FString TypeError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for a mixed list"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[2, \"three\"]")).Num(), 0);
			});
			TestTrue(TEXT("Names the values"), TypeError.Contains(TEXT("does not accept the values")));
			TestEqual(TEXT("Array unchanged"), Object->IntArray, TArray<int32>{ 1 });
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("refuses a negative index other than -1"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[2]"), -2).Num(), 0);
			});
			TestTrue(TEXT("Names the index"), Error.Contains(TEXT("not at -2")));
			TestEqual(TEXT("Array unchanged"), Object->IntArray, TArray<int32>{ 1 });
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("adds no more element once its owner changed the array size when notified of an addition"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1, 2 };
			Object->bEmptiesIntArrayWhenNotified = true;
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[3, 4]")).Num(), 0);
			});
			TestTrue(TEXT("Reports where the edit stopped"), Error.Contains(TEXT("was changed in size by its owner while its elements were being edited")));
			TestEqual(TEXT("Array"), Object->IntArray.Num(), 0);
			TestEqual(TEXT("No notification for the second element"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 2") });
		});

		It(TEXT("adds no element once its owner changed the array size when notified before the change"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1, 2 };
			Object->bEmptiesIntArrayBeforeChange = true;
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[3]")).Num(), 0);
			});
			TestTrue(TEXT("Reports where the edit stopped"), Error.Contains(TEXT("was changed in size by its owner while its elements were being edited")));
			TestEqual(TEXT("Array"), Object->IntArray.Num(), 0);
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 2") });
		});

		It(TEXT("succeeds when the owner changes the array once notified of the last addition"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1, 2 };
			Object->bEmptiesIntArrayWhenNotified = true;
			TestEqual(TEXT("Indices"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[3]")), TArray<int32>{ 2 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 2") });
		});

		It(TEXT("leaves in place the value an owner gives a new element when notified of its ArrayAdd"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1 };
			Object->bFillsAddedIntArrayElementWhenNotified = true;
			TestEqual(TEXT("Indices"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[2, 3]")), TArray<int32>{ 1, 2 });
			TestEqual(TEXT("Array"), Object->IntArray, TArray<int32>{ 1, 100, 100 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 1"), TEXT("ArrayAdd 2") });
		});

		It(TEXT("refuses a read only array"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("ReadOnlyArray"), TEXT("[1]")).Num(), 0);
			});
			TestFalse(TEXT("Reports why"), Error.IsEmpty());
			TestEqual(TEXT("Array unchanged"), Object->ReadOnlyArray.Num(), 0);
		});

		It(TEXT("refuses a null element for an array, adding none of the values"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray"), TEXT("[null, 2]")).Num(), 0);
			});
			TestTrue(TEXT("Names the null element"), Error.Contains(TEXT("is an array, which takes no null element")));
			TestEqual(TEXT("Array unchanged"), Object->IntArray.Num(), 1);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("adds to a set the values it does not hold yet, one ArrayAdd each, and returns -1 for a value it held"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntSet = { 1, 2 };
			const TArray<int32> Indices = UObjectToolset::AddElements(Object.Get(), TEXT("IntSet"), TEXT("[3, 1, 4]"));
			TestEqual(TEXT("Indices"), Indices, TArray<int32>{ 2, -1, 3 });
			TestEqual(TEXT("Number of elements"), Object->IntSet.Num(), 4);
			TestTrue(TEXT("Holds the new values"), Object->IntSet.Contains(3) && Object->IntSet.Contains(4));
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 2"), TEXT("ArrayAdd 3") });
		});

		It(TEXT("adds once a value given twice to a set, and returns -1 for the second"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntSet = { 1 };
			const TArray<int32> Indices = UObjectToolset::AddElements(Object.Get(), TEXT("IntSet"), TEXT("[5, 5]"));
			TestEqual(TEXT("Indices"), Indices, TArray<int32>{ 1, -1 });
			TestEqual(TEXT("Number of elements"), Object->IntSet.Num(), 2);
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 1") });
		});

		It(TEXT("refuses an index for a set"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntSet"), TEXT("[1]"), 0).Num(), 0);
			});
			TestTrue(TEXT("Names the index to use"), Error.Contains(TEXT("is a set, which has no order")));
			TestEqual(TEXT("Set unchanged"), Object->IntSet.Num(), 0);
		});

		It(TEXT("refuses a null element for a set, adding none of the values"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntSet = { 1 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntSet"), TEXT("[null, 2]")).Num(), 0);
			});
			TestTrue(TEXT("Names the null element"), Error.Contains(TEXT("takes no null element")));
			TestEqual(TEXT("Set unchanged"), Object->IntSet.Num(), 1);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("refuses a map value that is not a whole number for an integer map, adding none of the entries"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntMap.Add(TEXT("A"), 1);
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntMap"), TEXT("{\"B\": 2, \"C\": 1.5}")).Num(), 0);
			});
			TestTrue(TEXT("Names the entry"), Error.Contains(TEXT("values[C]")) && Error.Contains(TEXT("expects an integer")));
			TestEqual(TEXT("Number of entries"), Object->IntMap.Num(), 1);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("refuses a null value for a map, adding none of the entries"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntMap.Add(TEXT("A"), 1);
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntMap"), TEXT("{\"B\": 2, \"C\": null}")).Num(), 0);
			});
			TestTrue(TEXT("Names the key"), Error.Contains(TEXT("takes no null value")) && Error.Contains(TEXT("\"C\"")));
			TestEqual(TEXT("Number of entries"), Object->IntMap.Num(), 1);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("adds the entries of a JSON object to a map, one ArrayAdd each, and returns the index of every entry"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntMap.Add(TEXT("A"), 1);
			const TArray<int32> Indices = UObjectToolset::AddElements(Object.Get(), TEXT("IntMap"), TEXT("{\"B\": 2, \"C\": 3}"));
			TestEqual(TEXT("Number of indices"), Indices.Num(), 2);
			TestTrue(TEXT("Indices follow the entry held"), Indices.Contains(1) && Indices.Contains(2));
			TestEqual(TEXT("Number of entries"), Object->IntMap.Num(), 3);
			TestEqual(TEXT("Entry held kept"), Object->IntMap.FindRef(TEXT("A")), 1);
			TestEqual(TEXT("First entry added"), Object->IntMap.FindRef(TEXT("B")), 2);
			TestEqual(TEXT("Second entry added"), Object->IntMap.FindRef(TEXT("C")), 3);
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayAdd 1"), TEXT("ArrayAdd 2") });
		});

		It(TEXT("refuses a key the map already holds, an index and a JSON array for a map, changing nothing"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntMap.Add(TEXT("A"), 1);
			const FString KeyError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for a key held"), UObjectToolset::AddElements(Object.Get(), TEXT("IntMap"), TEXT("{\"B\": 2, \"A\": 5}")).Num(), 0);
			});
			TestTrue(TEXT("Names the key and the tool that sets its entry"), KeyError.Contains(TEXT("already holds the key \"A\"")) && KeyError.Contains(TEXT("SetElements")));

			Object->IntMap.Add(TEXT("C"), 3);
			const FString KeysError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for keys held"), UObjectToolset::AddElements(Object.Get(), TEXT("IntMap"), TEXT("{\"A\": 5, \"B\": 2, \"C\": 6}")).Num(), 0);
			});
			TestTrue(TEXT("Names every key held"), KeysError.Contains(TEXT("already holds the keys \"A\", \"C\"")));
			Object->IntMap.Remove(TEXT("C"));

			const FString IndexError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for an index"), UObjectToolset::AddElements(Object.Get(), TEXT("IntMap"), TEXT("{\"B\": 2}"), 0).Num(), 0);
			});
			TestTrue(TEXT("Names the index to use"), IndexError.Contains(TEXT("is a map, which has no order")));

			const FString ShapeError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for a JSON array"), UObjectToolset::AddElements(Object.Get(), TEXT("IntMap"), TEXT("[2]")).Num(), 0);
			});
			TestTrue(TEXT("Names the JSON object"), ShapeError.Contains(TEXT("as a JSON object")));

			TestEqual(TEXT("Number of entries"), Object->IntMap.Num(), 1);
			TestEqual(TEXT("Entry held kept"), Object->IntMap.FindRef(TEXT("A")), 1);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("refuses a property that is not an array, a set or a map"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestObject> Object(NewObject<UObjectToolsetTestObject>());
			const FString Error = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index"), UObjectToolset::AddElements(Object.Get(), TEXT("ANumber"), TEXT("[1]")).Num(), 0);
			});
			TestTrue(TEXT("Names SetProperties"), Error.Contains(TEXT("is not an array, a set or a map, set its value with SetProperties")));
		});

		It(TEXT("names the array for a path to one of its elements, and the close names for a property the object does not have"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 1 };
			const FString ElementError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for an element path"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArray[0]"), TEXT("[5]")).Num(), 0);
			});
			TestTrue(TEXT("Names the array"), ElementError.Contains(TEXT("names one element. Pass 'IntArray' as the property")));

			const FString NameError = CaptureError([this, &Object]()
			{
				TestEqual(TEXT("No index for an unknown name"), UObjectToolset::AddElements(Object.Get(), TEXT("IntArrayy"), TEXT("[5]")).Num(), 0);
			});
			TestTrue(TEXT("Names the close matches"), NameError.Contains(TEXT("): no property named 'IntArrayy'")) && NameError.Contains(TEXT("closest matches")));
			TestEqual(TEXT("Array unchanged"), Object->IntArray, TArray<int32>{ 1 });
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});
	});

	Describe(TEXT("RemoveElements"), [this]()
	{
		It(TEXT("removes the indices as they are before the call, from the highest down"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11, 12, 13 };
			TestTrue(TEXT("Removed"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntArray"), TEXT("[1, 3]")));
			TestEqual(TEXT("Array"), Object->IntArray, TArray<int32>{ 10, 12 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayRemove 3"), TEXT("ArrayRemove 1") });
		});

		It(TEXT("removes nothing when one index is out of range"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntArray"), TEXT("[0, 5]")));
			});
			TestTrue(TEXT("Names the index and that an array is removed from by index"), Error.Contains(TEXT("has 2 elements, so it has no element at index 5")) && Error.Contains(TEXT("never by value")));
			TestEqual(TEXT("Array unchanged"), Object->IntArray, TArray<int32>{ 10, 11 });
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("reports an array its owner changed when notified of a removal"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11, 12 };
			Object->bEmptiesIntArrayWhenNotified = true;
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Reports failure"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntArray"), TEXT("[0, 2]")));
			});
			TestTrue(TEXT("Reports the elements left in place"), Error.Contains(TEXT("was changed in size by its owner while its elements were being edited")));
			TestEqual(TEXT("No notification for the element left in place"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayRemove 2") });
		});

		It(TEXT("removes no element once its owner shifted the indices when notified before the change"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11, 12, 13 };
			Object->bRemovesFirstIntArrayElementBeforeChange = true;
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Reports failure"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntArray"), TEXT("[2]")));
			});
			TestTrue(TEXT("Reports the change of size"), Error.Contains(TEXT("was changed in size by its owner while its elements were being edited")));
			TestEqual(TEXT("Only the owner removed an element"), Object->IntArray, TArray<int32>{ 11, 12, 13 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayRemove 2") });
		});

		It(TEXT("succeeds when the owner changes the array once notified of the last removal"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11, 12 };
			Object->bEmptiesIntArrayWhenNotified = true;
			TestTrue(TEXT("Removed"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntArray"), TEXT("[2]")));
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayRemove 2") });
		});

		It(TEXT("refuses an index given as a boolean or as a string"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11 };
			for (const TCHAR* Elements : { TEXT("[true]"), TEXT("[\"1\"]") })
			{
				const FString Error = CaptureError([this, &Object, Elements]()
				{
					TestFalse(TEXT("Refused"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntArray"), Elements));
				});
				TestTrue(TEXT("Names the indices"), Error.Contains(TEXT("whole numbers")));
			}
			TestEqual(TEXT("Array unchanged"), Object->IntArray, TArray<int32>{ 10, 11 });
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("refuses a fixed size array"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->FixedSizeArray = { 1, 2 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::RemoveElements(Object.Get(), TEXT("FixedSizeArray"), TEXT("[0]")));
			});
			TestTrue(TEXT("Names EditFixedSize"), Error.Contains(TEXT("EditFixedSize")));
			TestEqual(TEXT("Array unchanged"), Object->FixedSizeArray, TArray<int32>{ 1, 2 });
		});

		It(TEXT("removes from a set by value, one ArrayRemove each with the index the element has then"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntSet = { 10, 11, 12 };
			// 12 is last and follows 11, so it is at index 1 by its turn whether the set skips the hole or moves its last element into it.
			TestTrue(TEXT("Removed"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntSet"), TEXT("[11, 12]")));
			TestEqual(TEXT("Number of elements"), Object->IntSet.Num(), 1);
			TestTrue(TEXT("Keeps the other value"), Object->IntSet.Contains(10));
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayRemove 1"), TEXT("ArrayRemove 1") });
		});

		It(TEXT("removes nothing from a set that does not hold one of the values"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntSet = { 10, 11 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntSet"), TEXT("[10, 98, 99]")));
			});
			TestTrue(TEXT("Names every missing value"), Error.Contains(TEXT("holds no element equal to 98, 99")));
			TestEqual(TEXT("Set unchanged"), Object->IntSet.Num(), 2);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("removes from a map by key, one ArrayRemove each with the index the entry has then"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntMap.Add(TEXT("A"), 1);
			Object->IntMap.Add(TEXT("B"), 2);
			Object->IntMap.Add(TEXT("C"), 3);
			// C is last and follows B, so it is at index 1 by its turn whether the map skips the hole or moves its last entry into it.
			TestTrue(TEXT("Removed"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntMap"), TEXT("[\"B\", \"C\"]")));
			TestEqual(TEXT("Number of entries"), Object->IntMap.Num(), 1);
			TestEqual(TEXT("Keeps the other entry"), Object->IntMap.FindRef(TEXT("A")), 1);
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ArrayRemove 1"), TEXT("ArrayRemove 1") });
		});

		It(TEXT("removes nothing from a map that has no entry with one of the keys"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntMap.Add(TEXT("A"), 1);
			Object->IntMap.Add(TEXT("B"), 2);
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::RemoveElements(Object.Get(), TEXT("IntMap"), TEXT("[\"A\", \"Y\", \"Z\"]")));
			});
			TestTrue(TEXT("Names every missing key and the keys held"), Error.Contains(TEXT("has no entry with the keys 'Y', 'Z'. Its keys are: ")));
			TestEqual(TEXT("Map unchanged"), Object->IntMap.Num(), 2);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});
	});

	Describe(TEXT("SetElements"), [this]()
	{
		It(TEXT("sets the elements of an array named by index, one ValueSet each with its index"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11, 12 };
			TestTrue(TEXT("Set"), UObjectToolset::SetElements(Object.Get(), TEXT("IntArray"), TEXT("{\"0\": 20, \"2\": 22}")));
			TestEqual(TEXT("Array"), Object->IntArray, TArray<int32>{ 20, 11, 22 });
			TestEqual(TEXT("Changes"), Object->RecordedChanges, TArray<FString>{ TEXT("ValueSet 0"), TEXT("ValueSet 2") });
		});

		It(TEXT("sets nothing when one index is out of range"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::SetElements(Object.Get(), TEXT("IntArray"), TEXT("{\"0\": 20, \"5\": 25}")));
			});
			TestTrue(TEXT("Names the index and the tool that adds an element"), Error.Contains(TEXT("has 2 elements, so it has no element at index 5. Add one with AddElements")));
			TestEqual(TEXT("Array unchanged"), Object->IntArray, TArray<int32>{ 10, 11 });
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("sets nothing when two keys name the same element"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::SetElements(Object.Get(), TEXT("IntArray"), TEXT("{\"0\": 20, \"00\": 21}")));
			});
			TestTrue(TEXT("Names the second key"), Error.Contains(TEXT("two values for the same element, the second under the key \"00\"")));
			TestEqual(TEXT("Array unchanged"), Object->IntArray, TArray<int32>{ 10, 11 });
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("sets an element of a fixed size array"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->FixedSizeArray = { 1, 2 };
			TestTrue(TEXT("Set"), UObjectToolset::SetElements(Object.Get(), TEXT("FixedSizeArray"), TEXT("{\"1\": 5}")));
			TestEqual(TEXT("Array"), Object->FixedSizeArray, TArray<int32>{ 1, 5 });
		});

		It(TEXT("sets a map value by key, and nothing when the map has no entry with one of the keys"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntMap.Add(TEXT("A"), 1);
			Object->IntMap.Add(TEXT("B"), 2);
			TestTrue(TEXT("Set"), UObjectToolset::SetElements(Object.Get(), TEXT("IntMap"), TEXT("{\"B\": 5}")));
			TestEqual(TEXT("Entry written"), Object->IntMap.FindRef(TEXT("B")), 5);
			TestEqual(TEXT("Other entry kept"), Object->IntMap.FindRef(TEXT("A")), 1);

			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::SetElements(Object.Get(), TEXT("IntMap"), TEXT("{\"A\": 7, \"Z\": 8}")));
			});
			TestTrue(TEXT("Names the missing key and the tool that adds an entry"), Error.Contains(TEXT("has no entry with the key 'Z'")) && Error.Contains(TEXT("Add the entry with AddElements")));
			TestEqual(TEXT("Held entry not written"), Object->IntMap.FindRef(TEXT("A")), 1);
		});

		It(TEXT("refuses a set, naming RemoveElements and AddElements"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntSet = { 10, 11 };
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Refused"), UObjectToolset::SetElements(Object.Get(), TEXT("IntSet"), TEXT("{\"0\": 20}")));
			});
			TestTrue(TEXT("Names the tools"), Error.Contains(TEXT("RemoveElements")) && Error.Contains(TEXT("AddElements")));
			TestEqual(TEXT("Set unchanged"), Object->IntSet.Num(), 2);
			TestEqual(TEXT("No changes"), Object->RecordedChanges.Num(), 0);
		});

		It(TEXT("reports an element its owner removed when notified of an earlier one"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> Object(NewObject<UObjectToolsetTestElementsObject>());
			Object->IntArray = { 10, 11 };
			Object->bEmptiesIntArrayWhenNotified = true;
			const FString Error = CaptureError([this, &Object]()
			{
				TestFalse(TEXT("Reports failure"), UObjectToolset::SetElements(Object.Get(), TEXT("IntArray"), TEXT("{\"0\": 20, \"1\": 21}")));
			});
			TestTrue(TEXT("Names the element"), Error.Contains(TEXT("IntArray[1]")));
			TestEqual(TEXT("One change"), Object->RecordedChanges.Num(), 1);
		});

		It(TEXT("writes an element as SetProperties writes a key with a subscript"), [this]()
		{
			TStrongObjectPtr<UObjectToolsetTestElementsObject> ViaElements(NewObject<UObjectToolsetTestElementsObject>());
			TStrongObjectPtr<UObjectToolsetTestElementsObject> ViaSubscript(NewObject<UObjectToolsetTestElementsObject>());
			ViaElements->IntArray = { 10, 11 };
			ViaSubscript->IntArray = { 10, 11 };
			TestTrue(TEXT("SetElements"), UObjectToolset::SetElements(ViaElements.Get(), TEXT("IntArray"), TEXT("{\"1\": 21}")));
			TestTrue(TEXT("SetProperties"), UObjectToolset::SetProperties(ViaSubscript.Get(), TEXT("{\"IntArray[1]\": 21}")));
			TestEqual(TEXT("Same array"), ViaElements->IntArray, ViaSubscript->IntArray);
			TestEqual(TEXT("Same changes"), ViaElements->RecordedChanges, ViaSubscript->RecordedChanges);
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
