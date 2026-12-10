// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackagePath.h"
#include "UObject/Linker.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

namespace UE::LoadingTests::DynamicImports
{
	static const TCHAR* ExternalObjectName = TEXT("ExternalObject");

	/**
	 * The first package gets an object with dynamic imports. The second package gets an external object: an object saved
	 * in the second package whose outer is the object of the first package. This is how an entity saved in its own file
	 * relates to the entity above it.
	 */
	void MutateObjects(FLoadingTestsScope& Scope, EObjectFlags ExternalObjectFlags)
	{
		Scope.Object1->SetFlags(RF_HasDynamicImports);

		UAsyncLoadingTests_Shared* ExternalObject = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, ExternalObjectName, ExternalObjectFlags);
		ExternalObject->SetExternalPackage(Scope.Package2);

		// A save of the second package starts from the objects at its top: the external object is saved for being referenced by one.
		Scope.Object2->HardReference = ExternalObject;
	}

	/** Gives the object of the first package a dynamic import of an object of the second package, by name. */
	void BindDynamicImport(FName ImportedObjectName, bool bOuterIsExport)
	{
		UAsyncLoadingTests_Shared::OnInjectDynamicImports.BindLambda(
			[ImportedObjectName, bOuterIsExport](const FLinkerLoad& Linker, const FObjectExport& Export, TArray<FDynamicImport>& OutDynamicImports)
			{
				if (Linker.GetPackagePath().GetPackageFName() != FName(FLoadingTestsScope::PackagePath1) || Export.ObjectName != FName(FLoadingTestsScope::ObjectName))
				{
					return;
				}

				const UClass* Class = UAsyncLoadingTests_Shared::StaticClass();
				if (bOuterIsExport)
				{
					OutDynamicImports.Add(FDynamicImport::MakeExternalObject(
						FName(FLoadingTestsScope::PackagePath2),
						ImportedObjectName,
						Class->GetFName(),
						Class->GetPackage()->GetFName(),
						Export.ThisIndex));
				}
				else
				{
					OutDynamicImports.Add(FDynamicImport::MakeTopLevelObject(
						FName(FLoadingTestsScope::PackagePath2),
						ImportedObjectName,
						Class->GetFName(),
						Class->GetPackage()->GetFName()));
				}
			});
	}

	/**
	 * Loads the first package, then gives it a linker that verifies its imports, which the async loader does not ask of
	 * its own linkers but a cook ends up doing. Returns the dynamic import of the object, null when there is none.
	 */
	const FObjectImport* VerifyDynamicImport(FAutomationTestBase& Test, FName ImportedObjectName)
	{
		UPackage* Package = LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);
		if (!Test.TestTrue(TEXT("The package should be loaded"), IsValid(Package)))
		{
			return nullptr;
		}

		ResetLoaders(Package);
		const FLinkerLoad* Linker = GetPackageLinker(Package, FPackagePath::FromPackageNameChecked(FLoadingTestsScope::PackagePath1), LOAD_None, nullptr);
		if (!Test.TestNotNull(TEXT("The package should get a linker"), Linker))
		{
			return nullptr;
		}

		// External objects have PackageName set (external package); top-level objects leave PackageName unset (outer is the package).
		const FObjectImport* DynamicImport = Linker->ImportMap.FindByPredicate(
			[ImportedObjectName](const FObjectImport& Import)
			{
				return Import.ObjectName == ImportedObjectName
					&& Import.ClassName == UAsyncLoadingTests_Shared::StaticClass()->GetFName();
			});
		Test.TestNotNull(TEXT("The linker should have the dynamic import"), DynamicImport);
		return DynamicImport;
	}

	void ResetTestLoaders();

	/** Checks that a dynamic import of the external object is matched with its export, and that the object is loaded. */
	void TestExternalObject(FAutomationTestBase& Test, EObjectFlags ExternalObjectFlags)
	{
		FLoadingTestsScope LoadingTestScope(&Test, [ExternalObjectFlags](FLoadingTestsScope& Scope) { MutateObjects(Scope, ExternalObjectFlags); });
		BindDynamicImport(ExternalObjectName, /*bOuterIsExport=*/true);

		if (const FObjectImport* DynamicImport = VerifyDynamicImport(Test, ExternalObjectName))
		{
			// What the test is about: the export of an external object has an import as its outer, and the dynamic
			// import's OuterIndex points to the importing package's export rather than the imported package.
			const FLinkerLoad* ExternalLinker = GetPackageLinker(nullptr, FPackagePath::FromPackageNameChecked(FLoadingTestsScope::PackagePath2), LOAD_None, nullptr);
			const FObjectExport* ExternalExport = ExternalLinker != nullptr
				? ExternalLinker->ExportMap.FindByPredicate([](const FObjectExport& Export) { return Export.ObjectName == ExternalObjectName; })
				: nullptr;
			if (Test.TestNotNull(TEXT("The second package should have the export of the external object"), ExternalExport))
			{
				Test.TestTrue(TEXT("The export of the external object should have an import as its outer"), ExternalExport->OuterIndex.IsImport());
				Test.TestEqual(TEXT("The export of the external object should be as public as the object was made"),
					(ExternalExport->ObjectFlags & RF_Public) != 0, (ExternalObjectFlags & RF_Public) != 0);
			}

			Test.TestTrue(TEXT("The dynamic import should have an export as its outer"), DynamicImport->OuterIndex.IsExport());
			Test.TestTrue(TEXT("The dynamic import should have an external package name"), DynamicImport->HasPackageName());
			Test.TestTrue(TEXT("The dynamic import should have a source linker"), DynamicImport->SourceLinker != nullptr);
			Test.TestTrue(TEXT("The dynamic import should be matched with the export of the external object"), DynamicImport->SourceIndex != INDEX_NONE);
		}

		const UObject* Owner = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
		const UObject* ExternalObject = Owner != nullptr ? StaticFindObjectFast(UAsyncLoadingTests_Shared::StaticClass(), const_cast<UObject*>(Owner), ExternalObjectName) : nullptr;
		if (Test.TestNotNull(TEXT("The external object should be loaded under its outer"), ExternalObject))
		{
			Test.TestEqual(TEXT("The external object should be in its own package"), ExternalObject->GetPackage()->GetName(), FString(FLoadingTestsScope::PackagePath2));
		}

		ResetTestLoaders();
	}

	/** The linkers made by VerifyDynamicImport keep the package files open. */
	void ResetTestLoaders()
	{
		for (const TCHAR* PackagePath : { FLoadingTestsScope::PackagePath1, FLoadingTestsScope::PackagePath2, FLoadingTestsScope::PackagePath3 })
		{
			if (UPackage* Package = FindObject<UPackage>(nullptr, PackagePath))
			{
				ResetLoaders(Package);
			}
		}
	}
}

