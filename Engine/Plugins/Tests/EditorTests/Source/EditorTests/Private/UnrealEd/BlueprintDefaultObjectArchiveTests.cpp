// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Linker.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace BlueprintDefaultObjectArchiveTests
{
	static void UnloadPackage(const FString& PackageName)
	{
		if (UPackage* Package = FindObject<UPackage>(nullptr, *PackageName))
		{
			ResetLoaders(Package);
			ForEachObjectWithPackage(Package, [](UObject* Object)
				{
					Object->ClearFlags(RF_Standalone);
					return true;
				});
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}
	}
}

/**
 * Reading the default object of a loaded Blueprint class from memory leaves the archive right after its data. The class has no
 * sparse class data to read, and the default object still has the linker that it was loaded with.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDefaultObjectArchiveTest, "Editor.Blueprint.DefaultObjectFromMemoryWithoutSparseData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBlueprintDefaultObjectArchiveTest::RunTest(const FString& Parameters)
{
	using namespace BlueprintDefaultObjectArchiveTests;

	// A new name for each run, so that the cleanup only deletes the test's own file
	const FString AssetName = TEXT("BlueprintDefaultObjectArchiveTest_") + FGuid::NewGuid().ToString();
	const FString PackageName = TEXT("/Temp/") + AssetName;
	const FString FileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	ON_SCOPE_EXIT
	{
		UnloadPackage(PackageName);
		IFileManager::Get().Delete(*FileName);
	};

	{
		UPackage* Package = CreatePackage(*PackageName);
		UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *AssetName, BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (!Blueprint)
		{
			AddError(TEXT("The Blueprint isn't created"));
			return false;
		}

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		if (!TestTrue(TEXT("The Blueprint is saved"), UPackage::SavePackage(Package, Blueprint, *FileName, SaveArgs)))
		{
			return false;
		}
	}
	UnloadPackage(PackageName);

	UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *(PackageName + TEXT(".") + AssetName));
	UBlueprintGeneratedClass* Class = Blueprint ? Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass) : nullptr;
	UObject* DefaultObject = Class ? Class->GetDefaultObject(false) : nullptr;
	if (!DefaultObject)
	{
		AddError(TEXT("The Blueprint isn't loaded"));
		return false;
	}
	TestNotNull(TEXT("Linker of the default object"), DefaultObject->GetLinker());
	TestNull(TEXT("Sparse class data of the class"), Class->GetSparseClassDataStruct());
	Class->bIsSparseClassDataSerializable = true;

	constexpr int32 Marker = 0x1234567;
	TArray<uint8> Bytes;
	{
		FMemoryWriter MemoryWriter(Bytes);
		FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, /*bInLoadIfFindFails*/ false);
		ImplicitConv<UClass*>(Class)->SerializeDefaultObject(DefaultObject, Writer);
		int32 WrittenMarker = Marker;
		Writer << WrittenMarker;
	}

	FMemoryReader MemoryReader(Bytes);
	FObjectAndNameAsStringProxyArchive Reader(MemoryReader, /*bInLoadIfFindFails*/ false);
	ImplicitConv<UClass*>(Class)->SerializeDefaultObject(DefaultObject, Reader);
	TestEqual(TEXT("Position after the default object"), Reader.Tell(), int64(Bytes.Num() - sizeof(int32)));
	int32 ReadMarker = 0;
	Reader << ReadMarker;
	TestEqual(TEXT("The value after the default object"), ReadMarker, Marker);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
