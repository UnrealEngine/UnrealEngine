// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UPartialSerializationTestPartials.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "Misc/ScopeExit.h"

// Some build targets aren't configured to support UPS in low-level test runs and will assert at runtime.
extern bool CanUseUnversionedPropertySerialization(const ITargetPlatform* Target);

namespace UE::PartialSerializationTests
{
	enum class EFormat
	{
		Tagged,
		Unversioned,
	};

	static const char* FormatName(EFormat Format)
	{
		return Format == EFormat::Tagged ? "Tagged" : "Unversioned";
	}

	static TArray<EFormat, TInlineAllocator<2>> GetFormats()
	{
		TArray<EFormat, TInlineAllocator<2>> Formats = { EFormat::Tagged };
		if (CanUseUnversionedPropertySerialization(nullptr))
		{
			Formats.Add(EFormat::Unversioned);
		}
		return Formats;
	}

	// Serializes the properties of Obj against Defaults like UObject::SerializeScriptProperties does, which passes the super class
	// as DefaultsStruct when Obj is a CDO
	static void SerializeProperties(FArchive& InnerAr, UObject* Obj, UStruct* DefaultsStruct, UObject* Defaults, EFormat Format, bool bFilterEditorOnly)
	{
		FObjectAndNameAsStringProxyArchive Ar(InnerAr, /*bInLoadIfFindFails =*/ false);
		// Set on the proxy, as the FArchiveState copy constructor doesn't copy the editor-only filter. Persistent like package saves, which skip transient properties
		Ar.SetIsPersistent(true);
		Ar.SetUseUnversionedPropertySerialization(Format == EFormat::Unversioned);
		Ar.SetFilterEditorOnly(bFilterEditorOnly);
		FStructuredArchiveFromArchive Adapter(Ar);
		Obj->GetClass()->SerializeTaggedProperties(Adapter.GetSlot(), (uint8*)Obj, DefaultsStruct, (uint8*)Defaults);
	}

	static TArray<uint8> SaveProperties(UObject* Obj, UStruct* DefaultsStruct, UObject* Defaults, EFormat Format = EFormat::Tagged, bool bFilterEditorOnly = false)
	{
		TArray<uint8> Data;
		FMemoryWriter Writer(Data);
		SerializeProperties(Writer, Obj, DefaultsStruct, Defaults, Format, bFilterEditorOnly);
		return Data;
	}

	static void LoadProperties(UObject* Obj, UStruct* DefaultsStruct, UObject* Defaults, const TArray<uint8>& Data, EFormat Format = EFormat::Tagged, bool bFilterEditorOnly = false)
	{
		FMemoryReader Reader(Data);
		SerializeProperties(Reader, Obj, DefaultsStruct, Defaults, Format, bFilterEditorOnly);
	}

	static TArray<uint8> SaveAgainstClassDefaults(UObject* Obj, EFormat Format = EFormat::Tagged, bool bFilterEditorOnly = false)
	{
		UClass* Class = Obj->GetClass();
		return SaveProperties(Obj, Class, Class->GetDefaultObject(), Format, bFilterEditorOnly);
	}

	static void LoadAgainstClassDefaults(UObject* Obj, const TArray<uint8>& Data, EFormat Format = EFormat::Tagged, bool bFilterEditorOnly = false)
	{
		UClass* Class = Obj->GetClass();
		LoadProperties(Obj, Class, Class->GetDefaultObject(), Data, Format, bFilterEditorOnly);
	}

	static FPartialSerializationTestPartial& GetTestPartial(UObject* Obj)
	{
		return CastChecked<UPartialSerializationOwnerObject>(Obj)->GetPartial<FPartialSerializationTestPartial>();
	}

	static FPartialSerializationTestEntry MakeEntry(FName Name, TArray<int32> Values, TMap<FName, float> Weights, UObject* Object = nullptr)
	{
		FPartialSerializationTestEntry Entry;
		Entry.Name = Name;
		Entry.Values = MoveTemp(Values);
		Entry.Weights = MoveTemp(Weights);
		Entry.Object = Object;
		return Entry;
	}

