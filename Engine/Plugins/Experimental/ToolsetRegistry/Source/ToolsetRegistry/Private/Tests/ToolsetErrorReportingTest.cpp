// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ToolsetRegistry/ToolsetErrorReporting.h"
#include "Tests/ToolsetJsonTest.h"
#include "UObject/UnrealType.h"
#include "Dom/JsonValue.h"
#include "Dom/JsonObject.h"
#if WITH_EDITOR
#include "PropertyPermissionList.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FToolsetErrorReportingSpec, "AIAssistant.ToolsetRegistry.ToolsetErrorReportingSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolsetErrorReportingSpec)

void FToolsetErrorReportingSpec::Define()
{
	using namespace UE::ToolsetRegistry::Internal;

	Describe(TEXT("TOptionSummarizer"), [this]()
	{
		It(TEXT("lists every item closest-first when at or below the threshold"), [this]()
		{
			// Input deliberately out of order; "color" (edit distance 1 from "colour") must sort
			// ahead of "size", and no truncation suffix appears below the threshold.
			FStringSimilaritySummarizer Summarizer(TEXT("colour"));
			TArray<FString> Items = {TEXT("size"), TEXT("color")};
			const FString Out = Summarizer.Summarize(Items, TEXT("call list_x"), /*Threshold*/10, /*Show*/5);
			TestEqual(TEXT("output"), Out, TEXT("color, size"));
		});

		It(TEXT("truncates above the threshold, closest-first, with the how-to-list hint"), [this]()
		{
			// Edit distances to "a" are 1..6 and all distinct, forcing a unique closest-first order
			// regardless of the (unstable) sort and the shuffled input.
			FStringSimilaritySummarizer Summarizer(TEXT("a"));
			TArray<FString> Items = {TEXT("xxxxxx"), TEXT("xxx"), TEXT("x"), TEXT("xxxxx"), TEXT("xx"), TEXT("xxxx")};
			const FString Out = Summarizer.Summarize(Items, TEXT("call list_x"), /*Threshold*/3, /*Show*/2);
			TestEqual(TEXT("output"), Out, TEXT("x, xx (+4 more; call list_x)"));
		});
	});

	Describe(TEXT("BuildExemplarJson"), [this]()
	{
		It(TEXT("emits a one-element array for an array-of-structs property"), [this]()
		{
			FProperty* Prop = FindFProperty<FProperty>(UToolsetContainerTestObject::StaticClass(), TEXT("OuterArray"));
			TestNotNull(TEXT("found OuterArray"), Prop);
			const TSharedPtr<FJsonValue> Exemplar = BuildExemplarJson(Prop);
			TestTrue(TEXT("valid"), Exemplar.IsValid());
			const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
			TestTrue(TEXT("is array"), Exemplar.IsValid() && Exemplar->TryGetArray(Arr));
			TestEqual(TEXT("one element"), Arr ? Arr->Num() : 0, 1);
			const TSharedPtr<FJsonObject>* ElemObj = nullptr;
			TestTrue(TEXT("element is an object with the struct's field"),
				Arr && Arr->Num() == 1 && (*Arr)[0]->TryGetObject(ElemObj) && (*ElemObj)->HasField(TEXT("innerItems")));
		});

		It(TEXT("emits an object for a scalar struct property"), [this]()
		{
			FProperty* Prop = FindFProperty<FProperty>(UToolsetContainerTestObject::StaticClass(), TEXT("StructProp"));
			TestNotNull(TEXT("found StructProp"), Prop);
			const TSharedPtr<FJsonValue> Exemplar = BuildExemplarJson(Prop);
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			TestTrue(TEXT("is object"), Exemplar.IsValid() && Exemplar->TryGetObject(Obj));
		});

		It(TEXT("BuildStructExemplarJson emits an object with the struct's fields"), [this]()
		{
			const TSharedPtr<FJsonValue> Exemplar = BuildStructExemplarJson(FToolsetLibraryInnerStruct::StaticStruct());
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			TestTrue(TEXT("is object"), Exemplar.IsValid() && Exemplar->TryGetObject(Obj));
			TestTrue(TEXT("has innerItems"), Exemplar.IsValid() && Exemplar->TryGetObject(Obj) && (*Obj)->HasField(TEXT("innerItems")));
		});
	});

	Describe(TEXT("CheckCanSetProperty"), [this]()
	{
		It(TEXT("allows an ungated property"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("AlwaysEditable"));
			TestFalse(TEXT("permitted"), CheckCanSetProperty(Obj, Prop).HasError());
		});

		It(TEXT("rejects via CanEditChange with a reason"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			Obj->bGateEnabled = false;
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("GatedByCanEditChange"));
			const TValueOrError<void, FString> Check = CheckCanSetProperty(Obj, Prop);
			TestTrue(TEXT("denied"), Check.HasError());
			TestTrue(TEXT("CanEditChange reason"), Check.HasError() && Check.GetError().Contains(TEXT("CanEditChange")));
		});

		It(TEXT("rejects a bool EditCondition that is false"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			Obj->bGateEnabled = false;
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("GatedByBool"));
			const TValueOrError<void, FString> Check = CheckCanSetProperty(Obj, Prop);
			TestTrue(TEXT("denied"), Check.HasError());
			TestTrue(TEXT("EditCondition reason"), Check.HasError() && Check.GetError().Contains(TEXT("EditCondition")));
		});

		It(TEXT("allows a bool EditCondition that is true"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			Obj->bGateEnabled = true;
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("GatedByBool"));
			TestFalse(TEXT("permitted"), CheckCanSetProperty(Obj, Prop).HasError());
		});

		It(TEXT("rejects an enum EditCondition that is false and allows when true"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("GatedByEnum"));
			Obj->Mode = EToolsetEditCondMode::Off;
			TestTrue(TEXT("denied when Off"), CheckCanSetProperty(Obj, Prop).HasError());
			Obj->Mode = EToolsetEditCondMode::On;
			TestFalse(TEXT("permitted when On"), CheckCanSetProperty(Obj, Prop).HasError());
		});

		It(TEXT("reports a read-only property"), [this]()
		{
			UToolsetJsonTestObject* Obj = NewObject<UToolsetJsonTestObject>();
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("ReadOnlyProperty"));
			const TValueOrError<void, FString> Check = CheckCanSetProperty(Obj, Prop);
			TestTrue(TEXT("denied"), Check.HasError());
			TestTrue(TEXT("read-only reason"), Check.HasError() && Check.GetError().Contains(TEXT("read-only")));
		});

		It(TEXT("reports an access-protected property"), [this]()
		{
			UToolsetJsonTestObject* Obj = NewObject<UToolsetJsonTestObject>();
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("HiddenProperty"));
			const TValueOrError<void, FString> Check = CheckCanSetProperty(Obj, Prop);
			TestTrue(TEXT("denied"), Check.HasError());
			TestTrue(TEXT("access-protected reason"), Check.HasError() && Check.GetError().Contains(TEXT("Blueprint or editor access")));
		});

		It(TEXT("reports a template-only property edited on a template (CDO)"), [this]()
		{
			// EditInstanceOnly -> CPF_DisableEditOnTemplate; the CDO is a template, so it is rejected.
			UToolsetJsonTestObject* Cdo = GetMutableDefault<UToolsetJsonTestObject>();
			FProperty* Prop = FindFProperty<FProperty>(Cdo->GetClass(), TEXT("InstanceOnlyProperty"));
			const TValueOrError<void, FString> Check = CheckCanSetProperty(Cdo, Prop);
			TestTrue(TEXT("denied"), Check.HasError());
			TestTrue(TEXT("templates reason"), Check.HasError() && Check.GetError().Contains(TEXT("templates")));
		});

		It(TEXT("reports a defaults-only property edited on an instance"), [this]()
		{
			// EditDefaultsOnly -> CPF_DisableEditOnInstance; a spawned instance is not a template.
			UToolsetJsonTestObject* Obj = NewObject<UToolsetJsonTestObject>();
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("DefaultsOnlyProperty"));
			const TValueOrError<void, FString> Check = CheckCanSetProperty(Obj, Prop);
			TestTrue(TEXT("denied"), Check.HasError());
			TestTrue(TEXT("instances reason"), Check.HasError() && Check.GetError().Contains(TEXT("instances")));
		});

