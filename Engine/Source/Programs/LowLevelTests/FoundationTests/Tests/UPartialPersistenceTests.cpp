// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Checks for the risks of moving game class members into partials that the regular partial tests don't cover:
// - player data saved by property name (SaveGame records and level saves, Config settings) must survive the move
// - the class layout changes with every partial, which cooked (unversioned) data depends on
// - plain fields tagged for the anti-cheat field shuffle must keep working inside a partial
// - Server RPCs taking structs (like the cosmetic loadout RPCs) keep their validation and net checksum when they move

#include "TestHarness.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/CoreNet.h"
#include "UObject/CoreRedirects.h"
#include "UPartialPersistenceTestPartials.h"
#include "Misc/ConfigCacheIni.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "Misc/ScopeExit.h"

// Some build targets aren't configured to support UPS in low-level test runs and will assert at runtime.
extern bool CanUseUnversionedPropertySerialization(const ITargetPlatform* Target);

namespace UE::PartialPersistenceTests
{
	// Saves Obj the way SaveGame records and level saves do: a SaveGame archive by name through UObject::Serialize
	static TArray<uint8> SaveForSaveGame(UObject* Obj)
	{
		TArray<uint8> Data;
		FMemoryWriter Writer(Data, /*bIsPersistent =*/ true);
		FObjectAndNameAsStringProxyArchive Ar(Writer, /*bInLoadIfFindFails =*/ false);
		Ar.ArIsSaveGame = true;
		Obj->Serialize(Ar);
		return Data;
	}

	static void LoadForSaveGame(UObject* Obj, const TArray<uint8>& Data)
	{
		FMemoryReader Reader(Data, /*bIsPersistent =*/ true);
		FObjectAndNameAsStringProxyArchive Ar(Reader, /*bInLoadIfFindFails =*/ false);
		Ar.ArIsSaveGame = true;
		Obj->Serialize(Ar);
	}

	static void SerializeAgainstClassDefaults(FArchive& InnerAr, UObject* Obj, bool bUnversioned)
	{
		FObjectAndNameAsStringProxyArchive Ar(InnerAr, /*bInLoadIfFindFails =*/ false);
		Ar.SetIsPersistent(true);
		Ar.SetUseUnversionedPropertySerialization(bUnversioned);
		FStructuredArchiveFromArchive Adapter(Ar);
		UClass* Class = Obj->GetClass();
		Class->SerializeTaggedProperties(Adapter.GetSlot(), (uint8*)Obj, Class, (uint8*)Class->GetDefaultObject());
	}

	static TArray<uint8> SaveProperties(UObject* Obj, bool bUnversioned)
	{
		TArray<uint8> Data;
		FMemoryWriter Writer(Data);
		SerializeAgainstClassDefaults(Writer, Obj, bUnversioned);
		return Data;
	}

	static void LoadProperties(UObject* Obj, const TArray<uint8>& Data, bool bUnversioned)
	{
		FMemoryReader Reader(Data);
		SerializeAgainstClassDefaults(Reader, Obj, bUnversioned);
	}

	// The order serialization walks the properties in, which is the order of the schema of unversioned data
	static TArray<FName> GetSerializedPropertyOrder(const UClass* Class)
	{
		TArray<FName> Names;
		for (FProperty* Property = Class->PropertyLink; Property; Property = Property->PropertyLinkNext)
		{
			Names.Add(Property->GetFName());
		}
		return Names;
	}

	static int32 GetIntProperty(UObject* Obj, FName Name)
	{
		FIntProperty* Property = CastFieldChecked<FIntProperty>(Obj->GetClass()->FindPropertyByName(Name));
		return Property->GetPropertyValue_InContainer(Obj);
	}

	static void SetIntProperty(UObject* Obj, FName Name, int32 Value)
	{
		FIntProperty* Property = CastFieldChecked<FIntProperty>(Obj->GetClass()->FindPropertyByName(Name));
		Property->SetPropertyValue_InContainer(Obj, Value);
	}

	static bool RangesOverlap(const void* A, SIZE_T SizeA, const void* B, SIZE_T SizeB)
	{
		const UPTRINT BeginA = (UPTRINT)A;
		const UPTRINT BeginB = (UPTRINT)B;
		return BeginA < BeginB + SizeB && BeginB < BeginA + SizeA;
	}