/**
 * A dynamic import of an external object whose real outer is the export that asks for the import. Passing Export.ThisIndex
 * in FDynamicImport::OuterIndex lets VerifyImportInner resolve the external export instead of requiring a top-level export
 * (SourceExport.OuterIndex.IsNull()).
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_DynamicImports_ExternalObject,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.DynamicImports.ExternalObject"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_DynamicImports_ExternalObject::RunTest(const FString& Parameters)
{
	UE::LoadingTests::DynamicImports::TestExternalObject(*this, RF_Public);
	return true;
}

/**
 * The same with an external object that is not public, like an entity saved in its own file whose outer is a top-level
 * export (e.g. a prefab CDO). Setting FDynamicImport::OuterIndex to the export lets ImportIsInAnyExport recognize that
 * the private object belongs to an export of this package and allow the import.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_DynamicImports_PrivateExternalObject,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.DynamicImports.PrivateExternalObject"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_DynamicImports_PrivateExternalObject::RunTest(const FString& Parameters)
{
	UE::LoadingTests::DynamicImports::TestExternalObject(*this, RF_NoFlags);
	return true;
}

/**
 * A dynamic import of a top-level object in another package (e.g. Control Rig, UE-381080), where FDynamicImport::OuterIndex
 * is left null so AddDynamicImports parents the import to the imported package rather than the requesting export.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_DynamicImports_TopLevelObject,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.DynamicImports.TopLevelObject"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_DynamicImports_TopLevelObject::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::DynamicImports;

	FLoadingTestsScope LoadingTestScope(this, [](FLoadingTestsScope& Scope) { MutateObjects(Scope, RF_Public); });
	BindDynamicImport(FLoadingTestsScope::ObjectName, /*bOuterIsExport=*/false);

	if (const FObjectImport* DynamicImport = VerifyDynamicImport(*this, FLoadingTestsScope::ObjectName))
	{
		TestTrue(TEXT("The dynamic import should have the package import as its outer"), DynamicImport->OuterIndex.IsImport());
		TestFalse(TEXT("A top-level dynamic import should not set an external package name"), DynamicImport->HasPackageName());
		TestTrue(TEXT("The dynamic import should be matched with the export at the top of the package"), DynamicImport->SourceIndex != INDEX_NONE);
	}

	TestNotNull(TEXT("The imported object should be loaded"), FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath2));

	ResetTestLoaders();
	return true;
}

