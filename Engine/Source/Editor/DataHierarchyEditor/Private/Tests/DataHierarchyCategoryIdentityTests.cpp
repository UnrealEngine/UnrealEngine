// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataHierarchyCommonTypes.h"
#include "DataHierarchyViewModelBase.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::DataHierarchyEditor::CategoryIdentityTests
{
	UHierarchyRoot* CreateRoot()
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/DataHierarchyCategoryIdentityTest_%s"), *FGuid::NewGuid().ToString()));
		return Package != nullptr ? NewObject<UHierarchyRoot>(Package, FName("Root")) : nullptr;
	}

	/** Adds a category under Root as if it had been loaded with SavedIdentity, and runs its PostLoad as a load or cook does. */
	UHierarchyCategory* AddLoadedCategory(UHierarchyRoot& Root, FName CategoryName, const FHierarchyElementIdentity& SavedIdentity)
	{
		UHierarchyCategory* Category = Root.AddChild<UHierarchyCategory>();
		if (Category != nullptr)
		{
			Category->SetCategoryName(CategoryName);
			Category->SetIdentity(SavedIdentity);
			Category->SetFlags(RF_NeedPostLoad);
			Category->ConditionalPostLoad();
		}
		return Category;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDataHierarchyCategoryLoadedWithoutIdentityTest, "System.Editor.DataHierarchyEditor.CategoryIdentity.LoadedWithoutIdentityGetsSameIdentityEveryLoad", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDataHierarchyCategoryLoadedWithoutIdentityTest::RunTest(const FString& Parameters)
{
	using namespace UE::DataHierarchyEditor::CategoryIdentityTests;

	UHierarchyRoot* FirstRoot = CreateRoot();
	if (FirstRoot == nullptr)
	{
		AddError(TEXT("Could not create the first root"));
		return false;
	}
	UHierarchyCategory* FirstCategory = AddLoadedCategory(*FirstRoot, FName("Category"), FHierarchyElementIdentity());
	if (FirstCategory == nullptr)
	{
		AddError(TEXT("Could not create the first category"));
		return false;
	}
	const FHierarchyElementIdentity FirstIdentity = FirstCategory->GetPersistentIdentity();
	if (!FirstIdentity.IsValid())
	{
		AddError(TEXT("A category loaded without an identity did not get a valid one"));
		return false;
	}

	// A second load of the same asset recreates the hierarchy at the same path, so move the first one out of the way.
	UPackage* Package = FirstRoot->GetPackage();
	FirstRoot->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	UHierarchyRoot* SecondRoot = NewObject<UHierarchyRoot>(Package, FName("Root"));
	if (SecondRoot == nullptr)
	{
		AddError(TEXT("Could not create the second root"));
		return false;
	}
	UHierarchyCategory* SecondCategory = AddLoadedCategory(*SecondRoot, FName("Category"), FHierarchyElementIdentity());
	if (SecondCategory == nullptr)
	{
		AddError(TEXT("Could not create the second category"));
		return false;
	}

	TestTrue(TEXT("Loading the same category again gives the same identity"), SecondCategory->GetPersistentIdentity() == FirstIdentity);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDataHierarchyCategoryLoadedWithSameNameTest, "System.Editor.DataHierarchyEditor.CategoryIdentity.LoadedWithSameNameGetDifferentIdentities", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDataHierarchyCategoryLoadedWithSameNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::DataHierarchyEditor::CategoryIdentityTests;

	UHierarchyRoot* Root = CreateRoot();
	if (Root == nullptr)
	{
		AddError(TEXT("Could not create the root"));
		return false;
	}
	UHierarchyCategory* First = AddLoadedCategory(*Root, FName("Category"), FHierarchyElementIdentity());
	UHierarchyCategory* Second = AddLoadedCategory(*Root, FName("Category"), FHierarchyElementIdentity());
	if (First == nullptr || Second == nullptr)
	{
		AddError(TEXT("Could not create the categories"));
		return false;
	}

	TestTrue(TEXT("Same-named sibling categories get different identities"), First->GetPersistentIdentity() != Second->GetPersistentIdentity());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDataHierarchyCategoryDifferentAssetsTest, "System.Editor.DataHierarchyEditor.CategoryIdentity.SameNameInDifferentAssetsGetDifferentIdentities", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDataHierarchyCategoryDifferentAssetsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DataHierarchyEditor::CategoryIdentityTests;

	UHierarchyRoot* FirstRoot = CreateRoot();
	UHierarchyRoot* SecondRoot = CreateRoot();
	if (!TestNotNull(TEXT("First root"), FirstRoot) || !TestNotNull(TEXT("Second root"), SecondRoot))
	{
		return false;
	}

	// Identities are compared across assets, e.g. Niagara emitter merges match a parent and a child emitter's elements by identity.
	TestTrue(TEXT("Same-named categories in different assets get different identities"),
		UHierarchyCategory::ConstructIdentity(FirstRoot, FName("Category")) != UHierarchyCategory::ConstructIdentity(SecondRoot, FName("Category")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDataHierarchyCategorySavedIdentityTest, "System.Editor.DataHierarchyEditor.CategoryIdentity.LoadedWithIdentityKeepsIt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDataHierarchyCategorySavedIdentityTest::RunTest(const FString& Parameters)
{
	using namespace UE::DataHierarchyEditor::CategoryIdentityTests;

	UHierarchyRoot* Root = CreateRoot();
	if (Root == nullptr)
	{
		AddError(TEXT("Could not create the root"));
		return false;
	}
	const FHierarchyElementIdentity SavedIdentity({ FGuid(1, 2, 3, 4) }, { FName("Category") });
	UHierarchyCategory* Category = AddLoadedCategory(*Root, FName("Category"), SavedIdentity);
	if (Category == nullptr)
	{
		AddError(TEXT("Could not create the category"));
		return false;
	}

	TestTrue(TEXT("A category loaded with an identity keeps it"), Category->GetPersistentIdentity() == SavedIdentity);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