	// A config cache that only lives in memory, so the tests never write ini files or touch GConfig
	struct FTestConfig
	{
		FConfigCacheIni Cache{ EConfigCacheType::Temporary };
		FString Filename = TEXT("PartialPersistenceTest.ini");

		FTestConfig()
		{
			Cache.DisableFileOperations();
			Cache.AddNewBranch(Filename);
		}

		~FTestConfig()
		{
			// ~FConfigCacheIni flushes with bRemoveFromCache, which warns when file operations are disabled.
			// A Temporary cache never writes to disk, so re-enabling them here only lets it clean up quietly.
			Cache.EnableFileOperations();
		}

		void Save(UObject* Obj, const FString& OverrideSection = FString())
		{
			UObject::FSaveConfigContext Context;
			Context.Filename = Filename;
			Context.ConfigSystem = &Cache;
			Context.bAllowCopyToDefaultObject = false;
			Context.OverrideConfigSectionName = OverrideSection;
			Obj->SaveConfig(Context);
		}

		void Load(UObject* Obj)
		{
			UObject::FLoadConfigParams Params;
			Params.ConfigSystem = &Cache;
			Params.Filename = Filename;
			Obj->LoadConfig(Params);
		}
	};
}

// ============================================================================
// SaveGame: level saves (ABuildingActor, ABuildingSMActor) and records saved through SaveGame archives
// ============================================================================

