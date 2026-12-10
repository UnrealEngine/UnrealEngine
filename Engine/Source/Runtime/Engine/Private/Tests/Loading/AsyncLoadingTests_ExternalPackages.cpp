// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Case 1: Two objects with one name, under different outers of a package, saved in the same external package:
 * each import must resolve to its own object.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadingTests_ExternalPackages_SameNameObjects, TEXT("System.Engine.Loading.ExternalPackages.SameNameObjects"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoadingTests_ExternalPackages_SameNameObjects::RunTest(const FString& Parameters)
{
	static const TCHAR* const ChildName = TEXT("Child");

	auto MutateObjects =
		[](FLoadingTestsScope& Scope)
		{
			auto AddParent =
				[&Scope](const TCHAR* ParentName)
				{
					UAsyncLoadingTests_Shared* Parent = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, ParentName, RF_Public);
					UAsyncLoadingTests_Shared* Child = NewObject<UAsyncLoadingTests_Shared>(Parent, ChildName, RF_Public);
					Child->SetExternalPackage(Scope.Package2);
					Parent->HardReference = Child;
					return Parent;
				};

			UAsyncLoadingTests_Shared* ParentA = AddParent(TEXT("ParentA"));
			UAsyncLoadingTests_Shared* ParentB = AddParent(TEXT("ParentB"));
			Scope.Object1->HardReference = ParentA;
			Scope.Object1->HardReference2 = ParentB;
			// The asset of the external package references the children, so that they are saved in it
			Scope.Object2->HardReference = ParentA->HardReference;
			Scope.Object2->HardReference2 = ParentB->HardReference;
		};

	FLoadingTestsScope LoadingTestScope(this, MutateObjects);

	UAsyncLoadingTests_Shared* Object1 = LoadObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
	TestNotNull(TEXT("Object1 should have been loaded"), Object1);
	if (!Object1)
	{
		return true;
	}

	UAsyncLoadingTests_Shared* ParentA = Cast<UAsyncLoadingTests_Shared>(Object1->HardReference);
	UAsyncLoadingTests_Shared* ParentB = Cast<UAsyncLoadingTests_Shared>(Object1->HardReference2);
	TestNotNull(TEXT("ParentA should have been loaded"), ParentA);
	TestNotNull(TEXT("ParentB should have been loaded"), ParentB);
	if (!ParentA || !ParentB)
	{
		return true;
	}

	UObject* ChildA = ParentA->HardReference;
	UObject* ChildB = ParentB->HardReference;
	TestNotNull(TEXT("The child of ParentA should have been loaded"), ChildA);
	TestNotNull(TEXT("The child of ParentB should have been loaded"), ChildB);
	if (ChildA && ChildB)
	{
		TestNotEqual(TEXT("Each parent should reference its own child"), ChildA, ChildB);
		TestEqual<UObject*>(TEXT("The outer of the child of ParentA"), ChildA->GetOuter(), ParentA);
		TestEqual<UObject*>(TEXT("The outer of the child of ParentB"), ChildB->GetOuter(), ParentB);
		TestEqual(TEXT("The package of the child of ParentA"), ChildA->GetPackage()->GetName(), FString(FLoadingTestsScope::PackagePath2));
		TestEqual(TEXT("The package of the child of ParentB"), ChildB->GetPackage()->GetName(), FString(FLoadingTestsScope::PackagePath2));
	}

	return true;
}

