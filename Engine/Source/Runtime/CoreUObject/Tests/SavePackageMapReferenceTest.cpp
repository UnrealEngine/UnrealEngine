// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SavePackageMapReferenceTest.h"

#if WITH_TESTS && WITH_EDITORONLY_DATA

#include "HAL/FileManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

namespace UE::SavePackage::MapReferenceTests
{

/** Collects the errors SavePackage reports through FSavePackageArgs::Error. */
struct FSaveErrors : public FOutputDevice
{
	TArray<FString> Lines;

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		Lines.Add(V);
	}

	bool Contains(const TCHAR* Text) const
	{
		return Lines.ContainsByPredicate([Text](const FString& Line) { return Line.Contains(Text); });
	}
};

/**
 * Editor saves of packages referencing objects in another map package (PKG_ContainsMap). Only a redirector may hard-reference a public
 * object in another map; ValidateImports checks it against the per-export dependencies of the realm being saved, the editor realm in an
 * editor save. Private objects in another map are always rejected, soft references are never checked, and objects sharing the map's
 * outermost object (external packages) are allowed.
 */
TEST_CASE_NAMED(FSavePackageMapReferenceTest, "CoreUObject::SavePackage::ExternalMapReferences", "[Core][UObject][SavePackage][EngineFilter]")
{
	const FString Root = FString::Printf(TEXT("/Temp/Tests/SavePackageMapReferences_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const TCHAR* ExternalMapError = TEXT("(private object belongs to an external map)");

	TArray<UObject*> Objects;
	const auto NewTestObject = [&Objects](UClass* Class, UObject* Outer, const TCHAR* Name, EObjectFlags Flags)
	{
		USavePackageMapReferenceTestObject* Object = NewObject<USavePackageMapReferenceTestObject>(Outer, Class, Name, Flags);
		Objects.Add(Object);
		return Object;
	};

	// The map is never saved: only its flag and its objects matter
	UPackage* Map = CreatePackage(*(Root / TEXT("Map")));
	Map->SetPackageFlags(PKG_ContainsMap);
	UObject* World = NewTestObject(USavePackageMapReferenceTestObject::StaticClass(), Map, TEXT("World"), RF_Public | RF_Standalone);
	UObject* PublicInWorld = NewTestObject(USavePackageMapReferenceTestObject::StaticClass(), World, TEXT("PublicInWorld"), RF_Public);
	UObject* Private = NewTestObject(USavePackageMapReferenceTestObject::StaticClass(), Map, TEXT("Private"), RF_Standalone);

	TArray<FString> Filenames;
	ON_SCOPE_EXIT
	{
		for (UObject* Object : Objects)
		{
			Object->ClearFlags(RF_Public | RF_Standalone);
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		for (const FString& Filename : Filenames)
		{
			IFileManager::Get().Delete(*Filename, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		}
	};

	/** Editor-saves Package, returning the result and the errors reported. */
	const auto Save = [&Filenames](UPackage* Package, FSaveErrors& Errors)
	{
		const FString Filename = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension()));
		Filenames.Add(Filename);
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public;
		SaveArgs.Error = &Errors;
		SaveArgs.bSlowTask = false;
		// Rejected saves explain the culprit in a warning
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogSavePackage, ELogVerbosity::Error);
		return UPackage::Save(Package, nullptr, *Filename, SaveArgs).Result;
	};

	/** A package with one top-level object of Class, to fill in. */
	const auto NewReferencer = [&Root, &NewTestObject](const TCHAR* Name, UClass* Class = USavePackageMapReferenceTestObject::StaticClass())
	{
		UPackage* Package = CreatePackage(*(Root / Name));
		return NewTestObject(Class, Package, TEXT("Referencer"), RF_Public | RF_Standalone);
	};

	SECTION("A runtime hard reference into another map, to a public object, is rejected")
	{
		USavePackageMapReferenceTestObject* Referencer = NewReferencer(TEXT("Runtime"));
		Referencer->Reference = World;
		FSaveErrors Errors;
		CHECK(Save(Referencer->GetPackage(), Errors) == ESavePackageResult::Error);
		CHECK(Errors.Contains(ExternalMapError));
	}

	SECTION("An editor-only hard reference into another map, to a public object, is rejected")
	{
		USavePackageMapReferenceTestObject* Referencer = NewReferencer(TEXT("EditorOnly"));
		Referencer->EditorOnlyReference = World;
		FSaveErrors Errors;
		CHECK(Save(Referencer->GetPackage(), Errors) == ESavePackageResult::Error);
		CHECK(Errors.Contains(ExternalMapError));
	}

	SECTION("A hard reference into another map, to a private object, is rejected")
	{
		USavePackageMapReferenceTestObject* Referencer = NewReferencer(TEXT("Private"));
		Referencer->Reference = Private;
		FSaveErrors Errors;
		CHECK(Save(Referencer->GetPackage(), Errors) == ESavePackageResult::Error);
		CHECK(Errors.Contains(ExternalMapError));
	}

	SECTION("A soft reference into another map, to a public object, is allowed")
	{
		USavePackageMapReferenceTestObject* Referencer = NewReferencer(TEXT("Soft"));
		Referencer->SoftReference = World;
		FSaveErrors Errors;
		CHECK(Save(Referencer->GetPackage(), Errors) == ESavePackageResult::Success);
		CHECK(Errors.Lines.IsEmpty());
	}

	SECTION("A hard reference from an editor-only object into another map, to a public object, is rejected")
	{
		USavePackageMapReferenceTestObject* Referencer = NewReferencer(TEXT("FromEditorOnlyObject"), USavePackageMapReferenceTestEditorOnlyObject::StaticClass());
		Referencer->Reference = World;
		FSaveErrors Errors;
		CHECK(Save(Referencer->GetPackage(), Errors) == ESavePackageResult::Error);
		CHECK(Errors.Contains(ExternalMapError));
	}

	SECTION("A hard reference from an external package of the map to a public object in it is allowed")
	{
		// Like an external actor or entity of the world
		UPackage* ExternalPackage = CreatePackage(*(Root / TEXT("External")));
		USavePackageMapReferenceTestObject* External = NewTestObject(USavePackageMapReferenceTestObject::StaticClass(), World, TEXT("External"), RF_Public);
		External->SetExternalPackage(ExternalPackage);
		External->Reference = PublicInWorld;
		FSaveErrors Errors;
		CHECK(Save(ExternalPackage, Errors) == ESavePackageResult::Success);
		CHECK(Errors.Lines.IsEmpty());
	}
}

} // namespace UE::SavePackage::MapReferenceTests

#endif // WITH_TESTS && WITH_EDITORONLY_DATA