TEST_CASE("Partials SaveGame", "[CoreUObject][Serialization][Partials][SaveGame]")
{
	using namespace UE::PartialPersistenceTests;

	UClass* OwnerClass = UPersistencePartialObject::StaticClass();

	SECTION("SaveGame flags of partial properties are on the owner's properties")
	{
		for (const TCHAR* Name : { TEXT("SaveGameValue"), TEXT("SaveGameString"), TEXT("SaveGameArray"), TEXT("bSaveGameFlag"), TEXT("SaveGameValueRenamed") })
		{
			INFO(TCHAR_TO_UTF8(Name));
			FProperty* Property = OwnerClass->FindPropertyByName(FName(Name));
			REQUIRE(Property != nullptr);
			CHECK(Property->HasAnyPropertyFlags(CPF_SaveGame));
			CHECK(Property->GetOwnerClass() == OwnerClass);
		}
		FProperty* NotSaveGame = OwnerClass->FindPropertyByName(FName("NotSaveGameValue"));
		REQUIRE(NotSaveGame != nullptr);
		CHECK(!NotSaveGame->HasAnyPropertyFlags(CPF_SaveGame));
	}

	SECTION("SaveGame archives save and load SaveGame partial properties")
	{
		UPersistencePartialObject* Obj = NewObject<UPersistencePartialObject>();
		Obj->OwnerSaveGameValue = 11;
		FPersistencePartial& Partial = Obj->GetPartial<FPersistencePartial>();
		Partial.SaveGameValue = 12;
		Partial.SaveGameString = TEXT("Saved");
		Partial.SaveGameArray = { 1, 2, 3 };
		Partial.bSaveGameFlag = true;
		Partial.SaveGameValueRenamed = 13;

		UPersistencePartialObject* Loaded = NewObject<UPersistencePartialObject>();
		LoadForSaveGame(Loaded, SaveForSaveGame(Obj));
		FPersistencePartial& LoadedPartial = Loaded->GetPartial<FPersistencePartial>();
		CHECK(Loaded->OwnerSaveGameValue == 11);
		CHECK(LoadedPartial.SaveGameValue == 12);
		CHECK(LoadedPartial.SaveGameString == TEXT("Saved"));
		CHECK(LoadedPartial.SaveGameArray == TArray<int32>({ 1, 2, 3 }));
		CHECK(LoadedPartial.bSaveGameFlag);
		CHECK(LoadedPartial.SaveGameValueRenamed == 13);
	}

	SECTION("SaveGame archives skip partial properties without SaveGame")
	{
		UPersistencePartialObject* Obj = NewObject<UPersistencePartialObject>();
		FPersistencePartial& Partial = Obj->GetPartial<FPersistencePartial>();
		Partial.NotSaveGameValue = 99;
		Partial.ConfigValue = 98;

		UPersistencePartialObject* Loaded = NewObject<UPersistencePartialObject>();
		LoadForSaveGame(Loaded, SaveForSaveGame(Obj));
		FPersistencePartial& LoadedPartial = Loaded->GetPartial<FPersistencePartial>();
		CHECK(LoadedPartial.NotSaveGameValue == 20);
		CHECK(LoadedPartial.ConfigValue == 40);
	}

	SECTION("SaveGame data saved before the move loads into the partial")
	{
		UPersistenceNativeObject* OldObj = NewObject<UPersistenceNativeObject>();
		OldObj->OwnerSaveGameValue = 21;
		OldObj->SaveGameValue = 22;
		OldObj->SaveGameString = TEXT("SavedBeforeMove");
		OldObj->SaveGameArray = { 4, 5 };
		OldObj->bSaveGameFlag = true;
		OldObj->NotSaveGameValue = 23;

		UPersistencePartialObject* NewObj = NewObject<UPersistencePartialObject>();
		LoadForSaveGame(NewObj, SaveForSaveGame(OldObj));
		FPersistencePartial& Partial = NewObj->GetPartial<FPersistencePartial>();
		CHECK(NewObj->OwnerSaveGameValue == 21);
		CHECK(Partial.SaveGameValue == 22);
		CHECK(Partial.SaveGameString == TEXT("SavedBeforeMove"));
		CHECK(Partial.SaveGameArray == TArray<int32>({ 4, 5 }));
		CHECK(Partial.bSaveGameFlag);
		CHECK(Partial.NotSaveGameValue == 20);
	}

	SECTION("SaveGame data saved from the partial loads into the layout before the move")
	{
		// Data written by a build with the partial must survive a rollback to a build without it
		UPersistencePartialObject* NewObj = NewObject<UPersistencePartialObject>();
		FPersistencePartial& Partial = NewObj->GetPartial<FPersistencePartial>();
		Partial.SaveGameValue = 32;
		Partial.SaveGameString = TEXT("SavedFromPartial");
		Partial.SaveGameArray = { 6 };
		Partial.bSaveGameFlag = true;

		UPersistenceNativeObject* OldObj = NewObject<UPersistenceNativeObject>();
		LoadForSaveGame(OldObj, SaveForSaveGame(NewObj));
		CHECK(OldObj->SaveGameValue == 32);
		CHECK(OldObj->SaveGameString == TEXT("SavedFromPartial"));
		CHECK(OldObj->SaveGameArray == TArray<int32>({ 6 }));
		CHECK(OldObj->bSaveGameFlag);
	}

	SECTION("A SaveGame property renamed when it moved loses its saved data")
	{
		// Nothing reports this: the old name is skipped as an unknown property and the partial keeps its default
		UPersistenceNativeObject* OldObj = NewObject<UPersistenceNativeObject>();
		OldObj->SaveGameValueBeforeRename = 77;

		UPersistencePartialObject* NewObj = NewObject<UPersistencePartialObject>();
		LoadForSaveGame(NewObj, SaveForSaveGame(OldObj));
		CHECK(NewObj->GetPartial<FPersistencePartial>().SaveGameValueRenamed == 30);
	}

	SECTION("A property redirect on the owner carries the old SaveGame data to the renamed partial property")
	{
		const FString OwnerPath = OwnerClass->GetPathName();
		const FCoreRedirect Redirects[] =
		{
			FCoreRedirect(ECoreRedirectFlags::Type_Property, OwnerPath + TEXT(".SaveGameValueBeforeRename"), OwnerPath + TEXT(".SaveGameValueRenamed")),
		};
		const FString RedirectSource = TEXT("UPartialPersistenceTests");
		FCoreRedirects::AddRedirectList(Redirects, RedirectSource);
		ON_SCOPE_EXIT
		{
			FCoreRedirects::RemoveRedirectList(Redirects, RedirectSource);
		};

		UPersistenceNativeObject* OldObj = NewObject<UPersistenceNativeObject>();
		OldObj->SaveGameValueBeforeRename = 78;

		UPersistencePartialObject* NewObj = NewObject<UPersistencePartialObject>();
		LoadForSaveGame(NewObj, SaveForSaveGame(OldObj));
		CHECK(NewObj->GetPartial<FPersistencePartial>().SaveGameValueRenamed == 78);
	}
}