	// Builds and links a class the way the Blueprint compiler does, like NewRuntimeSubclass in UPartialTests.cpp
	static UClass* NewRuntimeSubclass(UClass* SuperClass, FName PropertyName)
	{
		UClass* NewClass = NewObject<UClass>(GetTransientPackage(), NAME_None, RF_Public | RF_Transient);
		NewClass->ClassFlags |= (SuperClass->ClassFlags & CLASS_ScriptInherit) | CLASS_CompiledFromBlueprint;
		NewClass->ClassCastFlags |= SuperClass->ClassCastFlags;
		NewClass->AddCppProperty(new FIntProperty(NewClass, PropertyName));
		NewClass->SetSuperStruct(SuperClass);
		NewClass->Bind();
		NewClass->StaticLink(/*bRelinkExistingProperties =*/ true);
		NewClass->AssembleReferenceTokenStream();
		NewClass->AddToRoot();
		return NewClass;
	}
}

// ============================================================================
// Arrays of structs that have containers and object references of their own
// ============================================================================

TEST_CASE("Partials StructArrayProperties", "[CoreUObject][Serialization][Partials]")
{
	using namespace UE::PartialSerializationTests;

	CollectGarbage(RF_NoFlags);

	SECTION("Arrays of structs with containers and object references round trip")
	{
		UObject* Referenced = NewObject<UPartialSerializationOwnerObject>();
		UObject* Obj = NewObject<UPartialSerializationOwnerObject>();
		GetTestPartial(Obj).Entries =
		{
			MakeEntry(TEXT("First"), { 1, 2, 3 }, { { FName(TEXT("A")), 0.5f } }, Referenced),
			MakeEntry(TEXT("Second"), {}, { { FName(TEXT("B")), 1.0f }, { FName(TEXT("C")), 2.0f } }),
		};

		for (EFormat Format : GetFormats())
		{
			INFO(FormatName(Format));
			UObject* Loaded = NewObject<UPartialSerializationOwnerObject>();
			LoadAgainstClassDefaults(Loaded, SaveAgainstClassDefaults(Obj, Format), Format);

			const TArray<FPartialSerializationTestEntry>& Entries = GetTestPartial(Loaded).Entries;
			REQUIRE(Entries.Num() == 2);
			CHECK(Entries[0].Name == FName(TEXT("First")));
			CHECK(Entries[0].Values == TArray<int32>({ 1, 2, 3 }));
			CHECK(Entries[0].Weights.Num() == 1);
			CHECK(Entries[0].Weights.FindRef(FName(TEXT("A"))) == 0.5f);
			CHECK(Entries[0].Object == Referenced);
			CHECK(Entries[1].Name == FName(TEXT("Second")));
			CHECK(Entries[1].Values.IsEmpty());
			CHECK(Entries[1].Weights.Num() == 2);
			CHECK(Entries[1].Weights.FindRef(FName(TEXT("B"))) == 1.0f);
			CHECK(Entries[1].Weights.FindRef(FName(TEXT("C"))) == 2.0f);
			CHECK(Entries[1].Object == nullptr);
		}
	}

	SECTION("GC reaches objects referenced from structs in an array of a partial")
	{
		UObject* Obj = NewObject<UPartialSerializationOwnerObject>();
		Obj->AddToRoot();
		ON_SCOPE_EXIT
		{
			Obj->RemoveFromRoot();
		};

		TWeakObjectPtr<UObject> WeakReferenced = NewObject<UPartialSerializationOwnerObject>();
		TArray<FPartialSerializationTestEntry>& Entries = GetTestPartial(Obj).Entries;
		Entries.Add(MakeEntry(TEXT("First"), {}, {}));
		Entries.Add(MakeEntry(TEXT("Second"), { 1 }, {}, WeakReferenced.Get()));

		// Only the partial's array keeps it alive
		CollectGarbage(RF_NoFlags);
		CHECK(WeakReferenced.IsValid());
		REQUIRE(Entries.Num() == 2);
		CHECK(Entries[1].Object == WeakReferenced.Get());

		Entries[1].Object = nullptr;
		CollectGarbage(RF_NoFlags);
		CHECK(!WeakReferenced.IsValid());
	}
}