#if WITH_EDITOR
		It(TEXT("denies a property filtered out by the property editor permission list"), [this]()
		{
			UToolsetEditCondTestObject* Obj = NewObject<UToolsetEditCondTestObject>();
			FProperty* Prop = FindFProperty<FProperty>(Obj->GetClass(), TEXT("AlwaysEditable"));

			// Restore the process-global permission list on every exit path, and save the enable predicate
			// rather than a bool - SetEnabled(bool) replaces the predicate with a constant, so a bool
			// round-trip would silently drop a dynamic one.
			FPropertyEditorPermissionList& List = FPropertyEditorPermissionList::Get();
			const FDelegateEnablePathFilter SavedEnable = List.DelegateEnablePathFilter();
			const FName TestOwner = TEXT("ToolsetErrorReportingTest");
			ON_SCOPE_EXIT
			{
				List.UnregisterOwner(TestOwner);
				List.SetEnabled(SavedEnable, false);
				List.ClearCache();
			};
			List.AddToAllowList(Obj->GetClass(), FName(TEXT("__NoSuchProperty__")), TestOwner);
			List.SetEnabled(true, false);
			List.ClearCache();

			const TValueOrError<void, FString> Check = CheckCanSetProperty(Obj, Prop);
			TestTrue(TEXT("denied"), Check.HasError());
			TestTrue(TEXT("permission-list reason"),
				Check.HasError() && Check.GetError().Contains(TEXT("allow-list")));
		});
#endif
	});
}

#endif