// ============================================================================
// Config: settings saved and loaded by property name in the owner's section (UFortClientSettingsRecord, AFortGameModeAthena)
// ============================================================================

TEST_CASE("Partials ConfigByName", "[CoreUObject][Partials][Config]")
{
	using namespace UE::PartialPersistenceTests;

	UClass* OwnerClass = UPersistencePartialObject::StaticClass();
	const FString OwnerSection = OwnerClass->GetPathName();
	FTestConfig Config;

	SECTION("Config flags of partial properties are on the owner's properties")
	{
		for (const TCHAR* Name : { TEXT("ConfigValue"), TEXT("ConfigString"), TEXT("ConfigArray") })
		{
			INFO(TCHAR_TO_UTF8(Name));
			FProperty* Property = OwnerClass->FindPropertyByName(FName(Name));
			REQUIRE(Property != nullptr);
			CHECK(Property->HasAnyPropertyFlags(CPF_Config));
			CHECK(Property->GetOwnerClass() == OwnerClass);
		}
	}

	SECTION("SaveConfig writes partial properties to the owner's section, keyed by property name")
	{
		UPersistencePartialObject* Obj = NewObject<UPersistencePartialObject>();
		Obj->OwnerConfigValue = 3;
		FPersistencePartial& Partial = Obj->GetPartial<FPersistencePartial>();
		Partial.ConfigValue = 41;
		Partial.ConfigString = TEXT("Saved");
		Partial.ConfigArray = { 7, 8 };
		Config.Save(Obj);

		int32 OwnerValue = 0;
		int32 Value = 0;
		FString String;
		TArray<FString> Array;
		CHECK(Config.Cache.GetInt(*OwnerSection, TEXT("OwnerConfigValue"), OwnerValue, Config.Filename));
		CHECK(OwnerValue == 3);
		CHECK(Config.Cache.GetInt(*OwnerSection, TEXT("ConfigValue"), Value, Config.Filename));
		CHECK(Value == 41);
		CHECK(Config.Cache.GetString(*OwnerSection, TEXT("ConfigString"), String, Config.Filename));
		CHECK(String == TEXT("Saved"));
		CHECK(Config.Cache.GetArray(*OwnerSection, TEXT("ConfigArray"), Array, Config.Filename) == 2);
		CHECK(Array == TArray<FString>({ TEXT("7"), TEXT("8") }));

		// Only Config properties are written
		int32 NotConfig = 0;
		CHECK(!Config.Cache.GetInt(*OwnerSection, TEXT("SaveGameValue"), NotConfig, Config.Filename));
		CHECK(!Config.Cache.GetInt(*OwnerSection, TEXT("NotSaveGameValue"), NotConfig, Config.Filename));
	}

	SECTION("LoadConfig reads the partial properties SaveConfig wrote")
	{
		UPersistencePartialObject* Obj = NewObject<UPersistencePartialObject>();
		FPersistencePartial& Partial = Obj->GetPartial<FPersistencePartial>();
		Partial.ConfigValue = 42;
		Partial.ConfigString = TEXT("RoundTrip");
		Partial.ConfigArray = { 9 };
		Config.Save(Obj);

		UPersistencePartialObject* Loaded = NewObject<UPersistencePartialObject>();
		Config.Load(Loaded);
		FPersistencePartial& LoadedPartial = Loaded->GetPartial<FPersistencePartial>();
		CHECK(LoadedPartial.ConfigValue == 42);
		CHECK(LoadedPartial.ConfigString == TEXT("RoundTrip"));
		CHECK(LoadedPartial.ConfigArray == TArray<int32>({ 9 }));
	}

	SECTION("Config saved before the move loads into the partial")
	{
		// The old build wrote the same keys to the same class section
		UPersistenceNativeObject* OldObj = NewObject<UPersistenceNativeObject>();
		OldObj->OwnerConfigValue = 4;
		OldObj->ConfigValue = 43;
		OldObj->ConfigString = TEXT("SavedBeforeMove");
		OldObj->ConfigArray = { 1, 2 };
		Config.Save(OldObj, OwnerSection);

		UPersistencePartialObject* NewObj = NewObject<UPersistencePartialObject>();
		Config.Load(NewObj);
		FPersistencePartial& Partial = NewObj->GetPartial<FPersistencePartial>();
		CHECK(NewObj->OwnerConfigValue == 4);
		CHECK(Partial.ConfigValue == 43);
		CHECK(Partial.ConfigString == TEXT("SavedBeforeMove"));
		CHECK(Partial.ConfigArray == TArray<int32>({ 1, 2 }));
	}

	SECTION("Config saved from the partial loads into the layout before the move")
	{
		UPersistencePartialObject* NewObj = NewObject<UPersistencePartialObject>();
		FPersistencePartial& Partial = NewObj->GetPartial<FPersistencePartial>();
		Partial.ConfigValue = 44;
		Partial.ConfigString = TEXT("SavedFromPartial");
		Config.Save(NewObj, UPersistenceNativeObject::StaticClass()->GetPathName());

		UPersistenceNativeObject* OldObj = NewObject<UPersistenceNativeObject>();
		Config.Load(OldObj);
		CHECK(OldObj->ConfigValue == 44);
		CHECK(OldObj->ConfigString == TEXT("SavedFromPartial"));
	}
}