/**
 * Nested external objects: Package1.TestObject -> Package2(OuterChild, private, RF_HasDynamicImports) ->
 * Package3(InnerChild, private). Verifies that a private external object dynamically imported by an external
 * parent export also resolves cleanly.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_DynamicImports_NestedPrivateExternalObject,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.DynamicImports.NestedPrivateExternalObject"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_DynamicImports_NestedPrivateExternalObject::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::DynamicImports;

	static const TCHAR* OuterChildName = TEXT("OuterChild");
	static const TCHAR* InnerChildName = TEXT("InnerChild");

	FLoadingTestsScope LoadingTestScope(this, [](FLoadingTestsScope& Scope)
	{
		Scope.Object1->SetFlags(RF_HasDynamicImports);

		UAsyncLoadingTests_Shared* OuterChild = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, OuterChildName, RF_HasDynamicImports);
		OuterChild->SetExternalPackage(Scope.Package2);
		Scope.Object2->HardReference = OuterChild;

		UAsyncLoadingTests_Shared* InnerChild = NewObject<UAsyncLoadingTests_Shared>(OuterChild, InnerChildName, RF_NoFlags);
		InnerChild->SetExternalPackage(Scope.Package3);
		Scope.Object3->HardReference = InnerChild;
	});

	UAsyncLoadingTests_Shared::OnInjectDynamicImports.BindLambda(
		[](const FLinkerLoad& Linker, const FObjectExport& Export, TArray<FDynamicImport>& OutDynamicImports)
		{
			const UClass* Class = UAsyncLoadingTests_Shared::StaticClass();
			const FName PackageName = Linker.GetPackagePath().GetPackageFName();

			if (PackageName == FName(FLoadingTestsScope::PackagePath1) && Export.ObjectName == FName(FLoadingTestsScope::ObjectName))
			{
				OutDynamicImports.Add(FDynamicImport::MakeExternalObject(
					FName(FLoadingTestsScope::PackagePath2),
					OuterChildName,
					Class->GetFName(),
					Class->GetPackage()->GetFName(),
					Export.ThisIndex));
			}
			else if (PackageName == FName(FLoadingTestsScope::PackagePath2) && Export.ObjectName == OuterChildName)
			{
				OutDynamicImports.Add(FDynamicImport::MakeExternalObject(
					FName(FLoadingTestsScope::PackagePath3),
					InnerChildName,
					Class->GetFName(),
					Class->GetPackage()->GetFName(),
					Export.ThisIndex));
			}
		});

	UPackage* Package1 = LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);
	if (TestTrue(TEXT("Package1 should be loaded"), IsValid(Package1)))
	{
		ResetLoaders(Package1);
		if (const FLinkerLoad* Linker1 = GetPackageLinker(Package1, FPackagePath::FromPackageNameChecked(FLoadingTestsScope::PackagePath1), LOAD_None, nullptr))
		{
			const FObjectImport* ImportOuter = Linker1->ImportMap.FindByPredicate([](const FObjectImport& Import) { return Import.ObjectName == OuterChildName && Import.HasPackageName(); });
			if (TestNotNull(TEXT("Package1 linker should have dynamic import for OuterChild"), ImportOuter))
			{
				TestTrue(TEXT("OuterChild dynamic import should resolve"), ImportOuter->SourceIndex != INDEX_NONE);
			}
		}

		UPackage* Package2 = FindObject<UPackage>(nullptr, FLoadingTestsScope::PackagePath2);
		if (TestTrue(TEXT("Package2 should be loaded"), IsValid(Package2)))
		{
			ResetLoaders(Package2);
			if (const FLinkerLoad* Linker2 = GetPackageLinker(Package2, FPackagePath::FromPackageNameChecked(FLoadingTestsScope::PackagePath2), LOAD_None, nullptr))
			{
				const FObjectImport* ImportInner = Linker2->ImportMap.FindByPredicate([](const FObjectImport& Import) { return Import.ObjectName == InnerChildName && Import.HasPackageName(); });
				if (TestNotNull(TEXT("Package2 linker should have dynamic import for InnerChild"), ImportInner))
				{
					TestTrue(TEXT("InnerChild dynamic import should resolve"), ImportInner->SourceIndex != INDEX_NONE);
				}
			}
		}
	}

	const UObject* Owner = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
	const UObject* OuterChild = Owner != nullptr ? StaticFindObjectFast(UAsyncLoadingTests_Shared::StaticClass(), const_cast<UObject*>(Owner), OuterChildName) : nullptr;
	const UObject* InnerChild = OuterChild != nullptr ? StaticFindObjectFast(UAsyncLoadingTests_Shared::StaticClass(), const_cast<UObject*>(OuterChild), InnerChildName) : nullptr;
	if (TestNotNull(TEXT("OuterChild should be loaded under Owner"), OuterChild))
	{
		TestEqual(TEXT("OuterChild should be in Package2"), OuterChild->GetPackage()->GetName(), FString(FLoadingTestsScope::PackagePath2));
	}
	if (TestNotNull(TEXT("InnerChild should be loaded under OuterChild"), InnerChild))
	{
		TestEqual(TEXT("InnerChild should be in Package3"), InnerChild->GetPackage()->GetName(), FString(FLoadingTestsScope::PackagePath3));
	}

	ResetTestLoaders();
	return true;
}

/**
 * Negative test: a top-level dynamic import (OuterIndex unset) targeting a private object in another package must still
 * be rejected (Control Rig / UE-381080 regression guard).
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_DynamicImports_PrivateTopLevelRejected,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.DynamicImports.PrivateTopLevelRejected"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_DynamicImports_PrivateTopLevelRejected::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::DynamicImports;

	static const TCHAR* PrivateTopLevelName = TEXT("PrivateTopLevel");

	FLoadingTestsScope LoadingTestScope(this, [](FLoadingTestsScope& Scope)
	{
		Scope.Object1->SetFlags(RF_HasDynamicImports);

		UAsyncLoadingTests_Shared* PrivateTopLevel = NewObject<UAsyncLoadingTests_Shared>(Scope.Package2, PrivateTopLevelName, RF_NoFlags);
		Scope.Object2->HardReference = PrivateTopLevel;
	});

	BindDynamicImport(PrivateTopLevelName, /*bOuterIsExport=*/false);

	// Expect VerifyImport to reject importing a private top-level object from another package.
	AddExpectedErrorPlain(TEXT("Failed import for AsyncLoadingTests_Shared"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("Can't import private object"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	if (const FObjectImport* DynamicImport = VerifyDynamicImport(*this, PrivateTopLevelName))
	{
		TestEqual(TEXT("Private top-level dynamic import should not resolve"), DynamicImport->SourceIndex, INDEX_NONE);
	}

	ResetTestLoaders();
	return true;
}

/**
 * Mirrors Control Rig's UE-381080 flow: Package1.Object1 holds only a soft reference to a top-level asset in Package2
 * (and also has a same-named private subobject in Package2, like MR_Foo_C:Chain) and resolves that soft reference
 * without loading during Serialize(). Also verifies package-only dynamic imports (ObjectName == NAME_None).
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_DynamicImports_SoftRefPreloadedBeforeSerialize,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.DynamicImports.SoftRefPreloadedBeforeSerialize"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_DynamicImports_SoftRefPreloadedBeforeSerialize::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::DynamicImports;

	static const TCHAR* TargetAssetName = TEXT("Chain");

	auto RunScenario = [this](bool bPackageOnlyImport)
	{
		const FString Label = bPackageOnlyImport ? TEXT("[PackageOnly]") : TEXT("[TopLevelObject]");

		FLoadingTestsScope LoadingTestScope(this, [](FLoadingTestsScope& Scope)
		{
			Scope.Object1->SetFlags(RF_HasDynamicImports);

			// Top-level public asset in Package2 (the cross-package owner struct / Control Rig asset).
			// Reference it from Object2 so SavePackage's default RF_NoFlags TopLevelFlags includes it in Package2.
			UAsyncLoadingTests_Shared* TargetAsset = NewObject<UAsyncLoadingTests_Shared>(Scope.Package2, TargetAssetName, RF_Public | RF_Standalone);
			Scope.Object2->HardReference2 = TargetAsset;

			// Same-named private subobject under Package2's root export AND under Package1's root export,
			// matching the UE-381080 collision case where parenting the import to ExportIndex caused [private] errors.
			UAsyncLoadingTests_Shared* PrivateSubobjectInPkg2 = NewObject<UAsyncLoadingTests_Shared>(Scope.Object2, TargetAssetName, RF_NoFlags);
			Scope.Object2->HardReference = PrivateSubobjectInPkg2;

			UAsyncLoadingTests_Shared* PrivateSubobjectInPkg1 = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, TargetAssetName, RF_NoFlags);
			Scope.Object1->HardReference = PrivateSubobjectInPkg1;

			// Package1.Object1 only holds a SOFT reference to TargetAsset (no hard import in the package).
			Scope.Object1->SoftReference = TargetAsset;
		});

		UAsyncLoadingTests_Shared::OnInjectDynamicImports.BindLambda(
			[bPackageOnlyImport](const FLinkerLoad& Linker, const FObjectExport& Export, TArray<FDynamicImport>& OutDynamicImports)
			{
				if (Linker.GetPackagePath().GetPackageFName() != FName(FLoadingTestsScope::PackagePath1) || Export.ObjectName != FName(FLoadingTestsScope::ObjectName))
				{
					return;
				}

				if (bPackageOnlyImport)
				{
					OutDynamicImports.Add(FDynamicImport::MakePackage(FName(FLoadingTestsScope::PackagePath2)));
				}
				else
				{
					const UClass* Class = UAsyncLoadingTests_Shared::StaticClass();
					OutDynamicImports.Add(FDynamicImport::MakeTopLevelObject(
						FName(FLoadingTestsScope::PackagePath2),
						TargetAssetName,
						Class->GetFName(),
						Class->GetPackage()->GetFName()));
				}
			});

		bool bSawObject1Serialize = false;
		UObject* ResolvedDuringSerialize = nullptr;
		UAsyncLoadingTests_Shared::OnSerialize.BindLambda(
			[&bSawObject1Serialize, &ResolvedDuringSerialize](FArchive& Ar, UAsyncLoadingTests_Shared* Obj)
			{
				if (Ar.IsLoading() && Obj->GetPathName() == FLoadingTestsScope::ObjectPath1)
				{
					bSawObject1Serialize = true;
					// Mirrors FControlRigOverrideValue::Serialize calling OwnerStructPath.ResolveObject() without loading.
					ResolvedDuringSerialize = Obj->SoftReference.ToSoftObjectPath().ResolveObject();
				}
			});

		UPackage* Package1 = LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);
		UAsyncLoadingTests_Shared::OnSerialize.Unbind();

		TestTrue(FString::Printf(TEXT("%s Package1 should be loaded"), *Label), IsValid(Package1));
		TestTrue(FString::Printf(TEXT("%s Object1::Serialize should have run"), *Label), bSawObject1Serialize);
		if (TestNotNull(FString::Printf(TEXT("%s SoftReference should resolve in memory during Object1::Serialize without synchronous load"), *Label), ResolvedDuringSerialize))
		{
			// TestNotNull's non-null guarantee is a SAL annotation, which PVS does not read (V522).
			CA_ASSUME(ResolvedDuringSerialize);
			TestEqual(FString::Printf(TEXT("%s Resolved object should be the top-level asset in Package2"), *Label),
				ResolvedDuringSerialize->GetPathName(),
				FString::Printf(TEXT("%s.%s"), FLoadingTestsScope::PackagePath2, TargetAssetName));
		}

		// Also verify the linker import table cleanly (cook / LOAD_None verification path, no [private] or Failed import).
		if (IsValid(Package1))
		{
			ResetLoaders(Package1);
			const FLinkerLoad* Linker = GetPackageLinker(Package1, FPackagePath::FromPackageNameChecked(FLoadingTestsScope::PackagePath1), LOAD_None, nullptr);
			if (TestNotNull(FString::Printf(TEXT("%s Package1 should get a verified linker"), *Label), Linker) && !bPackageOnlyImport)
			{
				const FObjectImport* DynamicImport = Linker->ImportMap.FindByPredicate(
					[](const FObjectImport& Import) { return Import.ObjectName == TargetAssetName && Import.ClassName == UAsyncLoadingTests_Shared::StaticClass()->GetFName(); });
				if (TestNotNull(FString::Printf(TEXT("%s Linker should have dynamic import for TargetAsset"), *Label), DynamicImport))
				{
					TestTrue(FString::Printf(TEXT("%s Dynamic import should resolve to Package2's top-level export"), *Label), DynamicImport->SourceIndex != INDEX_NONE);
				}
			}
		}

		ResetTestLoaders();
	};

	RunScenario(/*bPackageOnlyImport=*/false);
	RunScenario(/*bPackageOnlyImport=*/true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
