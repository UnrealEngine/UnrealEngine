// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetRegistry/AssetRegistryModule.h"
#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#include "EditorAssetLibrary.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "JsonObjectConverter.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PropertyPermissionList.h"

#include "Animation/AnimNode_Root.h"
#include "Animation/MeshDeformerCollection.h"
#include "Engine/Blueprint.h"
#include "Engine/DataAsset.h"
#include "Factories/DataAssetFactory.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Tests/EnumConverterTest.h"
#include "Tests/FunctionLibraryToolsetTest.h"
#include "Tests/ToolsetJsonTest.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "ToolsetRegistry/ToolsetRegistrySettings.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Supplies a real UClass the destroyed-object tests can mark garbage; a native one cannot be, because
	// MarkAsGarbage asserts the object is not rooted. The name must be unique per call: a fixed one trips
	// CreateBlueprint's collision check on a second spec run in the same editor, since the Blueprint it
	// creates is RF_Standalone and the editor never collects those.
	UBlueprint* CreateTransientTestBlueprint(const TCHAR* NamePrefix)
	{
		const FName UniqueName =
			MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), NamePrefix);
		return FKismetEditorUtilities::CreateBlueprint(
			UObject::StaticClass(), GetTransientPackage(), UniqueName, BPTYPE_Normal);
	}
}