// ============================================================================
// Class layout: tagged data loads by name, cooked (unversioned) data depends on the layout (UFortPlaylistAthena DLC patches)
// ============================================================================

TEST_CASE("Partials MovedPropertyLayout", "[CoreUObject][Serialization][Partials][Layout]")
{
	using namespace UE::PartialPersistenceTests;

	UClass* NativeClass = ULayoutNativeObject::StaticClass();
	UClass* PartialClass = ULayoutPartialObject::StaticClass();

	SECTION("Moving a property into a partial changes the order properties are serialized in")
	{
		const TArray<FName> NativeOrder = GetSerializedPropertyOrder(NativeClass);
		const TArray<FName> PartialOrder = GetSerializedPropertyOrder(PartialClass);
		CHECK(NativeOrder == TArray<FName>({ FName("First"), FName("Moved"), FName("Last") }));
		REQUIRE(PartialOrder.Num() == NativeOrder.Num());
		for (FName Name : NativeOrder)
		{
			CHECK(PartialOrder.Contains(Name));
		}
		// Moved isn't between First and Last anymore, so the property indices of unversioned data change
		CHECK(PartialOrder != NativeOrder);
	}

	SECTION("Moving a property into a partial moves it out of the object and the properties after it")
	{
		FProperty* NativeMoved = NativeClass->FindPropertyByName(FName("Moved"));
		FProperty* NativeLast = NativeClass->FindPropertyByName(FName("Last"));
		FProperty* PartialMoved = PartialClass->FindPropertyByName(FName("Moved"));
		FProperty* PartialLast = PartialClass->FindPropertyByName(FName("Last"));
		REQUIRE(NativeMoved != nullptr);
		REQUIRE(NativeLast != nullptr);
		REQUIRE(PartialMoved != nullptr);
		REQUIRE(PartialLast != nullptr);

		// Partial memory sits in front of the object
		CHECK(NativeMoved->GetOffset_ForInternal() > 0);
		CHECK(PartialMoved->GetOffset_ForInternal() < 0);
		CHECK(PartialLast->GetOffset_ForInternal() != NativeLast->GetOffset_ForInternal());
	}

	SECTION("Tagged data loads by name across the move in both directions")
	{
		ULayoutNativeObject* OldObj = NewObject<ULayoutNativeObject>();
		OldObj->First = 10;
		OldObj->Moved = 20;
		OldObj->Last = 30;
		ULayoutPartialObject* NewObj = NewObject<ULayoutPartialObject>();
		LoadProperties(NewObj, SaveProperties(OldObj, /*bUnversioned =*/ false), /*bUnversioned =*/ false);
		CHECK(NewObj->First == 10);
		CHECK(NewObj->GetPartial<FLayoutMovedPartial>().Moved == 20);
		CHECK(NewObj->Last == 30);

		NewObj->GetPartial<FLayoutMovedPartial>().Moved = 21;
		ULayoutNativeObject* RolledBack = NewObject<ULayoutNativeObject>();
		LoadProperties(RolledBack, SaveProperties(NewObj, /*bUnversioned =*/ false), /*bUnversioned =*/ false);
		CHECK(RolledBack->First == 10);
		CHECK(RolledBack->Moved == 21);
		CHECK(RolledBack->Last == 30);
	}

	SECTION("Unversioned data saved with the layout before the move doesn't load by name")
	{
		if (!CanUseUnversionedPropertySerialization(nullptr))
		{
			return;
		}

		// Cooked data has no names, only the property indices of the layout it was cooked with. All three properties are int32,
		// so loading cooked data from before the split succeeds without an error and puts the values in the wrong properties.
		// Content cooked against the old layout (like DLC patches cooked against a farm cook) must be recooked
		ULayoutNativeObject* OldObj = NewObject<ULayoutNativeObject>();
		OldObj->First = 10;
		OldObj->Moved = 20;
		OldObj->Last = 30;
		ULayoutPartialObject* NewObj = NewObject<ULayoutPartialObject>();
		LoadProperties(NewObj, SaveProperties(OldObj, /*bUnversioned =*/ true), /*bUnversioned =*/ true);
		const int32 LoadedMoved = NewObj->GetPartial<FLayoutMovedPartial>().Moved;
		CHECK_FALSE((NewObj->First == 10 && LoadedMoved == 20 && NewObj->Last == 30));

		// Recooked data (saved with the new layout) loads correctly
		NewObj->First = 10;
		NewObj->GetPartial<FLayoutMovedPartial>().Moved = 20;
		NewObj->Last = 30;
		ULayoutPartialObject* Recooked = NewObject<ULayoutPartialObject>();
		LoadProperties(Recooked, SaveProperties(NewObj, /*bUnversioned =*/ true), /*bUnversioned =*/ true);
		CHECK(Recooked->First == 10);
		CHECK(Recooked->GetPartial<FLayoutMovedPartial>().Moved == 20);
		CHECK(Recooked->Last == 30);
	}
}

