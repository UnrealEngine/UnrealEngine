// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * A package that stays in memory can lose one of its public exports to GC, for instance when PostLoad replaces a subobject
 * and nothing references the original anymore. The linker of the package is still able to create that export again when
 * another package imports it, but an export created that way is only serialized if its package goes through loading again.
 * Otherwise it keeps RF_NeedLoad forever and the loader reports it when GC detaches its linker.
 */
namespace UE::LoadingTests::GCedExports
{
	const TCHAR* const SubobjectName = TEXT("Subobject");
	const TCHAR* const SubobjectPath1 = TEXT("/Engine/LoadingTestsScope_Package1.TestObject:Subobject");

	void MutateObjects(FLoadingTestsScope& Scope)
	{
		Scope.Object1->HardReference = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, SubobjectName, RF_Public);
		Scope.Object2->HardReference = Scope.Object1->HardReference;
	}

	void CollectUnreferencedObjects()
	{
		TGuardValue<bool> GuardIsInitialLoad(GIsInitialLoad, false);
		::CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	/** Loads the first package, then gets its subobject garbage collected while the package and its main object stay in memory. */
	bool LoadPackageAndCollectSubobject(FAutomationTestBase& Test)
	{
		LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);

		UAsyncLoadingTests_Shared* Object1 = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
		if (!Test.TestNotNull(TEXT("The object should have been loaded"), Object1) ||
			!Test.TestNotNull(TEXT("The subobject should have been loaded"), Object1->HardReference.Get()))
		{
			return false;
		}

		Object1->HardReference = nullptr;
		CollectUnreferencedObjects();

		return Test.TestNotNull(TEXT("The object should have stayed in memory"), FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1))
			&& Test.TestNull(TEXT("The subobject should have been garbage collected"), FindObject<UAsyncLoadingTests_Shared>(nullptr, SubobjectPath1));
	}

	/** Verifies the subobject that was created again is completely loaded, then gets it garbage collected so the loader detaches its linker. */
	bool VerifySubobjectAndCollect(FAutomationTestBase& Test, UObject* Subobject)
	{
		if (!Test.TestNotNull(TEXT("The subobject should have been created again"), Subobject))
		{
			return false;
		}

		const bool bIsLoaded =
			Test.TestEqual(TEXT("The subobject should be the export that was garbage collected"), Subobject->GetPathName(), FString(SubobjectPath1)) &&
			Test.TestFalse(TEXT("The subobject should be serialized and postloaded"), Subobject->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad)) &&
			Test.TestTrue(TEXT("The subobject should be completely loaded"), Subobject->HasAllFlags(RF_WasLoaded | RF_LoadCompleted));

		if (UAsyncLoadingTests_Shared* Object2 = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath2))
		{
			Object2->HardReference = nullptr;
		}
		CollectUnreferencedObjects();

		return bIsLoaded
			&& Test.TestNull(TEXT("The subobject should have been garbage collected again"), FindObject<UAsyncLoadingTests_Shared>(nullptr, SubobjectPath1));
	}

	UObject* FindImportedSubobject(FAutomationTestBase& Test)
	{
		UAsyncLoadingTests_Shared* Object2 = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath2);
		if (!Test.TestNotNull(TEXT("The importing object should have been loaded"), Object2))
		{
			return nullptr;
		}
		return Object2->HardReference;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_GCedExports_ImportedBySyncLoad,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.GCedExports.ImportedBySyncLoad"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_GCedExports_ImportedBySyncLoad::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::GCedExports;

	FLoadingTestsScope LoadingTestScope(this, &MutateObjects);

	if (!LoadPackageAndCollectSubobject(*this))
	{
		return false;
	}

	LoadPackage(nullptr, FLoadingTestsScope::PackagePath2, LOAD_None);

	return VerifySubobjectAndCollect(*this, FindImportedSubobject(*this));
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_GCedExports_ImportedByAsyncLoad,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.GCedExports.ImportedByAsyncLoad"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_GCedExports_ImportedByAsyncLoad::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::GCedExports;

	FLoadingTestsScope LoadingTestScope(this, &MutateObjects);

	if (!LoadPackageAndCollectSubobject(*this))
	{
		return false;
	}

	FlushAsyncLoading(LoadPackageAsync(FLoadingTestsScope::PackagePath2));

	return VerifySubobjectAndCollect(*this, FindImportedSubobject(*this));
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_GCedExports_LoadedByPath,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.GCedExports.LoadedByPath"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_GCedExports_LoadedByPath::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::GCedExports;

	FLoadingTestsScope LoadingTestScope(this, &MutateObjects);

	if (!LoadPackageAndCollectSubobject(*this))
	{
		return false;
	}

	return VerifySubobjectAndCollect(*this, LoadObject<UAsyncLoadingTests_Shared>(nullptr, SubobjectPath1));
}

#endif // WITH_DEV_AUTOMATION_TESTS
