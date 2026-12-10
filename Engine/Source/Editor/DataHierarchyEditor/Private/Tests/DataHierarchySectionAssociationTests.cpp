// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataHierarchyCommonTypes.h"
#include "DataHierarchyViewModelBase.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDataHierarchyLoadedSectionAssociationTest, "System.Editor.DataHierarchyEditor.SectionAssociation.LoadedAssociationToUnlistedSectionIsDropped", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDataHierarchyLoadedSectionAssociationTest::RunTest(const FString& Parameters)
{
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/DataHierarchySectionAssociationTest_%s"), *FGuid::NewGuid().ToString()));
	UHierarchyRoot* Root = NewObject<UHierarchyRoot>(Package, FName("Root"));
	UHierarchySection* ListedSection = NewObject<UHierarchySection>(Root, FName("Listed"));
	Root->GetSectionDataMutable().Add(ListedSection);
	UHierarchySection* UnlistedSection = NewObject<UHierarchySection>(Root, FName("Unlisted"));
	// A category duplicated from another hierarchy still points at that hierarchy's section until it is remapped by name.
	UHierarchyRoot* OtherRoot = NewObject<UHierarchyRoot>(Package, FName("OtherRoot"));
	UHierarchySection* OtherRootSection = NewObject<UHierarchySection>(OtherRoot, FName("OtherSection"));
	OtherRoot->GetSectionDataMutable().Add(OtherRootSection);

	// Loads a category associated with Section and returns the section it is associated with afterwards.
	auto LoadCategoryAssociatedWith = [Root](FName CategoryName, const UHierarchySection* Section)
	{
		UHierarchyCategory* Category = Root->AddChild<UHierarchyCategory>();
		Category->SetCategoryName(CategoryName);
		Category->FindOrAddMetaDataOfType<FDataHierarchyElementMetaData_SectionAssociation>()->Section = Section;
		Category->SetFlags(RF_NeedPostLoad);
		Category->ConditionalPostLoad();
		const FDataHierarchyElementMetaData_SectionAssociation* Association = Category->FindMetaDataOfType<FDataHierarchyElementMetaData_SectionAssociation>();
		return Association != nullptr ? Association->Section.Get() : nullptr;
	};

	TestTrue(TEXT("A category keeps its association with a section in the hierarchy's section list"), LoadCategoryAssociatedWith(FName("WithListed"), ListedSection) == ListedSection);
	TestNull(TEXT("A category drops its association with a section of its hierarchy missing from the section list"), LoadCategoryAssociatedWith(FName("WithUnlisted"), UnlistedSection));
	TestTrue(TEXT("A category keeps its association with another hierarchy's section"), LoadCategoryAssociatedWith(FName("WithOtherRoot"), OtherRootSection) == OtherRootSection);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