// ============================================================================
// Transient object references - reachable by GC but never saved
// ============================================================================

TEST_CASE("Partials TransientProperty", "[CoreUObject][Serialization][Partials]")
{
	using namespace UE::PartialSerializationTests;

	CollectGarbage(RF_NoFlags);

	FProperty* TransientProp = UPartialSerializationOwnerObject::StaticClass()->FindPropertyByName(FName(TEXT("TransientObject")));
	REQUIRE(TransientProp != nullptr);
	CHECK(TransientProp->HasAnyPropertyFlags(CPF_Transient));

	SECTION("Transient object references in partials keep their objects alive")
	{
		UObject* Obj = NewObject<UPartialSerializationOwnerObject>();
		Obj->AddToRoot();
		ON_SCOPE_EXIT
		{
			Obj->RemoveFromRoot();
		};

		FPartialSerializationTestPartial& Partial = GetTestPartial(Obj);
		TWeakObjectPtr<UObject> WeakReferenced = NewObject<UPartialSerializationOwnerObject>();
		Partial.TransientObject = WeakReferenced.Get();

		CollectGarbage(RF_NoFlags);
		CHECK(WeakReferenced.IsValid());
		CHECK(Partial.TransientObject == WeakReferenced.Get());

		Partial.TransientObject = nullptr;
		CollectGarbage(RF_NoFlags);
		CHECK(!WeakReferenced.IsValid());
	}

	SECTION("Transient properties in partials aren't saved")
	{
		UObject* Obj = NewObject<UPartialSerializationOwnerObject>();
		FPartialSerializationTestPartial& Partial = GetTestPartial(Obj);
		Partial.TransientObject = NewObject<UPartialSerializationOwnerObject>();
		Partial.PartialValue = 11;
		UObject* Sentinel = NewObject<UPartialSerializationOwnerObject>();

		for (EFormat Format : GetFormats())
		{
			INFO(FormatName(Format));
			UObject* Loaded = NewObject<UPartialSerializationOwnerObject>();
			FPartialSerializationTestPartial& LoadedPartial = GetTestPartial(Loaded);
			LoadedPartial.TransientObject = Sentinel;
			LoadAgainstClassDefaults(Loaded, SaveAgainstClassDefaults(Obj, Format), Format);

			CHECK(LoadedPartial.TransientObject == Sentinel);
			CHECK(LoadedPartial.PartialValue == 11);
		}
	}
}

// ============================================================================
// Editor-only properties - skipped when saving with the editor-only filter, as cooking does
// ============================================================================