/**
 * Case 2: Subobjects with the same relative path under two same-named external roots in the same external package:
 * each import must resolve to its own subobject.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadingTests_ExternalPackages_SameNameSubobjects, TEXT("System.Engine.Loading.ExternalPackages.SameNameSubobjects"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoadingTests_ExternalPackages_SameNameSubobjects::RunTest(const FString& Parameters)
{
	auto MutateObjects =
		[](FLoadingTestsScope& Scope)
		{
			auto AddBranch =
				[&Scope](const TCHAR* ParentName)
				{
					UAsyncLoadingTests_Shared* Parent = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, ParentName, RF_Public);
					UAsyncLoadingTests_Shared* Root = NewObject<UAsyncLoadingTests_Shared>(Parent, TEXT("MeshEntity"), RF_Public);
					Root->SetExternalPackage(Scope.Package2);
					UAsyncLoadingTests_Shared* Sub = NewObject<UAsyncLoadingTests_Shared>(Root, TEXT("Comp0"), RF_Public);
					Root->HardReference = Sub;
					Parent->HardReference = Sub;
					return Parent;
				};

			UAsyncLoadingTests_Shared* ParentA = AddBranch(TEXT("ParentA"));
			UAsyncLoadingTests_Shared* ParentB = AddBranch(TEXT("ParentB"));
			Scope.Object1->HardReference = ParentA;
			Scope.Object1->HardReference2 = ParentB;
			Scope.Object2->HardReference = ParentA->HardReference;
			Scope.Object2->HardReference2 = ParentB->HardReference;
		};

	FLoadingTestsScope LoadingTestScope(this, MutateObjects);

	UAsyncLoadingTests_Shared* Object1 = LoadObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
	UAsyncLoadingTests_Shared* ParentA = Object1 ? Cast<UAsyncLoadingTests_Shared>(Object1->HardReference) : nullptr;
	UAsyncLoadingTests_Shared* ParentB = Object1 ? Cast<UAsyncLoadingTests_Shared>(Object1->HardReference2) : nullptr;
	UObject* SubA = ParentA ? ParentA->HardReference.Get() : nullptr;
	UObject* SubB = ParentB ? ParentB->HardReference.Get() : nullptr;
	TestNotNull(TEXT("SubA should have been loaded"), SubA);
	TestNotNull(TEXT("SubB should have been loaded"), SubB);
	if (SubA && SubB)
	{
		TestNotEqual(TEXT("Each parent should reference its own subobject"), SubA, SubB);
		TestEqual<UObject*>(TEXT("SubA outer's outer should be ParentA"), SubA->GetOuter()->GetOuter(), ParentA);
		TestEqual<UObject*>(TEXT("SubB outer's outer should be ParentB"), SubB->GetOuter()->GetOuter(), ParentB);
	}

	return true;
}

/**
 * Case 5: An object renamed away and back before the loader handles the renames still resolves the imports of it,
 * whether it is saved in the package of its outer or in an external package.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadingTests_ExternalPackages_RenameAwayAndBack, TEXT("System.Engine.Loading.ExternalPackages.RenameAwayAndBack"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoadingTests_ExternalPackages_RenameAwayAndBack::RunTest(const FString& Parameters)
{
	auto MutateObjects =
		[](FLoadingTestsScope& Scope)
		{
			UAsyncLoadingTests_Shared* Parent = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, TEXT("Parent"), RF_Public);
			UAsyncLoadingTests_Shared* LocalChild = NewObject<UAsyncLoadingTests_Shared>(Parent, TEXT("LocalChild"), RF_Public);
			UAsyncLoadingTests_Shared* ExternalChild = NewObject<UAsyncLoadingTests_Shared>(Parent, TEXT("ExternalChild"), RF_Public);
			ExternalChild->SetExternalPackage(Scope.Package2);
			Parent->HardReference = LocalChild;
			Parent->HardReference2 = ExternalChild;
			Scope.Object1->HardReference = Parent;
			// The asset of the external package references the child, so that it is saved in it
			Scope.Object2->HardReference = ExternalChild;
		};

	FLoadingTestsScope LoadingTestScope(this, MutateObjects);

	UAsyncLoadingTests_Shared* Object1 = LoadObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
	UAsyncLoadingTests_Shared* Parent = Object1 ? Cast<UAsyncLoadingTests_Shared>(Object1->HardReference) : nullptr;
	UObject* LocalChild = Parent ? Parent->HardReference.Get() : nullptr;
	UObject* ExternalChild = Parent ? Parent->HardReference2.Get() : nullptr;
	TestNotNull(TEXT("The local child should have been loaded"), LocalChild);
	TestNotNull(TEXT("The external child should have been loaded"), ExternalChild);
	if (!LocalChild || !ExternalChild)
	{
		return true;
	}
	FlushAsyncLoading();

	for (UObject* Object : { LocalChild, ExternalChild })
	{
		const FString Name = Object->GetName();
		Object->Rename(*(FString(TEXT("TRASH_")) + Name), nullptr, REN_DontCreateRedirectors);
		Object->Rename(*Name, nullptr, REN_DontCreateRedirectors);
	}

	// The loader handles the renames at its next load
	LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);
	FlushAsyncLoading();

	// An importer of the external child, loaded after the renames
	UAsyncLoadingTests_Shared* Object2 = LoadObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath2);
	TestNotNull(TEXT("Object2 should have been loaded"), Object2);
	if (Object2)
	{
		TestEqual<UObject*>(TEXT("Object2 should reference the external child"), Object2->HardReference.Get(), ExternalChild);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