BEGIN_DEFINE_SPEC(FToolsetLibrarySpec, "AIAssistant.ToolsetRegistry.ToolsetLibrarySpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolsetLibrarySpec)

void FToolsetLibrarySpec::Define()
{
	using namespace UE::ToolsetRegistry;
	using namespace UE::ToolsetRegistry::Internal;

	Describe(TEXT("ListStructProperties"), [this]()
	{
		It(TEXT("generates schema from properties."), [this]()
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

		It(TEXT("omits properties filtered by the property editor permission list"), [this]()
		{
			UClass* Class = UToolsetJsonTestObject::StaticClass();

			// This test mutates the process-global permission list; restore it no matter how the test
			// exits so a leaked enabled+near-empty allow-list can't cascade into every later spec. The
			// enable state is saved as the predicate, not a bool: SetEnabled(bool) replaces the predicate
			// with a constant, so a bool round-trip would silently drop a dynamic one.
			FPropertyEditorPermissionList& List = FPropertyEditorPermissionList::Get();
			const FDelegateEnablePathFilter SavedEnable = List.DelegateEnablePathFilter();
			const FName TestOwner = TEXT("ToolsetLibraryListTest");
			ON_SCOPE_EXIT
			{
				List.UnregisterOwner(TestOwner);
				List.SetEnabled(SavedEnable, false);
				List.ClearCache();
			};

			// Baseline with the list explicitly disabled (don't rely on ambient state): visibleProperty listed.
			List.SetEnabled(false, false);
			List.ClearCache();
			const FString Baseline = UToolsetLibrary::ListStructProperties(Class);
			TestTrue(TEXT("baseline lists visibleProperty"), Baseline.Contains(TEXT("visibleProperty")));

			// Allow-list one real, readable property so the filtering is provably selective: asserting only
			// that visibleProperty vanished would also pass if the schema came back empty for another reason.
			List.AddToAllowList(Class, FName(TEXT("ReadOnlyProperty")), TestOwner);
			List.SetEnabled(true, false);
			List.ClearCache();

			const FString Filtered = UToolsetLibrary::ListStructProperties(Class);
			TestTrue(TEXT("allow-listed readOnlyProperty survives the permission list"),
				Filtered.Contains(TEXT("readOnlyProperty")));
			TestFalse(TEXT("visibleProperty omitted under permission list"),
				Filtered.Contains(TEXT("visibleProperty")));

			// A full-property request is not subject to the permission list.
			const FString FullView = UToolsetLibrary::ListStructProperties(Class, /*bUserVisiblePropertiesOnly=*/false);
			TestTrue(TEXT("visibleProperty present in full-property view despite permission list"),
				FullView.Contains(TEXT("visibleProperty")));
		});

		It(TEXT("raises error with destroyed struct."), [this]()
		{
			UUserDefinedStruct* Struct = NewObject<UUserDefinedStruct>(GetTransientPackage());
			const FString StructPath = Struct->GetPathName();
			Struct->MarkAsGarbage();
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[this, Struct]()
				{
					TestTrue(TEXT("No properties"),
						UToolsetLibrary::ListStructProperties(Struct).IsEmpty());
				});
			const FString Exception = ExceptionHandler.GetException();
			TestTrue(TEXT("Reports the struct as destroyed"), Exception.Contains(TEXT("has been destroyed")));
			TestTrue(TEXT("Names the struct"), Exception.Contains(StructPath));
		});
	});

	Describe(TEXT("StructToJsonSchema skip set"), [this]()
	{
		It(TEXT("omits skipped authored names from the schema properties"), [this]()
		{
			UClass* Class = UToolsetJsonTestObject::StaticClass();

			// Baseline: visibleProperty is present.
			TSharedPtr<FJsonObject> Full = ToolsetJson::StructToJsonSchema(Class, true);
			const TSharedPtr<FJsonObject>* FullProps = nullptr;
			TestTrue(TEXT("baseline has properties"), Full.IsValid() && Full->TryGetObjectField(TEXT("properties"), FullProps));
			TestTrue(TEXT("visibleProperty present by default"), FullProps && (*FullProps)->HasField(TEXT("visibleProperty")));

			// With VisibleProperty in the skip set: its key is omitted.
			TSharedPtr<FJsonObject> Skipped = ToolsetJson::StructToJsonSchema(
				Class, true, TSet<FString>{ TEXT("VisibleProperty") });
			const TSharedPtr<FJsonObject>* SkipProps = nullptr;
			// Bail rather than TestFalse(SkipProps && ...): that form also passes when there is no
			// properties object at all, turning a missing schema into a green result.
			if (!TestTrue(TEXT("skipped has properties"),
				Skipped.IsValid() && Skipped->TryGetObjectField(TEXT("properties"), SkipProps) && SkipProps && (*SkipProps)))
			{
				return;
			}
			check(SkipProps && *SkipProps);
			TestFalse(TEXT("visibleProperty omitted when skipped"), (*SkipProps)->HasField(TEXT("visibleProperty")));
		});
	});

	Describe(TEXT("JsonImportDiagnostics"), [this]()
	{
		It(TEXT("collects no diagnostics for a fully-valid import, and import still succeeds."), [this]()
		{
			FToolsetLibraryTestStruct Dest;
			TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
			Obj->SetStringField(TEXT("name"), TEXT("ok"));
			Obj->SetArrayField(TEXT("items"), TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueNumber>(1) });

			TArray<FJsonImportDiagnostic> Diagnostics;
			const bool bOk = FJsonObjectConverter::JsonObjectToUStruct(
				Obj.ToSharedRef(), FToolsetLibraryTestStruct::StaticStruct(), &Dest,
				0, 0, false, nullptr, nullptr, &Diagnostics);

			TestTrue(TEXT("import ok"), bOk);
			TestEqual(TEXT("no diagnostics for valid input"), Diagnostics.Num(), 0);
			TestEqual(TEXT("name applied"), Dest.Name, FString(TEXT("ok")));
		});

		It(TEXT("emits an UnmatchedKey diagnostic for a JSON key with no FProperty."), [this]()
		{
			FToolsetLibraryTestStruct Dest;
			TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
			Obj->SetStringField(TEXT("name"), TEXT("ok"));
			Obj->SetStringField(TEXT("bogus"), TEXT("x"));

			TArray<FJsonImportDiagnostic> Diags;
			FJsonObjectConverter::JsonObjectToUStruct(
				Obj.ToSharedRef(), FToolsetLibraryTestStruct::StaticStruct(), &Dest,
				0, 0, false, nullptr, nullptr, &Diags);

			int32 Unmatched = 0;
			FString FoundKey;
			for (const FJsonImportDiagnostic& Diagnostic : Diags)
			{
				if (Diagnostic.Kind == EJsonImportDiagnosticKind::UnmatchedKey)
				{
					++Unmatched;
					FoundKey = Diagnostic.JsonKey;
				}
			}
			TestEqual(TEXT("one unmatched key"), Unmatched, 1);
			TestEqual(TEXT("the bogus key"), FoundKey, FString(TEXT("bogus")));
			TestEqual(TEXT("name still applied"), Dest.Name, FString(TEXT("ok")));
		});

		It(TEXT("does not flag reserved underscore keys as unmatched."), [this]()
		{
			FToolsetLibraryTestStruct Dest;
			TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
			Obj->SetStringField(TEXT("name"), TEXT("ok"));
			Obj->SetStringField(TEXT("_structType"), TEXT("/Script/Whatever"));

			TArray<FJsonImportDiagnostic> Diags;
			FJsonObjectConverter::JsonObjectToUStruct(
				Obj.ToSharedRef(), FToolsetLibraryTestStruct::StaticStruct(), &Dest,
				0, 0, false, nullptr, nullptr, &Diags);

			TestEqual(TEXT("reserved key ignored"), Diags.Num(), 0);
		});

		auto CountTypeMismatch = [](const TArray<FJsonImportDiagnostic>& Diags)
		{
			int32 Count = 0;
			for (const FJsonImportDiagnostic& Diagnostic : Diags)
			{
				if (Diagnostic.Kind == EJsonImportDiagnosticKind::TypeMismatch)
				{
					++Count;
				}
			}
			return Count;
		};

		It(TEXT("emits TypeMismatch when a bool property is given an object."), [this, CountTypeMismatch]()
		{
			FToolsetBScalarStruct Dest;
			TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
			Obj->SetObjectField(TEXT("boolProp"), MakeShared<FJsonObject>());
			TArray<FJsonImportDiagnostic> Diags;
			// AsBool() on the mismatched value logs a LogJson Error; this engine-level call has no
			// LogJson verbosity override (unlike the toolset path), so mark it expected.
			AddExpectedErrorPlain(TEXT("used as a 'Boolean'"), EAutomationExpectedErrorFlags::Contains, 1);
			FJsonObjectConverter::JsonObjectToUStruct(Obj.ToSharedRef(),
				FToolsetBScalarStruct::StaticStruct(), &Dest, 0, 0, false, nullptr, nullptr, &Diags);
			TestEqual(TEXT("one type mismatch"), CountTypeMismatch(Diags), 1);
		});

		It(TEXT("does NOT flag accepted coercions (numeric-from-string, number-to-string)."),
			[this, CountTypeMismatch]()
		{
			FToolsetBScalarStruct Dest;
			TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
			Obj->SetStringField(TEXT("intProp"), TEXT("42"));      // string->int is intentional
			Obj->SetNumberField(TEXT("strProp"), 7);               // number->string stringifies
			TArray<FJsonImportDiagnostic> Diags;
			FJsonObjectConverter::JsonObjectToUStruct(Obj.ToSharedRef(),
				FToolsetBScalarStruct::StaticStruct(), &Dest, 0, 0, false, nullptr, nullptr, &Diags);
			TestEqual(TEXT("no false positives"), CountTypeMismatch(Diags), 0);
			TestEqual(TEXT("string parsed to int"), Dest.IntProp, 42);
		});
	});

	Describe(TEXT("GetObjectProperties"), [this]()
	{
		It(TEXT("gets values from properties."), [this]()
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

		It(TEXT("raises error with null object."), [this]()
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

		It(TEXT("raises error with destroyed object."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			const FString ObjectPath = TestObject->GetPathName();
			TestObject->MarkAsGarbage();
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[this, TestObject]()
				{
					FString PropertiesJson = UToolsetLibrary::GetObjectProperties(
						TestObject, TArray<FName>({ FName("visibleProperty") }));
					TestTrue(TEXT("No properties"), PropertiesJson.IsEmpty());
				});
			const FString Exception = ExceptionHandler.GetException();
			TestTrue(TEXT("Reports the object as destroyed"), Exception.Contains(TEXT("has been destroyed")));
			TestTrue(TEXT("Names the object"), Exception.Contains(ObjectPath));
		});

		It(TEXT("omits missing properties from result."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TestObject->VisibleProperty = true;
			FString PropertiesJson = UToolsetLibrary::GetObjectProperties(
				TestObject, { FName("visibleProperty"), FName("doesNotExist") });
			TSharedPtr<FJsonObject> JsonObject = JsonStringToJsonObject(PropertiesJson);
			TestTrue("Accessible property is present", JsonObject->HasField(TEXT("visibleProperty")));
			TestFalse("Missing property is absent", JsonObject->HasField(TEXT("doesNotExist")));
		});

		It(TEXT("omits access-protected properties from result."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TestObject->VisibleProperty = true;
			FString PropertiesJson = UToolsetLibrary::GetObjectProperties(
				TestObject, { FName("visibleProperty"), FName("hiddenProperty") });
			TSharedPtr<FJsonObject> JsonObject = JsonStringToJsonObject(PropertiesJson);
			TestTrue("Accessible property is present", JsonObject->HasField(TEXT("visibleProperty")));
			TestFalse("Protected property is absent", JsonObject->HasField(TEXT("hiddenProperty")));
		});
	});

	Describe(TEXT("SetObjectProperties"), [this]()
	{
		// Helper lambda: build a JSON string with one array field.
		auto ArrayJson = [](const FString& FieldName, TArray<int32> Values) -> FString
		{
			TArray<TSharedPtr<FJsonValue>> Items;
			for (int32 V : Values)
			{
				Items.Add(MakeShared<FJsonValueNumber>(V));
			}
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetArrayField(FieldName, Items);
			return UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef());
		};

		// ---------------------------------------------------------------------
		// Basic property setting
		// ---------------------------------------------------------------------

		It(TEXT("sets values on properties."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TestFalse("SetProp", TestObject->VisibleProperty);
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("visibleProperty"), true);
			FString PropertiesJson = JsonToString(JsonObject.ToSharedRef());
			TestTrue("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, PropertiesJson));
			TestTrue("SetProp", TestObject->VisibleProperty);
		});

		It(TEXT("returns false when setting values on non-existent properties."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("doesNotExist"), true);
			FString PropertiesJson = JsonToString(JsonObject.ToSharedRef());
			TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, PropertiesJson));
		});

		It(TEXT("returns false when the object has been destroyed."), [this]()
		{
			// A destroyed object is still reachable through a pointer or an object path until it is
			// collected, and writing to one runs PostEditChange against it.
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			const FString ObjectPath = TestObject->GetPathName();
			TestObject->MarkAsGarbage();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("visibleProperty"), true);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[this, TestObject, JsonObject]()
				{
					TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(
						TestObject, JsonToString(JsonObject.ToSharedRef())));
				});
			TestFalse("Property not modified", TestObject->VisibleProperty);
			const FString Exception = ExceptionHandler.GetException();
			TestTrue(TEXT("Reports the object as destroyed"), Exception.Contains(TEXT("has been destroyed")));
			TestTrue(TEXT("Names the object"), Exception.Contains(ObjectPath));
		});

		It(TEXT("returns false when setting access-protected properties."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("hiddenProperty"), true);
			TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
			TestFalse("Property not modified", TestObject->HiddenProperty);
		});

		It(TEXT("returns false when setting read-only properties."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("readOnlyProperty"), true);
			TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
			TestFalse("Property not modified", TestObject->ReadOnlyProperty);
		});

		It(TEXT("returns false when setting defaults-only properties on instances."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("defaultsOnlyProperty"), true);
			TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
			TestFalse("Property not modified", TestObject->DefaultsOnlyProperty);
		});

		It(TEXT("returns false when property value cannot be deserialized."), [this]()
		{
			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetStringField(TEXT("structProperty"), TEXT("not-a-vector"));
			// ToolsetJson now wraps the FJsonObjectConverter calls in a LogJson verbosity
			// override, so the generic "Unable to import" log no longer fires when a
			// converter fails. The only user-visible signal for this case is now the
			// top-level "could not be set" script error and the false return value -
			// both are asserted below.
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[&]()
				{
					TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(
						TestObject, JsonToString(JsonObject.ToSharedRef())));
				});
			TestEqual("Property not modified", TestObject->StructProperty, FVector::ZeroVector);
			TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
			TestTrue(TEXT("Error mentions the failing property"),
				ExceptionHandler.GetException().Contains(TEXT("structProperty")));
		});

		It(TEXT("returns false when setting instance-only properties on templates."), [this]()
		{
			UToolsetJsonTestObject* TestObject =
				UToolsetJsonTestObject::StaticClass()->GetDefaultObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("instanceOnlyProperty"), true);
			TestFalse("SetProp", UToolsetLibrary::SetObjectProperties(TestObject, JsonToString(JsonObject.ToSharedRef())));
			TestFalse("Property not modified", TestObject->InstanceOnlyProperty);
		});

		// ---------------------------------------------------------------------
		// Nested struct key validation: ImportStructFieldsWithNotify previously
		// `continue`d past unknown JSON keys, causing typos like "shake_class" vs
		// "ShakeClass" to silently succeed. The fix accumulates unmatched keys
		// in FPropertyImportContext::OutUnmatchedKeys and surfaces them through
		// the same InaccessibleProperties error path as top-level mismatches.
		// ---------------------------------------------------------------------

		It(TEXT("returns false and reports nested unknown keys when struct contains a misspelled field."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->StructProp.Name = TEXT("original");

			// "name" matches FToolsetLibraryTestStruct::Name; "doesNotExist" is bogus.
			// At least one matching field is required for ImportStructFieldsWithNotify to
			// descend (otherwise the struct falls through to ValueSet as a custom-format opt-in).
			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetStringField(TEXT("name"), TEXT("updated"));
			Inner->SetStringField(TEXT("doesNotExist"), TEXT("ignored"));

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), Inner);

			AddExpectedErrorPlain(TEXT("structProp.doesNotExist"),
				EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestTrue(TEXT("Raised error mentions nested key"),
				ExceptionHandler.GetException().Contains(TEXT("structProp.doesNotExist")));
			// Matching field still applied — partial-update semantics, with the
			// failure reported via the bool return so callers can react.
			TestEqual(TEXT("Matching field applied"), Obj->StructProp.Name, FString(TEXT("updated")));
		});

		It(TEXT("returns true when struct contains only known fields."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();

			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetStringField(TEXT("name"), TEXT("new name"));

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), Inner);

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			TestEqual(TEXT("Name set"), Obj->StructProp.Name, FString(TEXT("new name")));
		});

		It(TEXT("reports multiple unknown keys within the same nested struct."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();

			// "name" matches; "bogusOne" and "bogusTwo" do not.
			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetStringField(TEXT("name"), TEXT("ok"));
			Inner->SetStringField(TEXT("bogusOne"), TEXT("nope"));
			Inner->SetStringField(TEXT("bogusTwo"), TEXT("nope"));

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), Inner);

			AddExpectedErrorPlain(TEXT("StructProp.bogusOne"),
				EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			// Both misses are on the same struct, so they aggregate into one line that names the
			// struct once and carries one exemplar (which enumerates the valid fields). Asserting the
			// whole line keeps the format visible and proves the single-line aggregation directly.
			TestTrue(FString::Printf(TEXT("aggregated nested miss, got: %s"), *Msg),
				Msg.Contains(TEXT("no such fields on ToolsetLibraryTestStruct:")));
			TestTrue(TEXT("mentions first unknown key"), Msg.Contains(TEXT("StructProp.bogusOne")));
			TestTrue(TEXT("mentions second unknown key"), Msg.Contains(TEXT("StructProp.bogusTwo")));
			TestTrue(TEXT("one exemplar enumerates the valid fields"),
				Msg.Contains(TEXT("Example: {\"name\":\"\",\"items\":[]}")));
			TestEqual(TEXT("Matching field still applied"),
				Obj->StructProp.Name, FString(TEXT("ok")));
		});

		It(TEXT("reports unknown keys with array element index in the dotted path."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->OuterArray.AddDefaulted();
			Obj->OuterArray[0].InnerItems = {1, 2, 3};

			// Same array length so element-recursion path runs (no size change); element [0]
			// is a struct whose JSON contains both a matching key and an unknown key.
			TSharedPtr<FJsonObject> ElemJson = MakeShared<FJsonObject>();
			ElemJson->SetArrayField(TEXT("innerItems"), TArray<TSharedPtr<FJsonValue>>{
				MakeShared<FJsonValueNumber>(1), MakeShared<FJsonValueNumber>(2),
				MakeShared<FJsonValueNumber>(3) });
			ElemJson->SetStringField(TEXT("notARealField"), TEXT("ignored"));

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetArrayField(TEXT("outerArray"),
				TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueObject>(ElemJson) });

			AddExpectedErrorPlain(TEXT("OuterArray[0].notARealField"),
				EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestTrue(TEXT("Dotted path includes container index"),
				ExceptionHandler.GetException().Contains(TEXT("OuterArray[0].notARealField")));
		});

		It(TEXT("imports a valid transform via the converter with no diagnostics (migration guard)."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Loc = MakeShared<FJsonObject>();
			Loc->SetNumberField(TEXT("x"), 1.0);
			Loc->SetNumberField(TEXT("y"), 2.0);
			Loc->SetNumberField(TEXT("z"), 3.0);
			TSharedPtr<FJsonObject> Xform = MakeShared<FJsonObject>();
			Xform->SetObjectField(TEXT("location"), Loc);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("transformProp"), Xform);

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			TestEqual(TEXT("location applied"), Obj->TransformProp.GetTranslation(), FVector(1.0, 2.0, 3.0));
		});

		It(TEXT("reports an unknown key inside a custom-converter shape with an elision sentinel."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Xform = MakeShared<FJsonObject>();
			TSharedPtr<FJsonObject> Loc = MakeShared<FJsonObject>();
			Loc->SetNumberField(TEXT("x"), 1.0);
			Xform->SetObjectField(TEXT("location"), Loc);
			Xform->SetStringField(TEXT("locaton"), TEXT("typo"));   // unknown key in FToolsetTransform
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("transformProp"), Xform);

			AddExpectedErrorPlain(TEXT("TransformProp.(...).locaton"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("sentinel path present, got: %s"), *Msg),
				Msg.Contains(TEXT("TransformProp.(...).locaton")));
			TestTrue(TEXT("uses no-such-field form"), Msg.Contains(TEXT("no such field")));
		});

		It(TEXT("reports an unknown key inside a color converter shape with an elision sentinel."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Color = MakeShared<FJsonObject>();
			Color->SetNumberField(TEXT("r"), 1.0);
			Color->SetNumberField(TEXT("g"), 0.0);
			Color->SetNumberField(TEXT("b"), 0.0);
			Color->SetNumberField(TEXT("a"), 1.0);
			Color->SetNumberField(TEXT("rr"), 1.0);   // unknown key on FLinearColor
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("linearColorProp"), Color);

			AddExpectedErrorPlain(TEXT("LinearColorProp.(...).rr"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("sentinel path present, got: %s"), *Msg),
				Msg.Contains(TEXT("LinearColorProp.(...).rr")));
			TestTrue(TEXT("uses no-such-field form"), Msg.Contains(TEXT("no such field")));
		});

		It(TEXT("imports a valid color via the converter with no diagnostics."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Color = MakeShared<FJsonObject>();
			Color->SetNumberField(TEXT("r"), 1.0);
			Color->SetNumberField(TEXT("g"), 0.0);
			Color->SetNumberField(TEXT("b"), 0.0);
			Color->SetNumberField(TEXT("a"), 1.0);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("linearColorProp"), Color);

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			TestEqual(TEXT("color applied"), Obj->LinearColorProp, FLinearColor(1.0f, 0.0f, 0.0f, 1.0f));
		});

		It(TEXT("reports a non-object color value as a conversion failure."), [this]()
		{
			// Diagnostics don't change behavior: the converter still applies the empty/default color,
			// but a non-object value now emits a TypeMismatch, so the set reports failure.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetStringField(TEXT("linearColorProp"), TEXT("not a color"));

			AddExpectedErrorPlain(TEXT("could not set"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(TEXT("names the property"), Msg.Contains(TEXT("LinearColorProp")));
			TestTrue(TEXT("notes the value may be defaulted"),
				Msg.Contains(TEXT("may have been set to a default")));
		});

		It(TEXT("reports a non-object transform value as a conversion failure."), [this]()
		{
			// Diagnostics don't change behavior: the converter still applies the empty/default transform,
			// but a non-object value now emits a TypeMismatch, so the set reports failure.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetStringField(TEXT("transformProp"), TEXT("not a transform"));

			AddExpectedErrorPlain(TEXT("could not set"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestTrue(TEXT("names the property"),
				ExceptionHandler.GetException().Contains(TEXT("TransformProp")));
		});

		It(TEXT("does not mark engine-emitted (non-converter) paths with the elision sentinel."), [this]()
		{
			// A plain struct property is handled by the engine path, not a custom converter, so its
			// unmatched-key diagnostic must NOT carry the (...) sentinel. This proves the sentinel
			// scopes strictly to converter-sourced paths.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetStringField(TEXT("nothing"), TEXT("x"));
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), Inner);

			AddExpectedErrorPlain(TEXT("StructProp.nothing"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("engine path present, got: %s"), *Msg),
				Msg.Contains(TEXT("StructProp.nothing")));
			TestFalse(TEXT("engine path carries no sentinel"), Msg.Contains(TEXT("(...)")));
		});

		It(TEXT("reports unknown keys inside map value structs."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			FToolsetLibraryInnerStruct Existing;
			Existing.InnerItems = {1, 2, 3};
			Obj->StructMap.Add(TEXT("A"), Existing);

			// Keep key "A" with unchanged InnerItems so we go through the element-recursion
			// path rather than triggering an ambiguous mixed-change rejection.
			TSharedPtr<FJsonObject> ValueJson = MakeShared<FJsonObject>();
			ValueJson->SetArrayField(TEXT("innerItems"), TArray<TSharedPtr<FJsonValue>>{
				MakeShared<FJsonValueNumber>(1), MakeShared<FJsonValueNumber>(2),
				MakeShared<FJsonValueNumber>(3) });
			ValueJson->SetStringField(TEXT("misspelled"), TEXT("ignored"));

			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetObjectField(TEXT("A"), ValueJson);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structMap"), MapJson);

			// Tightened assertion: verify the full dotted path "StructMap[A].misspelled"
			// — not just that StructMap and misspelled appear somewhere. The map key "A"
			// must surface between brackets (M1 fix); a bare logical iteration index would
			// have been meaningless to the caller.
			AddExpectedErrorPlain(TEXT("StructMap[A].misspelled"),
				EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestTrue(TEXT("Dotted path includes map key in brackets and the unmatched key"),
				ExceptionHandler.GetException().Contains(TEXT("StructMap[A].misspelled")));
		});

		It(TEXT("reports unknown keys two levels deep with full dotted path."), [this]()
		{
			// Verify the path builder accumulates correctly across two struct descents:
			// path should be "NestedStruct.Inner.bogusKey", not "Inner.bogusKey" or
			// "NestedStruct.bogusKey". Also verifies that field names appearing at multiple
			// levels ("name" exists on both outer and inner) don't collide in the path.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();

			TSharedPtr<FJsonObject> InnerJson = MakeShared<FJsonObject>();
			InnerJson->SetStringField(TEXT("name"), TEXT("inner name"));
			InnerJson->SetStringField(TEXT("bogusKey"), TEXT("nope"));

			TSharedPtr<FJsonObject> OuterJson = MakeShared<FJsonObject>();
			OuterJson->SetStringField(TEXT("name"), TEXT("outer name"));
			OuterJson->SetObjectField(TEXT("inner"), InnerJson);

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("nestedStruct"), OuterJson);

			AddExpectedErrorPlain(TEXT("NestedStruct.Inner.bogusKey"),
				EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestTrue(TEXT("Full dotted path"),
				ExceptionHandler.GetException().Contains(TEXT("NestedStruct.Inner.bogusKey")));
			TestEqual(TEXT("Outer name applied"),
				Obj->NestedStruct.Name, FString(TEXT("outer name")));
			TestEqual(TEXT("Inner name applied"),
				Obj->NestedStruct.Inner.Name, FString(TEXT("inner name")));
		});

		It(TEXT("does not leak the GConverterRejectedInput thread-local across calls."), [this]()
		{
			// Direct exercise of the FRejectionScope RAII guard: a call that triggers our
			// ReferenceConverter to reject (sets GConverterRejectedInput=true mid-call, which
			// the outer wrapper reads, then the RAII dtor must restore the saved prior value
			// — otherwise the next call's wrapper would observe a stale true and incorrectly
			// fail valid input). Sequence: reject → accept → reject.
			UToolsetContainerTestObject* ObjA = NewObject<UToolsetContainerTestObject>();
			UToolsetContainerTestObject* ObjB = NewObject<UToolsetContainerTestObject>();

			// Bad: a bare UObject reference path that doesn't resolve to anything. Goes through
			// ReferenceConverter's "Object is not valid" rejection branch, which raises a script
			// error and returns false — translating into GConverterRejectedInput = true inside
			// our CustomImport callback.
			TSharedPtr<FJsonObject> BadRef = MakeShared<FJsonObject>();
			BadRef->SetStringField(TEXT("refPath"), TEXT("/Game/NotAValid.Class"));
			TSharedPtr<FJsonObject> BadRoot = MakeShared<FJsonObject>();
			BadRoot->SetObjectField(TEXT("refObj"), BadRef);

			// Good: a path that resolves to an actual UObject (any loaded UClass works since
			// UClass IS-A UObject and the property has no specific subclass constraint).
			TSharedPtr<FJsonObject> GoodRef = MakeShared<FJsonObject>();
			GoodRef->SetStringField(TEXT("refPath"),
				UToolsetContainerTestObject::StaticClass()->GetPathName());
			TSharedPtr<FJsonObject> GoodRoot = MakeShared<FJsonObject>();
			GoodRoot->SetObjectField(TEXT("refObj"), GoodRef);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("First rejecting call returns false"),
					UToolsetLibrary::SetObjectProperties(ObjA, JsonToString(BadRoot.ToSharedRef())));
				TestTrue(TEXT("Subsequent valid call is not poisoned by prior rejection"),
					UToolsetLibrary::SetObjectProperties(ObjB, JsonToString(GoodRoot.ToSharedRef())));
				TestNotNull(TEXT("Valid call set the property"), ObjB->RefObj.Get());
				TestFalse(TEXT("Second rejecting call still rejects"),
					UToolsetLibrary::SetObjectProperties(ObjA, JsonToString(BadRoot.ToSharedRef())));
			});
		});

		It(TEXT("reports unmatched keys for struct JSON with no matching field properties."),
			[this]()
		{
			// A struct whose JSON keys resolve to ZERO FProperty fields falls through to a
			// whole-struct ValueSet; the converter reports each unmatched key and the set fails.
			// Data is still untouched (nothing matched -> nothing written). IJsonObjectStructConverter-
			// style structs and ToolsetJson custom-converter types are unaffected - they don't reach
			// this generic field-matching loop.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->StructProp.Name = TEXT("original");
			Obj->StructProp.Items = {1, 2, 3};

			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetStringField(TEXT("nothing"), TEXT("matches"));
			Inner->SetStringField(TEXT("anywhere"), TEXT("either"));

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), Inner);

			AddExpectedErrorPlain(TEXT("StructProp.nothing"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("reports unmatched keys, got: %s"), *Msg),
				Msg.Contains(TEXT("no such field")));
			TestTrue(TEXT("names first unknown key"), Msg.Contains(TEXT("StructProp.nothing")));
			TestTrue(TEXT("names second unknown key"), Msg.Contains(TEXT("StructProp.anywhere")));
			TestEqual(TEXT("Name unchanged (no field matched)"),
				Obj->StructProp.Name, FString(TEXT("original")));
			TestEqual(TEXT("Items unchanged (no field matched)"),
				Obj->StructProp.Items, TArray<int32>{1, 2, 3});
		});

		// ---------------------------------------------------------------------
		// TArray container notifications
		// ---------------------------------------------------------------------

		It(TEXT("emits ArrayAdd when appending to an array."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 2, 3, 4})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 2, 3, 4});
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("ActiveProperty"), Evt.ActivePropertyName, FString(TEXT("IntArray")));
			TestEqual(TEXT("ElementIndex"), Evt.ElementIndices.FindRef(TEXT("IntArray")), 3);
		});

		It(TEXT("emits ArrayAdd with correct index when inserting mid-array."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 3};

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 2, 3})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 2, 3});
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("ElementIndex"), Evt.ElementIndices.FindRef(TEXT("IntArray")), 1);
		});

		It(TEXT("emits ArrayRemove with correct index."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 3})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 3});
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayRemove);
			TestEqual(TEXT("ElementIndex"), Evt.ElementIndices.FindRef(TEXT("IntArray")), 1);
		});

		It(TEXT("emits ArrayClear when array is emptied."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {})));

			TestTrue(TEXT("Array empty"), Obj->IntArray.IsEmpty());
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayClear);
		});

		It(TEXT("emits ValueSet with element index when an array element changes."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 99, 3})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 99, 3});
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ValueSet);
			TestEqual(TEXT("ElementIndex"), Evt.ElementIndices.FindRef(TEXT("IntArray")), 1);
		});

		It(TEXT("emits no notifications when array contents are unchanged."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 2, 3})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 2, 3});
			TestEqual(TEXT("No notifications"), Obj->RecordedNotifications.Num(), 0);
		});

		It(TEXT("emits N ArrayAdd notifications when appending multiple elements."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1};

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 2, 3})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 2, 3});
			if (!TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2)) return;

			TestEqual(TEXT("First ChangeType"), Obj->RecordedNotifications[0].ChangeType,
				EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("First index"), Obj->RecordedNotifications[0].ElementIndices.FindRef(TEXT("IntArray")), 1);
			TestEqual(TEXT("Second ChangeType"), Obj->RecordedNotifications[1].ChangeType,
				EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("Second index"), Obj->RecordedNotifications[1].ElementIndices.FindRef(TEXT("IntArray")), 2);
		});

		It(TEXT("emits N ArrayAdd notifications when inserting multiple elements mid-array."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 4};

			// Insert 2 and 3 between 1 and 4.
			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 2, 3, 4})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 2, 3, 4});
			if (!TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2)) return;

			TestEqual(TEXT("First ChangeType"), Obj->RecordedNotifications[0].ChangeType,
				EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("First index"), Obj->RecordedNotifications[0].ElementIndices.FindRef(TEXT("IntArray")), 1);
			TestEqual(TEXT("Second ChangeType"), Obj->RecordedNotifications[1].ChangeType,
				EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("Second index"), Obj->RecordedNotifications[1].ElementIndices.FindRef(TEXT("IntArray")), 2);
		});

		It(TEXT("emits N ArrayRemove notifications when removing multiple elements."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3, 4};

			// Remove 2 and 3.
			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 4})));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 4});
			if (!TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2)) return;

			// Removes are processed right to left (highest old index first) so lower indices
			// are never shifted by earlier removals: old[2]=3 removed first, then old[1]=2.
			TestEqual(TEXT("First ChangeType"), Obj->RecordedNotifications[0].ChangeType,
				EPropertyChangeType::ArrayRemove);
			TestEqual(TEXT("First index"), Obj->RecordedNotifications[0].ElementIndices.FindRef(TEXT("IntArray")), 2);
			TestEqual(TEXT("Second ChangeType"), Obj->RecordedNotifications[1].ChangeType,
				EPropertyChangeType::ArrayRemove);
			TestEqual(TEXT("Second index"), Obj->RecordedNotifications[1].ElementIndices.FindRef(TEXT("IntArray")), 1);
		});

		It(TEXT("rejects mixed changes alongside multi-element size increase."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			// Size increases by 2 but element 2 was also changed to 99 — old array is not a
			// subsequence of the new array, so this is not a pure add.
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set rejected"),
					UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {1, 99, 3, 4, 5})));
			});

			TestEqual(TEXT("Array unchanged"), Obj->IntArray, TArray<int32>{1, 2, 3});
			TestTrue(TEXT("Error message"), ExceptionHandler.GetException().Contains(TEXT("insertion points are ambiguous")));
		});

		It(TEXT("rejects ambiguous array add."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2};

			// Size increases by 1 but both existing elements also changed — insertion is ambiguous.
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set rejected"),
					UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {9, 2, 9})));
			});

			TestEqual(TEXT("Array unchanged"), Obj->IntArray, TArray<int32>{1, 2});
			TestEqual(TEXT("No notifications"), Obj->RecordedNotifications.Num(), 0);
			TestTrue(TEXT("Error message"), ExceptionHandler.GetException().Contains(TEXT("insertion points are ambiguous")));
		});

		It(TEXT("rejects ambiguous array remove."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			// Size decreases by 1 but a remaining element also changed — removed index is ambiguous.
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set rejected"),
					UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intArray"), {9, 3})));
			});

			TestEqual(TEXT("Array unchanged"), Obj->IntArray, TArray<int32>{1, 2, 3});
			TestEqual(TEXT("No notifications"), Obj->RecordedNotifications.Num(), 0);
			TestTrue(TEXT("Error message"), ExceptionHandler.GetException().Contains(TEXT("removed elements are ambiguous")));
		});

		// ---------------------------------------------------------------------
		// TMap container notifications
		// ---------------------------------------------------------------------

		It(TEXT("rejects mixed map change (adds and removes in same operation)."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);

			// Remove "B" and add "C" at the same time — ambiguous mixed change.
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 1);
			MapJson->SetNumberField(TEXT("C"), 3);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set rejected"), UToolsetLibrary::SetObjectProperties(
					Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));
			});

			TestEqual(TEXT("Map unchanged"), Obj->IntMap.Num(), 2);
			TestEqual(TEXT("No notifications"), Obj->RecordedNotifications.Num(), 0);
			TestTrue(TEXT("Error message"), ExceptionHandler.GetException().Contains(TEXT("ambiguous")));
		});

		It(TEXT("rejects map add when keys are also being removed (non-zero delta)."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);

			// Delta = +1, but B removed and C+D added — mixed change.
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 1);
			MapJson->SetNumberField(TEXT("C"), 3);
			MapJson->SetNumberField(TEXT("D"), 4);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set rejected"), UToolsetLibrary::SetObjectProperties(
					Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));
			});

			TestEqual(TEXT("Map unchanged"), Obj->IntMap.Num(), 2);
			TestEqual(TEXT("No notifications"), Obj->RecordedNotifications.Num(), 0);
			TestTrue(TEXT("Error message"), ExceptionHandler.GetException().Contains(TEXT("keys removed alongside")));
		});

		It(TEXT("rejects map remove when keys are also being added (non-zero delta)."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);
			Obj->IntMap.Add(TEXT("C"), 3);

			// Delta = -1, but B+C removed and D added — mixed change.
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 1);
			MapJson->SetNumberField(TEXT("D"), 4);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set rejected"), UToolsetLibrary::SetObjectProperties(
					Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));
			});

			TestEqual(TEXT("Map unchanged"), Obj->IntMap.Num(), 3);
			TestEqual(TEXT("No notifications"), Obj->RecordedNotifications.Num(), 0);
			TestTrue(TEXT("Error message"), ExceptionHandler.GetException().Contains(TEXT("keys added alongside")));
		});

		It(TEXT("emits N ArrayAdd notifications when adding multiple map entries."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);

			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 1);
			MapJson->SetNumberField(TEXT("B"), 2);
			MapJson->SetNumberField(TEXT("C"), 3);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("Map size"), Obj->IntMap.Num(), 3);
			TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2);
			for (const FRecordedChangeEvent& Evt : Obj->RecordedNotifications)
			{
				TestEqual(TEXT("ChangeType ArrayAdd"), Evt.ChangeType, EPropertyChangeType::ArrayAdd);
				TestTrue(TEXT("LogicalIndex present"), Evt.ElementIndices.Contains(TEXT("IntMap")));
			}
		});

		It(TEXT("emits N ArrayRemove notifications when removing multiple map entries."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);
			Obj->IntMap.Add(TEXT("C"), 3);

			// Remove "B" and "C", keeping only "A".
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 1);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("Map size"), Obj->IntMap.Num(), 1);
			TestTrue(TEXT("A kept"), Obj->IntMap.Contains(TEXT("A")));
			TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2);
			for (const FRecordedChangeEvent& Evt : Obj->RecordedNotifications)
			{
				TestEqual(TEXT("ChangeType ArrayRemove"), Evt.ChangeType, EPropertyChangeType::ArrayRemove);
				TestTrue(TEXT("LogicalIndex present"), Evt.ElementIndices.Contains(TEXT("IntMap")));
			}
		});

		It(TEXT("emits ValueSet for kept keys with changed values (same-size map)."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);

			// Change only "A"'s value. "B" stays the same.
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 99);
			MapJson->SetNumberField(TEXT("B"), 2);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("A updated"), Obj->IntMap[TEXT("A")], 99);
			TestEqual(TEXT("B unchanged"), Obj->IntMap[TEXT("B")], 2);
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType ValueSet"), Evt.ChangeType, EPropertyChangeType::ValueSet);
			TestEqual(TEXT("ActiveProperty"), Evt.ActivePropertyName, FString(TEXT("IntMap")));
			TestTrue(TEXT("LogicalIndex present"), Evt.ElementIndices.Contains(TEXT("IntMap")));
		});

		It(TEXT("emits ValueSet for kept keys plus ArrayAdd for new keys."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);

			// Change "A"'s value AND add "C" in the same call.
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 99);
			MapJson->SetNumberField(TEXT("B"), 2);
			MapJson->SetNumberField(TEXT("C"), 3);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("A updated"), Obj->IntMap[TEXT("A")], 99);
			TestEqual(TEXT("C added"), Obj->IntMap[TEXT("C")], 3);
			if (!TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2)) return;

			const FRecordedChangeEvent* ValueSetEvt = Obj->RecordedNotifications.FindByPredicate(
				[](const FRecordedChangeEvent& E) { return E.ChangeType == EPropertyChangeType::ValueSet; });
			const FRecordedChangeEvent* AddEvt = Obj->RecordedNotifications.FindByPredicate(
				[](const FRecordedChangeEvent& E) { return E.ChangeType == EPropertyChangeType::ArrayAdd; });
			TestNotNull(TEXT("ValueSet for kept-key A"), ValueSetEvt);
			TestNotNull(TEXT("ArrayAdd for new key C"), AddEvt);
		});

		It(TEXT("emits multiple ValueSets for kept keys plus multiple ArrayAdds for new keys."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);

			// Change both A and B values AND add C and D in the same call.
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 99);
			MapJson->SetNumberField(TEXT("B"), 88);
			MapJson->SetNumberField(TEXT("C"), 3);
			MapJson->SetNumberField(TEXT("D"), 4);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("Map size"), Obj->IntMap.Num(), 4);
			TestEqual(TEXT("A updated"), Obj->IntMap[TEXT("A")], 99);
			TestEqual(TEXT("B updated"), Obj->IntMap[TEXT("B")], 88);
			TestEqual(TEXT("C added"), Obj->IntMap[TEXT("C")], 3);
			TestEqual(TEXT("D added"), Obj->IntMap[TEXT("D")], 4);
			if (!TestEqual(TEXT("Four notifications"), Obj->RecordedNotifications.Num(), 4)) return;

			int32 ValueSetCount = 0;
			int32 ArrayAddCount = 0;
			for (const FRecordedChangeEvent& Evt : Obj->RecordedNotifications)
			{
				TestTrue(TEXT("Has IntMap logical index"), Evt.ElementIndices.Contains(TEXT("IntMap")));
				if (Evt.ChangeType == EPropertyChangeType::ValueSet)
				{
					++ValueSetCount;
				}
				else if (Evt.ChangeType == EPropertyChangeType::ArrayAdd)
				{
					++ArrayAddCount;
				}
			}
			TestEqual(TEXT("Two ValueSets (kept keys A,B)"), ValueSetCount, 2);
			TestEqual(TEXT("Two ArrayAdds (new keys C,D)"), ArrayAddCount, 2);
		});

		It(TEXT("emits ArrayRemove for removed keys plus ValueSet for remaining keys."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);
			Obj->IntMap.Add(TEXT("C"), 3);

			// Remove "C" AND change "A"'s value.
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 99);
			MapJson->SetNumberField(TEXT("B"), 2);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("Map size"), Obj->IntMap.Num(), 2);
			TestEqual(TEXT("A updated"), Obj->IntMap[TEXT("A")], 99);
			TestFalse(TEXT("C removed"), Obj->IntMap.Contains(TEXT("C")));
			if (!TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2)) return;

			const FRecordedChangeEvent* RemoveEvt = Obj->RecordedNotifications.FindByPredicate(
				[](const FRecordedChangeEvent& E) { return E.ChangeType == EPropertyChangeType::ArrayRemove; });
			const FRecordedChangeEvent* ValueSetEvt = Obj->RecordedNotifications.FindByPredicate(
				[](const FRecordedChangeEvent& E) { return E.ChangeType == EPropertyChangeType::ValueSet; });
			TestNotNull(TEXT("ArrayRemove for removed key C"), RemoveEvt);
			TestNotNull(TEXT("ValueSet for kept-key A"), ValueSetEvt);
		});

		It(TEXT("recurses into struct-valued map entries for kept keys."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			FToolsetLibraryInnerStruct A;
			A.InnerItems = {1, 2, 3};
			Obj->StructMap.Add(TEXT("A"), A);

			// Same key, but its struct's InnerItems grows: {1,2,3} → {1,2,3,4}.
			TSharedPtr<FJsonObject> StructJson = MakeShared<FJsonObject>();
			StructJson->SetArrayField(TEXT("innerItems"), TArray<TSharedPtr<FJsonValue>>{
				MakeShared<FJsonValueNumber>(1), MakeShared<FJsonValueNumber>(2),
				MakeShared<FJsonValueNumber>(3), MakeShared<FJsonValueNumber>(4) });
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetObjectField(TEXT("A"), StructJson);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("InnerItems grew"), Obj->StructMap[TEXT("A")].InnerItems.Num(), 4);
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType ArrayAdd"), Evt.ChangeType, EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("ActiveProperty"), Evt.ActivePropertyName, FString(TEXT("InnerItems")));
			TestEqual(TEXT("MemberProperty"), Evt.MemberPropertyName, FString(TEXT("StructMap")));
			TestTrue(TEXT("StructMap index present"), Evt.ElementIndices.Contains(TEXT("StructMap")));
			TestEqual(TEXT("InnerItems insertion idx"), Evt.ElementIndices.FindRef(TEXT("InnerItems")), 3);
		});

		It(TEXT("emits per-field events for struct sibling properties."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->StructProp.Name = TEXT("");
			Obj->StructProp.Items = {1, 2, 3};

			TArray<TSharedPtr<FJsonValue>> NewItems = {
				MakeShared<FJsonValueNumber>(1), MakeShared<FJsonValueNumber>(2),
				MakeShared<FJsonValueNumber>(3), MakeShared<FJsonValueNumber>(4) };
			TSharedPtr<FJsonObject> StructJson = MakeShared<FJsonObject>();
			StructJson->SetStringField(TEXT("name"), TEXT("hello"));
			StructJson->SetArrayField(TEXT("items"), NewItems);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), StructJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("Name set"), Obj->StructProp.Name, FString(TEXT("hello")));
			TestEqual(TEXT("Items size"), Obj->StructProp.Items.Num(), 4);
			TestEqual(TEXT("Two notifications"), Obj->RecordedNotifications.Num(), 2);

			// Events may arrive in any order (TMap iteration is unordered); find by property name.
			const FRecordedChangeEvent* NameEvt = Obj->RecordedNotifications.FindByPredicate(
				[](const FRecordedChangeEvent& E){ return E.ActivePropertyName == TEXT("Name"); });
			const FRecordedChangeEvent* ItemsEvt = Obj->RecordedNotifications.FindByPredicate(
				[](const FRecordedChangeEvent& E){ return E.ActivePropertyName == TEXT("Items"); });

			if (TestNotNull(TEXT("Name event"), NameEvt))
			{
				TestEqual(TEXT("Name ChangeType"), NameEvt->ChangeType, EPropertyChangeType::ValueSet);
				TestEqual(TEXT("Name MemberProperty"), NameEvt->MemberPropertyName, FString(TEXT("StructProp")));
			}
			if (TestNotNull(TEXT("Items event"), ItemsEvt))
			{
				TestEqual(TEXT("Items ChangeType"), ItemsEvt->ChangeType, EPropertyChangeType::ArrayAdd);
				TestEqual(TEXT("Items MemberProperty"), ItemsEvt->MemberPropertyName, FString(TEXT("StructProp")));
				TestEqual(TEXT("Items index"), ItemsEvt->ElementIndices.FindRef(TEXT("Items")), 3);
			}
		});

		It(TEXT("emits ArrayAdd with logical index when adding a map entry."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			// Start from empty so we know the added entry will be at logical index 0.

			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("OnlyKey"), 42);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestTrue(TEXT("Map entry present"), Obj->IntMap.Contains(TEXT("OnlyKey")));
			TestEqual(TEXT("Map value"), Obj->IntMap[TEXT("OnlyKey")], 42);
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("ActiveProperty"), Evt.ActivePropertyName, FString(TEXT("IntMap")));
			TestEqual(TEXT("LogicalIndex"), Evt.ElementIndices.FindRef(TEXT("IntMap")), 0);
		});

		It(TEXT("emits ArrayRemove with logical index when removing a map entry."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);

			// Remove "B" by importing a map with only "A".
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("A"), 1);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MapJson);

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestFalse(TEXT("B removed"), Obj->IntMap.Contains(TEXT("B")));
			TestTrue(TEXT("A kept"), Obj->IntMap.Contains(TEXT("A")));
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayRemove);
			TestTrue(TEXT("LogicalIndex valid"), Evt.ElementIndices.Contains(TEXT("IntMap")));
		});

		It(TEXT("emits ArrayClear when a map is emptied."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntMap.Add(TEXT("A"), 1);
			Obj->IntMap.Add(TEXT("B"), 2);

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intMap"), MakeShared<FJsonObject>());

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestTrue(TEXT("Map empty"), Obj->IntMap.IsEmpty());
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			TestEqual(TEXT("ChangeType"),
				Obj->RecordedNotifications[0].ChangeType, EPropertyChangeType::ArrayClear);
		});

		It(TEXT("emits ArrayAdd with outer and inner indices for nested containers."),
			[this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->OuterArray.AddDefaulted();
			Obj->OuterArray[0].InnerItems = {1, 2, 3};

			TArray<TSharedPtr<FJsonValue>> InnerItems = {
				MakeShared<FJsonValueNumber>(1), MakeShared<FJsonValueNumber>(2),
				MakeShared<FJsonValueNumber>(3), MakeShared<FJsonValueNumber>(4) };
			TSharedPtr<FJsonObject> ElemJson = MakeShared<FJsonObject>();
			ElemJson->SetArrayField(TEXT("innerItems"), InnerItems);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetArrayField(TEXT("outerArray"),
				TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueObject>(ElemJson) });

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("InnerItems size"), Obj->OuterArray[0].InnerItems.Num(), 4);
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("ActiveProperty"), Evt.ActivePropertyName, FString(TEXT("InnerItems")));
			TestEqual(TEXT("MemberProperty"), Evt.MemberPropertyName, FString(TEXT("OuterArray")));
			TestEqual(TEXT("OuterArray index"), Evt.ElementIndices.FindRef(TEXT("OuterArray")), 0);
			TestEqual(TEXT("InnerItems index"), Evt.ElementIndices.FindRef(TEXT("InnerItems")), 3);
		});

		// ---------------------------------------------------------------------
		// TSet container (routes through the array path)
		// ---------------------------------------------------------------------

		It(TEXT("emits ArrayAdd when appending to a TSet."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntSet.Append({1, 2, 3});

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intSet"), {1, 2, 3, 4})));

			TestTrue(TEXT("Set contains 4"), Obj->IntSet.Contains(4));
			TestEqual(TEXT("Set size"), Obj->IntSet.Num(), 4);
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayAdd);
			TestEqual(TEXT("ActiveProperty"), Evt.ActivePropertyName, FString(TEXT("IntSet")));
		});

		It(TEXT("emits ArrayRemove when removing from a TSet."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntSet.Append({1, 2, 3});

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intSet"), {1, 3})));

			TestFalse(TEXT("2 removed"), Obj->IntSet.Contains(2));
			TestEqual(TEXT("Set size"), Obj->IntSet.Num(), 2);
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;

			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ArrayRemove);
			TestEqual(TEXT("ActiveProperty"), Evt.ActivePropertyName, FString(TEXT("IntSet")));
		});

		It(TEXT("emits ArrayClear when a TSet is emptied."), [this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntSet.Append({1, 2, 3});

			TestTrue(TEXT("Set succeeded"),
				UToolsetLibrary::SetObjectProperties(Obj, ArrayJson(TEXT("intSet"), {})));

			TestTrue(TEXT("Set empty"), Obj->IntSet.IsEmpty());
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;
			TestEqual(TEXT("ChangeType"),
				Obj->RecordedNotifications[0].ChangeType, EPropertyChangeType::ArrayClear);
		});

		// ---------------------------------------------------------------------
		// EBypassContainerCheck parameter
		// ---------------------------------------------------------------------

		It(TEXT("emits a single ValueSet for an array resize when BypassContainerCheck is Yes."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TArray<FName> SetNames;
			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, ArrayJson(TEXT("intArray"), {1, 2, 3, 4}), SetNames, EBypassContainerCheck::Yes));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 2, 3, 4});
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;
			TestEqual(TEXT("ChangeType"),
				Obj->RecordedNotifications[0].ChangeType, EPropertyChangeType::ValueSet);
		});

		It(TEXT("emits a single ValueSet for an array shrink when BypassContainerCheck is Yes."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TArray<FName> SetNames;
			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, ArrayJson(TEXT("intArray"), {1}), SetNames, EBypassContainerCheck::Yes));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1});
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;
			TestEqual(TEXT("ChangeType"),
				Obj->RecordedNotifications[0].ChangeType, EPropertyChangeType::ValueSet);
		});

		It(TEXT("preserves container diff behavior when BypassContainerCheck is No."),
			[this, ArrayJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};

			TArray<FName> SetNames;
			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, ArrayJson(TEXT("intArray"), {1, 2, 3, 4}), SetNames, EBypassContainerCheck::No));

			TestEqual(TEXT("Array value"), Obj->IntArray, TArray<int32>{1, 2, 3, 4});
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;
			TestEqual(TEXT("ChangeType"),
				Obj->RecordedNotifications[0].ChangeType, EPropertyChangeType::ArrayAdd);
		});

		// ---------------------------------------------------------------------
		// Struct properties whose ToolsetJson serialization is owned by a
		// registered FToolsetJsonConverter. Field-by-field recursion is wrong
		// for these — the JSON keys don't map to the struct's FProperty layout,
		// so the import must be delegated to the converter via JsonDataToProperty.
		// ---------------------------------------------------------------------

		// Builds {"location": {x, y, z}} — the FToolsetTransform JSON form that
		// FToolsetTransformConverter understands for FTransform properties.
		auto TransformLocationJson = [](double X, double Y, double Z) -> TSharedPtr<FJsonObject>
		{
			TSharedPtr<FJsonObject> Loc = MakeShared<FJsonObject>();
			Loc->SetNumberField(TEXT("x"), X);
			Loc->SetNumberField(TEXT("y"), Y);
			Loc->SetNumberField(TEXT("z"), Z);
			TSharedPtr<FJsonObject> Xform = MakeShared<FJsonObject>();
			Xform->SetObjectField(TEXT("location"), Loc);
			return Xform;
		};

		It(TEXT("delegates to the registered converter for a top-level FTransform property."),
			[this, TransformLocationJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("transformProp"), TransformLocationJson(10.0, 20.0, 30.0));

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			TestEqual(TEXT("Translation"), Obj->TransformProp.GetTranslation(), FVector(10.0, 20.0, 30.0));
			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;
			TestEqual(TEXT("ChangeType"),
				Obj->RecordedNotifications[0].ChangeType, EPropertyChangeType::ValueSet);
			TestEqual(TEXT("ActiveProperty"),
				Obj->RecordedNotifications[0].ActivePropertyName, FString(TEXT("TransformProp")));
		});

		// Regression test for the silent failure on struct arrays whose element
		// type has a registered ToolsetJson converter. Pre-fix, HandleContainerElement
		// unconditionally recursed into the element via ImportStructFieldsWithNotify,
		// which tried to FindFProperty("location") on FTransform — no match, so the
		// write silently no-op'd while SetObjectProperties still returned true.
		It(TEXT("delegates to the registered converter for FTransform array elements."),
			[this, TransformLocationJson]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->TransformArray.AddDefaulted();

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetArrayField(TEXT("transformArray"),
				TArray<TSharedPtr<FJsonValue>>{
					MakeShared<FJsonValueObject>(TransformLocationJson(1.0, 2.0, 3.0)) });

			TestTrue(TEXT("Set succeeded"), UToolsetLibrary::SetObjectProperties(
				Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));

			if (!TestEqual(TEXT("Array size"), Obj->TransformArray.Num(), 1)) return;
			TestEqual(TEXT("Element translation"),
				Obj->TransformArray[0].GetTranslation(), FVector(1.0, 2.0, 3.0));

			if (!TestEqual(TEXT("One notification"), Obj->RecordedNotifications.Num(), 1)) return;
			const FRecordedChangeEvent& Evt = Obj->RecordedNotifications[0];
			TestEqual(TEXT("ChangeType"), Evt.ChangeType, EPropertyChangeType::ValueSet);
			TestEqual(TEXT("MemberProperty"), Evt.MemberPropertyName, FString(TEXT("TransformArray")));
			TestEqual(TEXT("TransformArray index"),
				Evt.ElementIndices.FindRef(TEXT("TransformArray")), 0);
		});

		It(TEXT("reports unmatched keys when struct array element JSON has no matching field."),
			[this]()
		{
			// An array element struct whose JSON has zero matching fields falls through to the
			// element ValueSet path, where the converter reports the unmatched key with the
			// element-indexed dotted path.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->OuterArray.AddDefaulted();
			Obj->OuterArray[0].InnerItems = {1, 2, 3};

			// JSON key "unknownField" matches no FProperty on FToolsetLibraryInnerStruct.
			TSharedPtr<FJsonObject> ElemJson = MakeShared<FJsonObject>();
			ElemJson->SetNumberField(TEXT("unknownField"), 42);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetArrayField(TEXT("outerArray"),
				TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueObject>(ElemJson) });

			AddExpectedErrorPlain(TEXT("OuterArray[0].unknownField"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"), UToolsetLibrary::SetObjectProperties(
					Obj, UE::ToolsetRegistry::Internal::JsonToString(Root.ToSharedRef())));
			});
			TestTrue(TEXT("Dotted path includes element index and unknown key"),
				ExceptionHandler.GetException().Contains(TEXT("OuterArray[0].unknownField")));
		});
	});

	Describe(TEXT("SetObjectProperties block list"), [this]()
	{
		// RAII helper: swaps the configured block lists for the duration of a test
		// and restores them on scope exit so individual tests can't leak into each other.
		struct FScopedBlockLists
		{
			TArray<FString> SavedClasses;
			TArray<FString> SavedProperties;

			FScopedBlockLists(TArray<FString> Classes, TArray<FString> Properties)
			{
				UToolsetRegistrySettings* Mutable = GetMutableDefault<UToolsetRegistrySettings>();
				SavedClasses = MoveTemp(Mutable->SetObjectPropertiesBlockedClasses);
				SavedProperties = MoveTemp(Mutable->SetObjectPropertiesBlockedProperties);
				Mutable->SetObjectPropertiesBlockedClasses = MoveTemp(Classes);
				Mutable->SetObjectPropertiesBlockedProperties = MoveTemp(Properties);
			}

			~FScopedBlockLists()
			{
				UToolsetRegistrySettings* Mutable = GetMutableDefault<UToolsetRegistrySettings>();
				Mutable->SetObjectPropertiesBlockedClasses = MoveTemp(SavedClasses);
				Mutable->SetObjectPropertiesBlockedProperties = MoveTemp(SavedProperties);
			}
		};

		It(TEXT("rejects the call when the leaf class is on the block list."), [this]()
		{
			FScopedBlockLists Guard({TEXT("ToolsetJsonTestObject")}, {});

			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("visibleProperty"), true);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[&]()
				{
					TestFalse(TEXT("SetProp returns false"),
						UToolsetLibrary::SetObjectProperties(
							TestObject, JsonToString(JsonObject.ToSharedRef())));
				});
			TestFalse(TEXT("Property not modified"), TestObject->VisibleProperty);
			TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
		});

		It(TEXT("rejects the call when a parent class is on the block list."), [this]()
		{
			// Anchored regex matches UObject's GetName() ("Object") but not the leaf
			// class name "ToolsetJsonTestObject" — proves the inheritance walk runs.
			FScopedBlockLists Guard({TEXT("/^Object$/")}, {});

			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("visibleProperty"), true);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[&]()
				{
					TestFalse(TEXT("SetProp returns false"),
						UToolsetLibrary::SetObjectProperties(
							TestObject, JsonToString(JsonObject.ToSharedRef())));
				});
			TestFalse(TEXT("Property not modified"), TestObject->VisibleProperty);
		});

		It(TEXT("skips a single property when ClassName.PropertyName is blocked."), [this]()
		{
			FScopedBlockLists Guard({}, {TEXT("ToolsetContainerTestObject.IntArray")});

			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->IntArray = {1, 2, 3};
			Obj->IntMap = {};

			TArray<TSharedPtr<FJsonValue>> ArrayItems;
			ArrayItems.Add(MakeShared<FJsonValueNumber>(9));
			TSharedPtr<FJsonObject> MapJson = MakeShared<FJsonObject>();
			MapJson->SetNumberField(TEXT("a"), 1);

			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetArrayField(TEXT("intArray"), ArrayItems);
			Root->SetObjectField(TEXT("intMap"), MapJson);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[&]()
				{
					TestFalse(TEXT("SetProp returns false (partial failure)"),
						UToolsetLibrary::SetObjectProperties(
							Obj, JsonToString(Root.ToSharedRef())));
				});
			TestEqual(TEXT("Blocked property unchanged"), Obj->IntArray, TArray<int32>{1, 2, 3});
			TestEqual(TEXT("Unblocked property written"), Obj->IntMap.FindRef(TEXT("a")), 1);
		});

		It(TEXT("matches property patterns as case-insensitive substrings."), [this]()
		{
			// Bare pattern is matched as a case-insensitive substring against
			// "ClassName.PropertyName" — confirms the composed-string match path.
			FScopedBlockLists Guard({}, {TEXT(".visibleproperty")});

			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("visibleProperty"), true);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[&]()
				{
					TestFalse(TEXT("SetProp returns false"),
						UToolsetLibrary::SetObjectProperties(
							TestObject, JsonToString(JsonObject.ToSharedRef())));
				});
			TestFalse(TEXT("Property not modified"), TestObject->VisibleProperty);
		});

		It(TEXT("allows writes when block lists are empty."), [this]()
		{
			FScopedBlockLists Guard({}, {});

			UToolsetJsonTestObject* TestObject = NewObject<UToolsetJsonTestObject>();
			TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
			JsonObject->SetBoolField(TEXT("visibleProperty"), true);

			TestTrue(TEXT("SetProp"), UToolsetLibrary::SetObjectProperties(
				TestObject, JsonToString(JsonObject.ToSharedRef())));
			TestTrue(TEXT("Property written"), TestObject->VisibleProperty);
		});
	});

	Describe(TEXT("GetDerivedClasses"), [this]()
	{
		It(TEXT("gets subclasses of a class."), [this]()
		{
			TArray<FSoftClassPath> Subclasses = UToolsetLibrary::GetDerivedClasses(
				UToolsetDefinition::StaticClass());
			TestTrue("Subclass", Subclasses.Contains(FSoftClassPath(UFakeToolset::StaticClass())));
		});

		It(TEXT("raises error with null object."), [this]()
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

		It(TEXT("raises error with destroyed class."), [this]()
		{
			UBlueprint* Blueprint = CreateTransientTestBlueprint(TEXT("ToolsetLibraryDestroyedClass"));
			UClass* GeneratedClass = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
			if (!TestNotNull(TEXT("GeneratedClass"), GeneratedClass) || !GeneratedClass)
			{
				return;
			}
			const FString ClassPath = GeneratedClass->GetPathName();

			// The Blueprint still references the class, so leaving it garbage would let the next
			// collection reclaim a class a live object points at. Clearing RF_Standalone lets both go.
			ON_SCOPE_EXIT
			{
				GeneratedClass->ClearGarbage();
				Blueprint->ClearFlags(RF_Standalone);
			};

			GeneratedClass->MarkAsGarbage();
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[this, GeneratedClass]()
				{
					TArray<FSoftClassPath> DerivedClasses =
						UToolsetLibrary::GetDerivedClasses(GeneratedClass);
					TestTrue(TEXT("No classes"), DerivedClasses.IsEmpty());
				});
			const FString Exception = ExceptionHandler.GetException();
			TestTrue(TEXT("Reports the class as destroyed"), Exception.Contains(TEXT("has been destroyed")));
			TestTrue(TEXT("Names the class"), Exception.Contains(ClassPath));
		});
	});

	Describe(TEXT("GetDerivedStructs"), [this]()
	{
		It(TEXT("gets substructs of a struct."), [this]()
		{
			TArray<UScriptStruct*> Substructs = UToolsetLibrary::GetDerivedStructs(
				FAnimNode_Base::StaticStruct());
			TestTrue("Subclass", Substructs.Contains(FAnimNode_Root::StaticStruct()));
		});

		It(TEXT("raises error with null object."), [this]()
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

		It(TEXT("raises error with destroyed struct."), [this]()
		{
			UUserDefinedStruct* Struct = NewObject<UUserDefinedStruct>(GetTransientPackage());
			const FString StructPath = Struct->GetPathName();
			Struct->MarkAsGarbage();
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[this, Struct]()
				{
					TArray<UScriptStruct*> DerivedStructs =
						UToolsetLibrary::GetDerivedStructs(Struct);
					TestTrue(TEXT("No structs"), DerivedStructs.IsEmpty());
				});
			const FString Exception = ExceptionHandler.GetException();
			TestTrue(TEXT("Reports the struct as destroyed"), Exception.Contains(TEXT("has been destroyed")));
			TestTrue(TEXT("Names the struct"), Exception.Contains(StructPath));
		});
	});

	Describe(TEXT("IsClassAllowed"), [this]()
	{
		It(TEXT("rejects a destroyed class."), [this]()
		{
			// Only the destroyed case is asserted: a host that registers a global class viewer
			// filter can legitimately disallow a live class too, so a baseline would be ambient.
			// Same name prefix as the GetDerivedClasses fixture on purpose: two calls in one process is
			// what a fixed name would have collided on.
			UBlueprint* Blueprint = CreateTransientTestBlueprint(TEXT("ToolsetLibraryDestroyedClass"));
			UClass* GeneratedClass = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
			if (!TestNotNull(TEXT("GeneratedClass"), GeneratedClass) || !GeneratedClass)
			{
				return;
			}

			ON_SCOPE_EXIT
			{
				GeneratedClass->ClearGarbage();
				Blueprint->ClearFlags(RF_Standalone);
			};

			GeneratedClass->MarkAsGarbage();
			bool bAllowed = true;
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn(
				[&bAllowed, GeneratedClass]()
				{
					bAllowed = UToolsetLibrary::IsClassAllowed(GeneratedClass);
				});
			TestFalse(TEXT("Destroyed class not allowed"), bAllowed);
			// Callers filter lists with this over entries that can be null, so it has to stay quiet
			// rather than raise once per entry.
			TestEqual(TEXT("Raises nothing"), ExceptionHandler.GetException(), FString());
		});
	});

	Describe(TEXT("SetObjectProperties access + messaging"), [this]()
	{
		It(TEXT("rejects a property disabled by EditCondition and names the condition"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			Obj->bGateEnabled = false;
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("rejected"), UToolsetLibrary::SetObjectProperties(Obj, TEXT("{\"gatedByBool\": 7}")));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("EditCondition named in: %s"), *Msg), Msg.Contains(TEXT("EditCondition")));
			TestEqual(TEXT("value unchanged"), Obj->GatedByBool, 0);
		});

		It(TEXT("allows the same property once its EditCondition is satisfied"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			Obj->bGateEnabled = true;
			TestTrue(TEXT("accepted"), UToolsetLibrary::SetObjectProperties(Obj, TEXT("{\"gatedByBool\": 7}")));
			TestEqual(TEXT("value written"), Obj->GatedByBool, 7);
		});

		It(TEXT("rejects a CanEditChange-disabled property with a reason"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			Obj->bGateEnabled = false;
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("rejected"), UToolsetLibrary::SetObjectProperties(Obj, TEXT("{\"gatedByCanEditChange\": 5}")));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("CanEditChange named in: %s"), *Msg), Msg.Contains(TEXT("CanEditChange")));
		});

		It(TEXT("lists valid properties for an unknown top-level key"), [this]()
		{
			UToolsetJsonTestObject* Obj = NewObject<UToolsetJsonTestObject>();
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("rejected"), UToolsetLibrary::SetObjectProperties(Obj, TEXT("{\"visibleProprty\": true}")));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("names the unknown key and class, got: %s"), *Msg),
				Msg.Contains(TEXT("no such property on ToolsetJsonTestObject: 'visibleProprty'. Valid properties:")));
			TestTrue(TEXT("lists the real property"), Msg.Contains(TEXT("visibleProperty")));
		});

		It(TEXT("includes fields/example for a nested unmatched field"), [this]()
		{
			// "name" matches FToolsetLibraryTestStruct::Name so the importer descends into the
			// struct (a struct whose JSON has zero matching fields falls through to ValueSet and
			// surfaces no unmatched key); "nam" is the misspelled field we expect to be reported.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("rejected"), UToolsetLibrary::SetObjectProperties(
					Obj, TEXT("{\"structProp\": {\"name\": \"ok\", \"nam\": \"x\"}}")));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(TEXT("dotted path"), Msg.Contains(TEXT("structProp")));
			TestTrue(TEXT("names the real field"), Msg.Contains(TEXT("name")));
			TestTrue(TEXT("includes an example"), Msg.Contains(TEXT("Example")));
		});

		It(TEXT("reports only the valid key in OutSetPropertyNames on a mixed set"), [this]()
		{
			UToolsetJsonTestObject* Obj = NewObject<UToolsetJsonTestObject>();
			TArray<FName> SetNames;
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("overall rejected"), UToolsetLibrary::SetObjectProperties(
					Obj, TEXT("{\"visibleProperty\": true, \"bogusKey\": 1}"), SetNames));
			});
			TestTrue(TEXT("valid key recorded"), SetNames.Contains(FName(TEXT("visibleProperty"))));
			TestFalse(TEXT("bogus key not recorded"), SetNames.Contains(FName(TEXT("bogusKey"))));
			TestTrue(TEXT("good value written"), Obj->VisibleProperty);
		});

		It(TEXT("reports the precise path and exemplar when a nested value fails to deserialize"), [this]()
		{
			// "inner" is a struct field given a non-object value, so the leaf JsonDataToProperty
			// call fails two levels deep. The error must name that exact path and show the
			// expected shape of the field that could not be set - not just the top-level property.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("rejected"), UToolsetLibrary::SetObjectProperties(
					Obj, TEXT("{\"nestedStruct\": {\"inner\": \"not-a-struct\"}}")));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(TEXT("precise nested path"), Msg.Contains(TEXT("NestedStruct.Inner")));
			TestTrue(TEXT("reports a failed set"), Msg.Contains(TEXT("could not set")));
			TestTrue(TEXT("includes the expected shape"), Msg.Contains(TEXT("expected shape")));
		});

		It(TEXT("reports a repeated struct once when many array elements share a missing field"), [this]()
		{
			// Same-size array update so the importer recurses into each element (a size change would
			// whole-write the array and surface no per-element unmatched keys). Each element carries a
			// matching field (innerItems) so recursion happens, plus the misspelled 'bogus'. Both
			// misses share a struct, so they aggregate into one line - asserting the whole line proves
			// the struct and exemplar appear exactly once.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->OuterArray.SetNum(2);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("rejected"), UToolsetLibrary::SetObjectProperties(Obj,
					TEXT("{\"outerArray\": [{\"innerItems\": [], \"bogus\": 1}, {\"innerItems\": [], \"bogus\": 2}]}")));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("one aggregated line, got: %s"), *Msg),
				Msg.Contains(TEXT("no such fields on ToolsetLibraryInnerStruct: 'OuterArray[0].bogus', 'OuterArray[1].bogus'. Example: {\"innerItems\":[]}")));
		});

		It(TEXT("reports the expected shape once when many array elements fail the same way"), [this]()
		{
			// Every element's innerItems is given a non-array value, so the same leaf property fails
			// to deserialize for each element. They share a property, so they aggregate into one line
			// with the expected shape shown once.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->OuterArray.SetNum(2);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("rejected"), UToolsetLibrary::SetObjectProperties(Obj,
					TEXT("{\"outerArray\": [{\"innerItems\": \"not-an-array\"}, {\"innerItems\": \"not-an-array\"}]}")));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("one aggregated line, got: %s"), *Msg),
				Msg.Contains(TEXT("could not set 'OuterArray[0].InnerItems', 'OuterArray[1].InnerItems'; expected shape: [0]")));
		});

		// ---------------------------------------------------------------------
		// Converter-diagnostic surfacing: the JSON converter collects unmatched
		// keys (including inside instanced structs) and scalar wrong-type failures,
		// and the importer routes them through the same could-not-set / no-such-field
		// channels exercised above.
		// ---------------------------------------------------------------------

		It(TEXT("reports a type mismatch for a top-level scalar via could-not-set."), [this]()
		{
			// boolFlag is given a one-element array whose element is an OBJECT. The lone
			// element fails to coerce to a bool, so the scalar branch emits a TypeMismatch.
			// (An array whose element is a bool would instead coerce to that element.)
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetArrayField(TEXT("boolFlag"),
				TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueObject>(MakeShared<FJsonObject>()) });

			AddExpectedErrorPlain(TEXT("could not set"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("names the property, got: %s"), *Msg),
				Msg.Contains(TEXT("boolFlag")));
			TestTrue(TEXT("uses could-not-set form"), Msg.Contains(TEXT("could not set")));
			TestTrue(TEXT("includes expected shape"), Msg.Contains(TEXT("expected shape")));
		});

		It(TEXT("reports an unknown key inside an FInstancedStruct."), [this]()
		{
			// FInstancedStruct falls through to ValueSet (ShouldRecurseIntoStruct == false), where
			// the engine converter applies the JSON to the contained struct type and reports
			// unmatched inner keys with the full dotted path. (Instanced FObjectProperty is NOT
			// covered here - the ReferenceConverter intercepts all object properties.)
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			Obj->InstancedStructProp.InitializeAs(FToolsetLibraryTestStruct::StaticStruct());

			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetStringField(TEXT("name"), TEXT("ok"));
			Inner->SetStringField(TEXT("ghostField"), TEXT("nope"));
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("instancedStructProp"), Inner);

			AddExpectedErrorPlain(TEXT("ghostField"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("path names the instanced struct field, got: %s"), *Msg),
				Msg.Contains(TEXT("InstancedStructProp.ghostField")));
		});

		It(TEXT("reports a hand-recursed struct's unknown key exactly once."), [this]()
		{
			// structProp is hand-recursed by the stopgap AND reachable by the converter's own
			// unmatched-key collection; guard that the two paths don't both record "dupGhost".
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetStringField(TEXT("name"), TEXT("ok"));
			Inner->SetStringField(TEXT("dupGhost"), TEXT("x"));
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), Inner);

			AddExpectedErrorPlain(TEXT("dupGhost"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef()));
			});
			const FString Msg = ExceptionHandler.GetException();
			int32 Count = 0;
				int32 Pos = INDEX_NONE;
			while ((Pos = Msg.Find(TEXT("StructProp.dupGhost"), ESearchCase::CaseSensitive,
				ESearchDir::FromStart, Pos + 1)) != INDEX_NONE)
				{
					++Count;
				}
			TestEqual(FString::Printf(TEXT("reported once, got: %s"), *Msg), Count, 1);
		});

		It(TEXT("reports a type mismatch when an object is given to an int scalar."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("intField"), MakeShared<FJsonObject>());

			AddExpectedErrorPlain(TEXT("could not set"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("names intField, got: %s"), *Msg), Msg.Contains(TEXT("intField")));
			TestTrue(TEXT("uses could-not-set form"), Msg.Contains(TEXT("could not set")));
		});

		It(TEXT("reports a type mismatch for an unresolvable enum string."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetStringField(TEXT("enumField"), TEXT("notAMode"));

			AddExpectedErrorPlain(TEXT("could not set"), EAutomationExpectedErrorFlags::Contains, 1);
			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestFalse(TEXT("Set reports failure"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			const FString Msg = ExceptionHandler.GetException();
			TestTrue(FString::Printf(TEXT("names enumField, got: %s"), *Msg), Msg.Contains(TEXT("enumField")));
			TestTrue(TEXT("uses could-not-set form"), Msg.Contains(TEXT("could not set")));
		});

		It(TEXT("accepts a numeric string for an int scalar (no false positive)."), [this]()
		{
			// string -> int is an intentionally tolerated coercion; it must succeed and write 42.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetStringField(TEXT("intField"), TEXT("42"));

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestTrue(TEXT("Set succeeded"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestFalse(TEXT("no could-not-set for intField"),
				ExceptionHandler.GetException().Contains(TEXT("could not set")));
			TestEqual(TEXT("string parsed to int"), Obj->IntField, 42);
		});

		It(TEXT("accepts a number for a string field (no false positive)."), [this]()
		{
			// number -> string stringifies; drive structProp.name with a number and assert it
			// resolves to "7" with no conversion-failure surfaced.
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Inner = MakeShared<FJsonObject>();
			Inner->SetNumberField(TEXT("name"), 7);
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetObjectField(TEXT("structProp"), Inner);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestTrue(TEXT("Set succeeded"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestFalse(TEXT("no could-not-set for name"),
				ExceptionHandler.GetException().Contains(TEXT("could not set")));
			TestEqual(TEXT("number stringified"), Obj->StructProp.Name, FString(TEXT("7")));
		});

		It(TEXT("accepts a number for a float scalar (no false positive)."), [this]()
		{
			UToolsetContainerTestObject* Obj = NewObject<UToolsetContainerTestObject>();
			TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetNumberField(TEXT("floatField"), 3);

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				TestTrue(TEXT("Set succeeded"),
					UToolsetLibrary::SetObjectProperties(Obj, JsonToString(Root.ToSharedRef())));
			});
			TestFalse(TEXT("no could-not-set for floatField"),
				ExceptionHandler.GetException().Contains(TEXT("could not set")));
			TestEqual(TEXT("number applied to float"), Obj->FloatField, 3.f);
		});
	});

	Describe(TEXT("GetAssetContentRoots"), [this]()
	{
		It(TEXT("includes the project's designated root."), [this]()
		{
			const FString ExpectedRoot =
				FString::Printf(TEXT("/%s/"), *UEditorAssetLibrary::GetProjectRootAssetDirectory());
			TArray<FString> Roots = UToolsetLibrary::GetAssetContentRoots();
			TestTrue(FString::Printf(TEXT("contains %s"), *ExpectedRoot), Roots.Contains(ExpectedRoot));
		});
	});

	Describe(TEXT("GetPluginContentPaths"), [this]()
	{
		It(TEXT("includes engine plugins only when requested."), [this]()
		{
			TArray<FString> ProjectOnly = UToolsetLibrary::GetPluginContentPaths(/*bIncludeEngine=*/false);
			TArray<FString> WithEngine = UToolsetLibrary::GetPluginContentPaths(/*bIncludeEngine=*/true);
			for (const FString& Path : ProjectOnly)
			{
				TestTrue(FString::Printf(TEXT("%s present with engine included"), *Path),
					WithEngine.Contains(Path));
			}
			TestTrue(TEXT("engine plugins add at least one path"), WithEngine.Num() > ProjectOnly.Num());
		});
	});

	Describe(TEXT("ValidateAssetPath"), [this]()
	{
		It(TEXT("accepts a path under the project's designated root."), [this]()
		{
			const FString Root = UEditorAssetLibrary::GetProjectRootAssetDirectory();
			TestTrue(TEXT("accepted"),
				UToolsetLibrary::ValidateAssetPath(FString::Printf(TEXT("/%s/SomeFolder"), *Root)));
		});

		It(TEXT("rejects a path outside every valid root and raises a script error."), [this]()
		{
			FToolCallExceptionHandler ExceptionHandler;
			bool bAccepted = true;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				bAccepted = UToolsetLibrary::ValidateAssetPath(TEXT("/ThisMountDoesNotExist/Foo"));
			});
			TestFalse(TEXT("rejected"), bAccepted);
			TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
		});

		It(TEXT("rejects a path under a real, registered mount that is not one of the project's valid roots."),
			[this]()
		{
			// Unlike "/ThisMountDoesNotExist/Foo" above, "/Engine/" is a real mount the engine
			// resolves to a filesystem path - GetAssetContentRoots deliberately excludes core
			// Engine content (unlike Engine plugin content, which it does allow) since creating
			// gameplay assets directly under /Engine/ isn't a normal toolset workflow, so this
			// proves rejection isn't just "unknown mount" detection.
			FToolCallExceptionHandler ExceptionHandler;
			bool bAccepted = true;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				bAccepted = UToolsetLibrary::ValidateAssetPath(TEXT("/Engine/Foo"));
			});
			TestFalse(TEXT("rejected"), bAccepted);
			TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
		});

		It(TEXT("rejects a path that uses \"..\" to escape a valid root."), [this]()
		{
			// "/Game/../Engine/Foo" textually starts with the "/Game" root, but resolves to
			// "/Engine/Foo" once ".." is collapsed - proves the root check judges the resolved
			// path, not the unnormalized text.
			const FString Root = UEditorAssetLibrary::GetProjectRootAssetDirectory();
			FToolCallExceptionHandler ExceptionHandler;
			bool bAccepted = true;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				bAccepted = UToolsetLibrary::ValidateAssetPath(
					FString::Printf(TEXT("/%s/../Engine/Foo"), *Root));
			});
			TestFalse(TEXT("rejected"), bAccepted);
			TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
		});

		It(TEXT("accepts a path under a content-bearing engine plugin's mount."), [this]()
		{
			TArray<FString> ProjectOnly = UToolsetLibrary::GetPluginContentPaths(/*bIncludeEngine=*/false);
			TArray<FString> WithEngine = UToolsetLibrary::GetPluginContentPaths(/*bIncludeEngine=*/true);
			FString EnginePluginRoot;
			for (const FString& Path : WithEngine)
			{
				if (!ProjectOnly.Contains(Path))
				{
					EnginePluginRoot = Path;
					break;
				}
			}
			if (!TestFalse(TEXT("found an engine-only plugin content path"), EnginePluginRoot.IsEmpty()))
			{
				return;
			}
			TestTrue(TEXT("accepted"),
				UToolsetLibrary::ValidateAssetPath(FString::Printf(TEXT("%sFoo"), *EnginePluginRoot)));
		});

		It(TEXT("accepts a path under an ad hoc mount backed by the automation transient directory."),
			[this]()
		{
			// Regression guard: gating this on GIsAutomationTesting instead would accept every
			// path while any test runs, making the rejection test above impossible to write.
			const FString MountPoint = TEXT("/ToolsetLibraryValidateAssetPathTest/");
			const FString MountDir =
				FPaths::AutomationTransientDir() / TEXT("ToolsetLibraryValidateAssetPathTest");
			IFileManager::Get().MakeDirectory(*MountDir, /*Tree=*/true);
			FPackageName::RegisterMountPoint(MountPoint, MountDir);
			ON_SCOPE_EXIT
			{
				FPackageName::UnRegisterMountPoint(MountPoint, MountDir);
				IFileManager::Get().DeleteDirectory(*MountDir, /*RequireExists=*/false, /*Tree=*/true);
			};
			TestTrue(TEXT("accepted"),
				UToolsetLibrary::ValidateAssetPath(MountPoint.LeftChop(1) / TEXT("Foo")));
		});

		It(TEXT("rejects a path under a valid root when the writable-folder permission list denies it."),
			[this]()
		{
			// UEFN/Valkyrie projects narrow writability via IAssetTools's writable-folder list to less
			// than "any plugin under the project's Plugins/ dir"; this proves ValidateAssetPath actually
			// consults that list rather than only the root/mount check.
			const FString Root = UEditorAssetLibrary::GetProjectRootAssetDirectory();
			const FString FolderPath = FString::Printf(TEXT("/%s/WritableFolderFilterTest"), *Root);
			TestTrue(TEXT("accepted before the deny-list entry exists"),
				UToolsetLibrary::ValidateAssetPath(FolderPath));

			TSharedRef<FPathPermissionList>& WritableFolders = IAssetTools::Get().GetWritableFolderPermissionList();
			const FName TestOwner = TEXT("ToolsetLibraryValidateAssetPathWritableFolderTest");
			WritableFolders->AddDenyListItem(TestOwner, FolderPath);
			ON_SCOPE_EXIT
			{
				WritableFolders->UnregisterOwner(TestOwner);
			};

			FToolCallExceptionHandler ExceptionHandler;
			bool bAccepted = true;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				bAccepted = UToolsetLibrary::ValidateAssetPath(FolderPath);
			});
			TestFalse(TEXT("rejected"), bAccepted);
			TestNotEqual(TEXT("Raised error"), *ExceptionHandler.GetException(), TEXT(""));
		});
	});

	Describe(TEXT("IsPathVisible"), [this]()
	{
		It(TEXT("returns true for a path with no visibility restrictions."), [this]()
		{
			const FString Root = UEditorAssetLibrary::GetProjectRootAssetDirectory();
			TestTrue(TEXT("visible"),
				UToolsetLibrary::IsPathVisible(FString::Printf(TEXT("/%s/SomeFolder"), *Root)));
		});

		It(TEXT("falls back to the folder-visibility permission list when no asset exists at the path."),
			[this]()
		{
			// No asset lives at this path, so IsPathVisible can't consult the class-level check
			// IAssetTools::IsAssetVisible applies to a real FAssetData - proving it falls back to
			// the same folder-level check ValidateAssetPath's writable counterpart uses.
			const FString Root = UEditorAssetLibrary::GetProjectRootAssetDirectory();
			const FString FolderPath = FString::Printf(TEXT("/%s/VisibilityFilterTest"), *Root);
			TestTrue(TEXT("visible before the deny-list entry exists"),
				UToolsetLibrary::IsPathVisible(FolderPath));

			TSharedRef<FPathPermissionList>& FolderPermissions = IAssetTools::Get().GetFolderPermissionList();
			const FName TestOwner = TEXT("ToolsetLibraryIsPathVisibleFolderTest");
			FolderPermissions->AddDenyListItem(TestOwner, FolderPath);
			ON_SCOPE_EXIT
			{
				FolderPermissions->UnregisterOwner(TestOwner);
			};

			TestFalse(TEXT("hidden"), UToolsetLibrary::IsPathVisible(FolderPath));
		});

		It(TEXT("resolves a full object path to its package for the asset-level visibility check."),
			[this]()
		{
			// GetAssetsByPackageName only matches an exact package name, so a full object path
			// ("Package.Object") must be reduced to its package before the lookup. Denying the
			// asset's own PackagePath (read back from the registry, not hand-built) proves
			// IsPathVisible actually found it via the object path.
			UBlueprint* TestBlueprint = CreateTransientTestBlueprint(TEXT("ToolsetLibraryIsPathVisibleObjectPathTest"));
			const FString ObjectPath = TestBlueprint->GetPathName();

			FAssetRegistryModule& AssetRegistryModule =
				FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
			FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
			if (!TestTrue(TEXT("asset registered"), AssetData.IsValid()))
			{
				return;
			}

			TestTrue(TEXT("visible before the deny-list entry exists"), UToolsetLibrary::IsPathVisible(ObjectPath));

			TSharedRef<FPathPermissionList>& FolderPermissions = IAssetTools::Get().GetFolderPermissionList();
			const FName TestOwner = TEXT("ToolsetLibraryIsPathVisibleObjectPathTest");
			FolderPermissions->AddDenyListItem(TestOwner, AssetData.PackagePath.ToString());
			ON_SCOPE_EXIT
			{
				FolderPermissions->UnregisterOwner(TestOwner);
			};

			TestFalse(TEXT("hidden once its resolved package's folder is denied, even passed as an object path"),
				UToolsetLibrary::IsPathVisible(ObjectPath));
		});
	});

	Describe(TEXT("IsPathWritable"), [this]()
	{
		It(TEXT("returns true for a path with no writable-folder restrictions."), [this]()
		{
			const FString Root = UEditorAssetLibrary::GetProjectRootAssetDirectory();
			TestTrue(TEXT("writable"),
				UToolsetLibrary::IsPathWritable(FString::Printf(TEXT("/%s/SomeFolder"), *Root)));
		});

		It(TEXT("returns false, without raising, when the writable-folder permission list denies the path."),
			[this]()
		{
			const FString Root = UEditorAssetLibrary::GetProjectRootAssetDirectory();
			const FString FolderPath = FString::Printf(TEXT("/%s/IsPathWritableFilterTest"), *Root);
			TestTrue(TEXT("writable before the deny-list entry exists"),
				UToolsetLibrary::IsPathWritable(FolderPath));

			TSharedRef<FPathPermissionList>& WritableFolders = IAssetTools::Get().GetWritableFolderPermissionList();
			const FName TestOwner = TEXT("ToolsetLibraryIsPathWritableTest");
			WritableFolders->AddDenyListItem(TestOwner, FolderPath);
			ON_SCOPE_EXIT
			{
				WritableFolders->UnregisterOwner(TestOwner);
			};

			TestFalse(TEXT("not writable"), UToolsetLibrary::IsPathWritable(FolderPath));
		});
	});

	Describe(TEXT("CanAssetReferenceAsset"), [this]()
	{
		It(TEXT("returns false when either asset does not exist."), [this]()
		{
			UBlueprint* TestBlueprint = CreateTransientTestBlueprint(TEXT("ToolsetLibraryCanReferenceMissingTest"));
			const FString ExistingPath = TestBlueprint->GetPathName();
			const FString MissingPath = TEXT("/Game/ToolsetLibraryCanReferenceMissingTest.DoesNotExist");

			TestFalse(TEXT("rejected: referencing asset missing"),
				UToolsetLibrary::CanAssetReferenceAsset(MissingPath, ExistingPath));
			TestFalse(TEXT("rejected: referenced asset missing"),
				UToolsetLibrary::CanAssetReferenceAsset(ExistingPath, MissingPath));
		});

		It(TEXT("allows the reference when both assets exist and no filter is registered."), [this]()
		{
			// This project may already have its own reference filter registered (e.g. a
			// domain-restriction plugin), so temporarily clear it to test CanAssetReferenceAsset's
			// own "no filter bound" passthrough in isolation, rather than that plugin's policy.
			UEditorEngine::FOnMakeAssetReferenceFilter& FilterDelegate = GEditor->OnMakeAssetReferenceFilter();
			const UEditorEngine::FOnMakeAssetReferenceFilter SavedDelegate = FilterDelegate;
			FilterDelegate.Unbind();
			ON_SCOPE_EXIT
			{
				FilterDelegate = SavedDelegate;
			};

			// Distinct packages, unlike CreateTransientTestBlueprint's shared transient package,
			// so each GetAssetsByPackageName lookup resolves to exactly one, known asset.
			UDataAssetFactory* Factory = NewObject<UDataAssetFactory>();
			UObject* ReferencingAsset = IAssetTools::Get().CreateAsset(
				TEXT("ToolsetLibraryCanReferenceFromTest"), TEXT("/Game"), UMeshDeformerCollection::StaticClass(), Factory);
			UObject* ReferencedAsset = IAssetTools::Get().CreateAsset(
				TEXT("ToolsetLibraryCanReferenceToTest"), TEXT("/Game"), UMeshDeformerCollection::StaticClass(), Factory);
			ON_SCOPE_EXIT
			{
				UEditorAssetLibrary::DeleteLoadedAsset(ReferencingAsset);
				UEditorAssetLibrary::DeleteLoadedAsset(ReferencedAsset);
			};

			TestTrue(TEXT("allowed"),
				UToolsetLibrary::CanAssetReferenceAsset(
					ReferencingAsset->GetPathName(), ReferencedAsset->GetPathName()));
		});
	});

	Describe(TEXT("GetAssetContentRoots visibility filter"), [this]()
	{
		It(TEXT("excludes a root hidden by the folder-visibility permission list only when requested."),
			[this]()
		{
			const FString Root = FString::Printf(TEXT("/%s/"), *UEditorAssetLibrary::GetProjectRootAssetDirectory());
			TestTrue(TEXT("included by default"), UToolsetLibrary::GetAssetContentRoots().Contains(Root));

			TSharedRef<FPathPermissionList>& FolderPermissions = IAssetTools::Get().GetFolderPermissionList();
			const FName TestOwner = TEXT("ToolsetLibraryGetAssetContentRootsVisibilityTest");
			FolderPermissions->AddDenyListItem(TestOwner, Root);
			ON_SCOPE_EXIT
			{
				FolderPermissions->UnregisterOwner(TestOwner);
			};

			TestTrue(TEXT("still included without the visibility requirement"),
				UToolsetLibrary::GetAssetContentRoots().Contains(Root));
			TestFalse(TEXT("excluded when visibility is required"),
				UToolsetLibrary::GetAssetContentRoots(/*bRequireVisible=*/true).Contains(Root));
		});
	});
}


