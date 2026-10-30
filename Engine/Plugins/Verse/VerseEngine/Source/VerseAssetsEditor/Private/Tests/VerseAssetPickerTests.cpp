// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Containers/Array.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Templates/SharedPointer.h"
#include "Tests/VerseAssetPickerTestObject.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"
#include "VerseAssetEditorUtils.h"

namespace UE::VerseAssetsEditor::Tests
{
	static TSharedPtr<IPropertyHandle> FindPropertyHandle(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, FName PropertyName)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
		{
			TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
			if (Handle.IsValid() && Handle->GetProperty() && Handle->GetProperty()->GetFName() == PropertyName)
			{
				return Handle;
			}

			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children, true);
			if (TSharedPtr<IPropertyHandle> Found = FindPropertyHandle(Children, PropertyName))
			{
				return Found;
			}
		}
		return nullptr;
	}
}

/** Picks a material through the same path as the details panel picker on an object whose outer entity's name contains a space. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickerOuterNameWithSpaceTest,
	"System.Verse.Assets.Picker.OuterNameWithSpace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseAssetPickerOuterNameWithSpaceTest::RunTest(const FString& Parameters)
{
	UVerseAssetPickerTestObject* OwnerWithSpace = NewObject<UVerseAssetPickerTestObject>(GetTransientPackage(), FName("Entity With Space"));
	UVerseAssetPickerTestObject* Target = NewObject<UVerseAssetPickerTestObject>(OwnerWithSpace, FName("Target"));

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	RowGenerator->SetObjects({ Target });

	const TSharedPtr<IPropertyHandle> MaterialHandle = UE::VerseAssetsEditor::Tests::FindPropertyHandle(
		RowGenerator->GetRootTreeNodes(), GET_MEMBER_NAME_CHECKED(UVerseAssetPickerTestObject, Material));
	if (!TestTrue(TEXT("Material property handle found"), MaterialHandle.IsValid()))
	{
		return false;
	}

	UMaterial* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	UE::VerseAssetsEditor::SetPropertyToNewVerseAsset(MaterialHandle.ToSharedRef(), verse::material::StaticClass(), FAssetData(DefaultMaterial), /*bCopyMatchingParams*/ false);

	verse::material* PickedMaterial = Cast<verse::material>(Target->Material);
	if (!TestNotNull(TEXT("Picked material is assigned"), PickedMaterial))
	{
		return false;
	}
	TestTrue(TEXT("Wrapper path carries the space"), PickedMaterial->GetPathName().Contains(TEXT(" ")));
	TestEqual(TEXT("Wrapper is owned by the edited object"), PickedMaterial->GetOuter(), static_cast<UObject*>(Target));
	TestEqual(TEXT("Wrapper references the picked asset"), PickedMaterial->GetSoftObjectPtr().ToString(), DefaultMaterial->GetPathName());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