// ============================================================================
// Anti-cheat field shuffling: UE_OBFUSCATION_SHUFFLE_FIELD on plain fields of a partial (AFortWeapon)
// ============================================================================

TEST_CASE("Partials ObfuscationShuffledFields", "[CoreUObject][Partials][UHT]")
{
	using namespace UE::PartialPersistenceTests;

	UShuffledFieldsObject* Obj = NewObject<UShuffledFieldsObject>();
	UClass* OwnerClass = Obj->GetClass();
	FShuffleDeclaredPartial& Declared = Obj->GetPartial<FShuffleDeclaredPartial>();
	FShuffleReorderedPartial& Reordered = Obj->GetPartial<FShuffleReorderedPartial>();

	auto ValuePtr = [Obj, OwnerClass](const TCHAR* Name) -> void*
	{
		FProperty* Property = OwnerClass->FindPropertyByName(FName(Name));
		return Property ? Property->ContainerPtrToValuePtr<void>(Obj) : nullptr;
	};

	SECTION("Tagged plain fields keep their defaults in either order")
	{
		CHECK(Declared.DeclaredByte == 0x11);
		CHECK(Declared.DeclaredDouble == 1.5);
		CHECK(Declared.bDeclaredBitA);
		CHECK(!Declared.bDeclaredBitB);
		CHECK(Declared.GetDeclaredPrivate() == 9);
		CHECK(Reordered.ReorderedByte == 0x11);
		CHECK(Reordered.ReorderedDouble == 1.5);
		CHECK(Reordered.bReorderedBitA);
		CHECK(!Reordered.bReorderedBitB);
		CHECK(Reordered.GetReorderedPrivate() == 9);
#if WITH_SERVER_CODE
		CHECK(Reordered.ReorderedServerOnly == 77);
#endif
	}

	SECTION("Reflected offsets come from the compiled layout, not the declaration order")
	{
		// The shuffle runs on the source the compiler sees. Reflection must point at the members wherever they ended up
		CHECK(ValuePtr(TEXT("DeclaredInt")) == &Declared.DeclaredInt);
		CHECK(ValuePtr(TEXT("DeclaredString")) == &Declared.DeclaredString);
		CHECK(ValuePtr(TEXT("DeclaredShort")) == &Declared.DeclaredShort);
		CHECK(ValuePtr(TEXT("DeclaredInt64")) == &Declared.DeclaredInt64);
		CHECK(ValuePtr(TEXT("ReorderedInt")) == &Reordered.ReorderedInt);
		CHECK(ValuePtr(TEXT("ReorderedString")) == &Reordered.ReorderedString);
		CHECK(ValuePtr(TEXT("ReorderedShort")) == &Reordered.ReorderedShort);
		CHECK(ValuePtr(TEXT("ReorderedInt64")) == &Reordered.ReorderedInt64);
	}

	SECTION("Writing plain fields leaves reflected properties alone")
	{
		Declared.DeclaredByte = 0xEE;
		Declared.DeclaredDouble = -2.25;
		Declared.bDeclaredBitA = false;
		Declared.bDeclaredBitB = true;
		Declared.SetDeclaredPrivate(-9);
		Reordered.ReorderedByte = 0xEE;
		Reordered.ReorderedDouble = -2.25;
		Reordered.bReorderedBitA = false;
		Reordered.bReorderedBitB = true;
		Reordered.SetReorderedPrivate(-9);

		CHECK(GetIntProperty(Obj, FName("DeclaredInt")) == 101);
		CHECK(*(FString*)ValuePtr(TEXT("DeclaredString")) == TEXT("Declared"));
		CHECK(*(uint16*)ValuePtr(TEXT("DeclaredShort")) == 7);
		CHECK(*(int64*)ValuePtr(TEXT("DeclaredInt64")) == 1234567890123);
		CHECK(GetIntProperty(Obj, FName("ReorderedInt")) == 101);
		CHECK(*(FString*)ValuePtr(TEXT("ReorderedString")) == TEXT("Reordered"));
		CHECK(*(uint16*)ValuePtr(TEXT("ReorderedShort")) == 7);
		CHECK(*(int64*)ValuePtr(TEXT("ReorderedInt64")) == 1234567890123);
		CHECK(Obj->OwnerValue == 5);
	}

	SECTION("Writing reflected properties leaves plain fields alone")
	{
		SetIntProperty(Obj, FName("DeclaredInt"), 555);
		SetIntProperty(Obj, FName("ReorderedInt"), 556);
		*(uint16*)ValuePtr(TEXT("DeclaredShort")) = 0xFFFF;
		*(uint16*)ValuePtr(TEXT("ReorderedShort")) = 0xFFFF;
		*(int64*)ValuePtr(TEXT("DeclaredInt64")) = -1;
		*(int64*)ValuePtr(TEXT("ReorderedInt64")) = -1;

		CHECK(Declared.DeclaredInt == 555);
		CHECK(Reordered.ReorderedInt == 556);
		CHECK(Declared.DeclaredByte == 0x11);
		CHECK(Declared.DeclaredDouble == 1.5);
		CHECK(Declared.bDeclaredBitA);
		CHECK(!Declared.bDeclaredBitB);
		CHECK(Declared.GetDeclaredPrivate() == 9);
		CHECK(Reordered.ReorderedByte == 0x11);
		CHECK(Reordered.ReorderedDouble == 1.5);
		CHECK(Reordered.bReorderedBitA);
		CHECK(!Reordered.bReorderedBitB);
		CHECK(Reordered.GetReorderedPrivate() == 9);
	}

	SECTION("Partials don't overlap each other or the owner object")
	{
		CHECK(&Declared.GetOwner() == Obj);
		CHECK(&Reordered.GetOwner() == Obj);
		CHECK(!RangesOverlap(&Declared, sizeof(FShuffleDeclaredPartial), &Reordered, sizeof(FShuffleReorderedPartial)));
		CHECK(!RangesOverlap(&Declared, sizeof(FShuffleDeclaredPartial), Obj, sizeof(UShuffledFieldsObject)));
		CHECK(!RangesOverlap(&Reordered, sizeof(FShuffleReorderedPartial), Obj, sizeof(UShuffledFieldsObject)));
	}
}