#if WITH_EDITORONLY_DATA
TEST_CASE("Partials EditorOnlyProperty", "[CoreUObject][Serialization][Partials]")
{
	using namespace UE::PartialSerializationTests;

	FProperty* EditorOnlyProp = UPartialSerializationOwnerObject::StaticClass()->FindPropertyByName(FName(TEXT("EditorOnlyValue")));
	REQUIRE(EditorOnlyProp != nullptr);
	CHECK(EditorOnlyProp->IsEditorOnlyProperty());

	UObject* Obj = NewObject<UPartialSerializationOwnerObject>();
	FPartialSerializationTestPartial& Partial = GetTestPartial(Obj);
	Partial.EditorOnlyValue = 70;
	Partial.ValueAfterEditorOnly = 90;

	// Loads into an object whose editor-only value shows whether the data had it
	auto LoadWithSentinel = [](const TArray<uint8>& Data, EFormat Format, bool bFilterEditorOnly) -> FPartialSerializationTestPartial&
	{
		UObject* Loaded = NewObject<UPartialSerializationOwnerObject>();
		FPartialSerializationTestPartial& LoadedPartial = GetTestPartial(Loaded);
		LoadedPartial.EditorOnlyValue = -1;
		LoadAgainstClassDefaults(Loaded, Data, Format, bFilterEditorOnly);
		return LoadedPartial;
	};

	SECTION("Editor-only properties in partials are saved without the filter")
	{
		for (EFormat Format : GetFormats())
		{
			INFO(FormatName(Format));
			FPartialSerializationTestPartial& LoadedPartial = LoadWithSentinel(SaveAgainstClassDefaults(Obj, Format), Format, false);
			CHECK(LoadedPartial.EditorOnlyValue == 70);
			CHECK(LoadedPartial.ValueAfterEditorOnly == 90);
		}
	}

	SECTION("The editor-only filter skips editor-only properties in partials")
	{
		// Tagged data is loaded without the filter, so the editor-only value would be read if it had been saved
		FPartialSerializationTestPartial& TaggedPartial = LoadWithSentinel(SaveAgainstClassDefaults(Obj, EFormat::Tagged, true), EFormat::Tagged, false);
		CHECK(TaggedPartial.EditorOnlyValue == -1);
		CHECK(TaggedPartial.ValueAfterEditorOnly == 90);

		// Unversioned data has no names, so like cooked data it's loaded with the filter it was saved with
		if (CanUseUnversionedPropertySerialization(nullptr))
		{
			FPartialSerializationTestPartial& UnversionedPartial = LoadWithSentinel(SaveAgainstClassDefaults(Obj, EFormat::Unversioned, true), EFormat::Unversioned, true);
			CHECK(UnversionedPartial.EditorOnlyValue == -1);
			CHECK(UnversionedPartial.ValueAfterEditorOnly == 90);
		}
	}
}
#endif

// ============================================================================
// Classes created at runtime (e.g. Blueprint generated classes) overriding the partial defaults of their native super class
// ============================================================================