BEGIN_DEFINE_SPEC(
	FToolsetLibraryUndoTransactionSpec,
	"AIAssistant.ToolsetRegistry.ToolsetLibrary.UndoTransaction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	UToolsetJsonTestObject* TestObject = nullptr;

	// Reset the global transaction buffer so each test starts without prior
	// undo entries leaking in from other tests.
	void ResetTransactions()
	{
		if (GEditor && GEditor->Trans)
		{
			GEditor->Trans->Reset(
				NSLOCTEXT(
					"FToolsetLibraryUndoTransactionSpec",
					"ResetReason",
					"Test setup"));
		}
	}

	// Begin/end a single transaction that toggles TestObject->VisibleProperty,
	// committing it to the global undo stack.
	void RecordToggleTransaction()
	{
		GEditor->BeginTransaction(
			TEXT("FToolsetLibraryUndoTransactionSpec"),
			NSLOCTEXT(
				"FToolsetLibraryUndoTransactionSpec",
				"ToggleTransactionTitle",
				"Toggle VisibleProperty"),
			TestObject);
		TestObject->Modify();
		TestObject->VisibleProperty = !TestObject->VisibleProperty;
		GEditor->EndTransaction();
	}

END_DEFINE_SPEC(FToolsetLibraryUndoTransactionSpec)

void FToolsetLibraryUndoTransactionSpec::Define()
{
	if (!GEditor)
	{
		AddInfo(TEXT("Test skipped: No GEditor available."));
		return;
	}

	BeforeEach([this]
	{
		ResetTransactions();
		TestObject = NewObject<UToolsetJsonTestObject>(
			GetTransientPackage(),
			NAME_None,
			RF_Transient | RF_Transactional);
		TestObject->AddToRoot();
	});

	AfterEach([this]
	{
		if (TestObject)
		{
			TestObject->RemoveFromRoot();
			TestObject = nullptr;
		}
		ResetTransactions();
	});

	Describe("with no committed transaction on the stack", [this]
	{
		It("returns false and leaves the object unchanged", [this]
		{
			TestObject->VisibleProperty = true;
			const bool bUndone = UToolsetLibrary::UndoTransaction();
			TestFalse(TEXT("UndoTransaction return value"), bUndone);
			TestTrue(TEXT("VisibleProperty unchanged"), TestObject->VisibleProperty);
		});
	});

	Describe("with a committed transaction modifying an object", [this]
	{
		It("reverts the modification and returns true", [this]
		{
			RecordToggleTransaction();
			TestTrue(TEXT("VisibleProperty after transaction"), TestObject->VisibleProperty);

			const bool bUndone = UToolsetLibrary::UndoTransaction();

			TestTrue(TEXT("UndoTransaction return value"), bUndone);
			TestFalse(TEXT("VisibleProperty reverted"), TestObject->VisibleProperty);
		});

		It("with bCanRedo=false removes the transaction from the buffer", [this]
		{
			RecordToggleTransaction();
			const int32 QueueLengthBefore = GEditor->Trans->GetQueueLength();
			TestEqual(TEXT("Transaction is on the queue"), QueueLengthBefore, 1);

			UToolsetLibrary::UndoTransaction(/*bCanRedo=*/false);

			// With bCanRedo=false the transaction is popped off the queue
			// entirely so the user has no zombie redo entry to deal with.
			TestEqual(
				TEXT("Queue length after rollback"),
				GEditor->Trans->GetQueueLength(), 0);
		});

		It("with bCanRedo=true keeps the transaction available for redo", [this]
		{
			RecordToggleTransaction();

			UToolsetLibrary::UndoTransaction(/*bCanRedo=*/true);

			TestFalse(TEXT("VisibleProperty reverted"), TestObject->VisibleProperty);
			TestEqual(
				TEXT("Queue length unchanged"),
				GEditor->Trans->GetQueueLength(), 1);
			TestEqual(
				TEXT("Undo count incremented"),
				GEditor->Trans->GetUndoCount(), 1);
		});
	});

	Describe("GetActiveUndoCount", [this]
	{
		It("returns zero on an empty stack", [this]
		{
			TestEqual(
				TEXT("Active undo count when stack is empty"),
				UToolsetLibrary::GetActiveUndoCount(), 0);
		});

		It("returns the count of committed entries above the redo split", [this]
		{
			RecordToggleTransaction();
			TestEqual(
				TEXT("After one commit"),
				UToolsetLibrary::GetActiveUndoCount(), 1);

			RecordToggleTransaction();
			TestEqual(
				TEXT("After two commits"),
				UToolsetLibrary::GetActiveUndoCount(), 2);
		});

		It("excludes entries that have been moved into the redo half", [this]
		{
			RecordToggleTransaction();
			UToolsetLibrary::UndoTransaction(/*bCanRedo=*/true);

			// The entry is still on the queue (length 1) but sits in the
			// redo half (undo count 1); active count is the difference.
			TestEqual(
				TEXT("Active undo count after one undo with redo retained"),
				UToolsetLibrary::GetActiveUndoCount(), 0);
		});

		It("does not change when a begin/end pair makes no modifications", [this]
		{
			RecordToggleTransaction();
			const int32 Before = UToolsetLibrary::GetActiveUndoCount();

			// Open and close a transaction without modifying any UObjects.
			// UTransBuffer::End drops the transient record from the buffer,
			// so the active count must stay put.
			GEditor->BeginTransaction(
				TEXT("FToolsetLibraryUndoTransactionSpec"),
				NSLOCTEXT(
					"FToolsetLibraryUndoTransactionSpec",
					"EmptyTransactionTitle",
					"Empty transaction"),
				nullptr);
			GEditor->EndTransaction();

			TestEqual(
				TEXT("Active undo count unchanged after empty begin/end"),
				UToolsetLibrary::GetActiveUndoCount(), Before);
		});
	});

}

#endif