// ============================================================================
// Server RPCs taking structs, like the cosmetic loadout RPCs
// ============================================================================

TEST_CASE("Partials LoadoutServerRpc", "[CoreUObject][Partials][Replication]")
{
	UClass* NativeClass = ULoadoutRpcNativeObject::StaticClass();
	UClass* OwnerClass = ULoadoutRpcPartialObject::StaticClass();
	NativeClass->SetUpRuntimeReplicationData();
	OwnerClass->SetUpRuntimeReplicationData();

	ULoadoutRpcPartialObject* Obj = NewObject<ULoadoutRpcPartialObject>();
	FLoadoutRpcPartial& Partial = Obj->GetPartial<FLoadoutRpcPartial>();

	FPartialTestLoadout ValidLoadout;
	ValidLoadout.CharacterId = FName("Character_A");
	ValidLoadout.ItemIds = { FName("Glider_A"), FName("Pickaxe_A") };
	ValidLoadout.VariantIndex = 2;

	SECTION("The wrapper validates the struct before calling the implementation")
	{
		Partial.ServerSetLoadout(ValidLoadout);
		CHECK(Partial.AppliedLoadout == ValidLoadout);

		FPartialTestLoadout TooManyItems = ValidLoadout;
		TooManyItems.ItemIds = { FName("A"), FName("B"), FName("C"), FName("D"), FName("E") };
		Partial.ServerSetLoadout(TooManyItems);
		CHECK(Partial.AppliedLoadout == ValidLoadout);

		FPartialTestLoadout NoCharacter = ValidLoadout;
		NoCharacter.CharacterId = NAME_None;
		Partial.ServerSetLoadout(NoCharacter);
		CHECK(Partial.AppliedLoadout == ValidLoadout);
	}

	SECTION("A received RPC is validated before it reaches the partial")
	{
		// Received RPCs run through ProcessEvent with the parameters copied in by value
		UFunction* Func = Obj->FindFunctionChecked(FName("ServerSetLoadout"));
		struct FServerSetLoadoutParams
		{
			FPartialTestLoadout Loadout;
		};
		CHECK(Func->ParmsSize == sizeof(FServerSetLoadoutParams));

		FServerSetLoadoutParams Params{ ValidLoadout };
		Obj->ProcessEvent(Func, &Params);
		CHECK(Partial.AppliedLoadout == ValidLoadout);

		FServerSetLoadoutParams Invalid{ ValidLoadout };
		Invalid.Loadout.VariantIndex = -1;
		Obj->ProcessEvent(Func, &Invalid);
		CHECK(Partial.AppliedLoadout == ValidLoadout);
	}

	SECTION("Moving the RPC into a partial keeps its signature and net checksum")
	{
		// Peers and replays match RPCs by checksum (name and function flags), so the move must not change either
		UFunction* NativeFunc = NativeClass->FindFunctionByName(FName("ServerSetLoadout"));
		UFunction* PartialFunc = OwnerClass->FindFunctionByName(FName("ServerSetLoadout"));
		REQUIRE(NativeFunc != nullptr);
		REQUIRE(PartialFunc != nullptr);
		CHECK(PartialFunc->FunctionFlags == NativeFunc->FunctionFlags);
		CHECK(PartialFunc->HasAllFunctionFlags(FUNC_Net | FUNC_NetServer | FUNC_NetReliable | FUNC_NetValidate));
		CHECK(PartialFunc->ParmsSize == NativeFunc->ParmsSize);
		CHECK(PartialFunc->NumParms == NativeFunc->NumParms);
		FStructProperty* NativeParam = CastField<FStructProperty>(NativeFunc->FindPropertyByName(FName("Loadout")));
		FStructProperty* PartialParam = CastField<FStructProperty>(PartialFunc->FindPropertyByName(FName("Loadout")));
		REQUIRE(NativeParam != nullptr);
		REQUIRE(PartialParam != nullptr);
		CHECK(PartialParam->Struct == NativeParam->Struct);
		CHECK(PartialParam->PropertyFlags == NativeParam->PropertyFlags);

		FClassNetCacheMgr NetCacheMgr;
		const FClassNetCache* NativeCache = NetCacheMgr.GetClassNetCache(NativeClass);
		const FClassNetCache* PartialCache = NetCacheMgr.GetClassNetCache(OwnerClass);
		REQUIRE(NativeCache != nullptr);
		REQUIRE(PartialCache != nullptr);
		const FFieldNetCache* NativeField = NativeCache->GetFromField(NativeFunc);
		const FFieldNetCache* PartialField = PartialCache->GetFromField(PartialFunc);
		REQUIRE(NativeField != nullptr);
		REQUIRE(PartialField != nullptr);
		CHECK(PartialField->FieldChecksum == NativeField->FieldChecksum);
	}
}