TEST_CASE("Partials RuntimeSubclass DefaultOverrides", "[CoreUObject][Serialization][Partials]")
{
	using namespace UE::PartialSerializationTests;

	CollectGarbage(RF_NoFlags);

	UClass* NativeClass = UPartialSerializationOwnerObject::StaticClass();
	UClass* RuntimeClass = NewRuntimeSubclass(NativeClass, FName(TEXT("RuntimeValue")));
	ON_SCOPE_EXIT
	{
		RuntimeClass->RemoveFromRoot();
	};
	UObject* NativeCDO = NativeClass->GetDefaultObject();
	UObject* RuntimeCDO = RuntimeClass->GetDefaultObject();

	// Override partial defaults on the CDO of the runtime class, like a Blueprint subclass does
	FPartialSerializationTestPartial& CDOPartial = GetTestPartial(RuntimeCDO);
	REQUIRE(CDOPartial.PartialValue == 5);
	REQUIRE(CDOPartial.Entries.IsEmpty());
	CDOPartial.PartialValue = 50;
	CDOPartial.Entries = { MakeEntry(TEXT("Override"), { 7 }, { { FName(TEXT("A")), 1.0f } }) };

	SECTION("The CDO of the runtime class saves the partial defaults it overrides against the CDO of its super class")
	{
		for (EFormat Format : GetFormats())
		{
			INFO(FormatName(Format));
			// Like UObject::SerializeScriptProperties, a CDO is saved against the CDO of its super class
			TArray<uint8> Data = SaveProperties(RuntimeCDO, NativeClass, NativeCDO, Format);

			UObject* Loaded = NewObject<UObject>(GetTransientPackage(), RuntimeClass);
			FPartialSerializationTestPartial& LoadedPartial = GetTestPartial(Loaded);
			LoadedPartial.Entries.Reset();
			LoadedPartial.PartialValue = -1;
			LoadedPartial.PartialString = TEXT("Sentinel");
			LoadProperties(Loaded, NativeClass, NativeCDO, Data, Format);

			CHECK(LoadedPartial.PartialValue == 50);
			REQUIRE(LoadedPartial.Entries.Num() == 1);
			CHECK(LoadedPartial.Entries[0].Name == FName(TEXT("Override")));
			CHECK(LoadedPartial.Entries[0].Values == TArray<int32>({ 7 }));
			if (Format == EFormat::Tagged)
			{
				// Tagged data only has the values that differ from the defaults
				CHECK(LoadedPartial.PartialString == TEXT("Sentinel"));
			}
		}
	}

	// Blueprint generated classes copy the native property values their CDO overrides into new instances through a custom
	// post-construction property list, which a plain UClass doesn't have. So instances are made from an archetype that has the
	// values of the CDO, which copies every property, partials at negative offsets included
	UObject* Archetype = NewObject<UObject>(GetTransientPackage(), RuntimeClass, NAME_None, RF_ArchetypeObject | RF_Public);
	GetTestPartial(Archetype) = CDOPartial;
	auto NewInstance = [RuntimeClass, Archetype]()
	{
		return NewObject<UObject>(GetTransientPackage(), RuntimeClass, NAME_None, RF_NoFlags, Archetype);
	};

	SECTION("Instances of the runtime class get the partial values of their archetype")
	{
		const FPartialSerializationTestPartial& Partial = GetTestPartial(NewInstance());
		CHECK(Partial.PartialValue == 50);
		CHECK(Partial.PartialString == TEXT("PartialDefault"));
		REQUIRE(Partial.Entries.Num() == 1);
		CHECK(Partial.Entries[0].Name == FName(TEXT("Override")));
		CHECK(Partial.Entries[0].Values == TArray<int32>({ 7 }));
		CHECK(Partial.Entries[0].Weights.FindRef(FName(TEXT("A"))) == 1.0f);
	}

	SECTION("Instances save only the partial values that differ from their archetype")
	{
		UObject* Obj = NewInstance();
		GetTestPartial(Obj).PartialString = TEXT("Instance");

		for (EFormat Format : GetFormats())
		{
			INFO(FormatName(Format));
			TArray<uint8> Data = SaveProperties(Obj, RuntimeClass, Archetype, Format);

			UObject* Loaded = NewInstance();
			FPartialSerializationTestPartial& LoadedPartial = GetTestPartial(Loaded);
			LoadedPartial.Entries.Reset();
			LoadedPartial.PartialValue = -1;
			LoadProperties(Loaded, RuntimeClass, Archetype, Data, Format);

			CHECK(LoadedPartial.PartialString == TEXT("Instance"));
			if (Format == EFormat::Tagged)
			{
				CHECK(LoadedPartial.PartialValue == -1);
				CHECK(LoadedPartial.Entries.IsEmpty());
			}
		}
	}

	SECTION("Changing a struct in an array overridden by the archetype saves the array")
	{
		UObject* Obj = NewInstance();
		TArray<FPartialSerializationTestEntry>& Entries = GetTestPartial(Obj).Entries;
		REQUIRE(Entries.Num() == 1);
		Entries[0].Values.Add(8);

		for (EFormat Format : GetFormats())
		{
			INFO(FormatName(Format));
			TArray<uint8> Data = SaveProperties(Obj, RuntimeClass, Archetype, Format);

			UObject* Loaded = NewInstance();
			FPartialSerializationTestPartial& LoadedPartial = GetTestPartial(Loaded);
			LoadedPartial.Entries.Reset();
			LoadProperties(Loaded, RuntimeClass, Archetype, Data, Format);

			REQUIRE(LoadedPartial.Entries.Num() == 1);
			CHECK(LoadedPartial.Entries[0].Name == FName(TEXT("Override")));
			CHECK(LoadedPartial.Entries[0].Values == TArray<int32>({ 7, 8 }));
			CHECK(LoadedPartial.PartialValue == 50);
		}
	}
}
