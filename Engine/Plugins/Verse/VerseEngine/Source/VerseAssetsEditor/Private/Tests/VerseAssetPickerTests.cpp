// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Containers/Array.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Templates/SharedPointer.h"
#include "Tests/VerseAssetPickerTestObject.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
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

namespace UE::VerseAssetsEditor::Tests
{
	/** A registry entry of AssetClass for class checks, with no asset behind it. */
	static FAssetData MakeFakeAssetData(const UClass* AssetClass)
	{
		return FAssetData(FName("/Game/VerseAssetPickerTests/FakeAsset"), FName("/Game/VerseAssetPickerTests"), FName("FakeAsset"), AssetClass->GetClassPathName());
	}
}

/** A base class whose asset class the asset is an instance of wraps it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickerUnreflectedBaseClassMatchTest,
	"System.Verse.Assets.Picker.UnreflectedBaseClassMatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseAssetPickerUnreflectedBaseClassMatchTest::RunTest(const FString& Parameters)
{
	UClass* const TextureClass = verse::texture::StaticClass();
	const TArray<TObjectKey<UClass>> BaseClasses = { TextureClass };
	const FAssetData Texture = UE::VerseAssetsEditor::Tests::MakeFakeAssetData(UTexture2D::StaticClass());

	TestEqual(TEXT("Texture base wraps a Texture2D"), UE::VerseAssetsEditor::FindUnreflectedVerseAssetBaseClass(Texture, BaseClasses), TextureClass);
	return true;
}

/** No base class wraps an asset of an unrelated class. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickerUnreflectedBaseClassMismatchTest,
	"System.Verse.Assets.Picker.UnreflectedBaseClassMismatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseAssetPickerUnreflectedBaseClassMismatchTest::RunTest(const FString& Parameters)
{
	const TArray<TObjectKey<UClass>> BaseClasses = { verse::texture::StaticClass() };
	const FAssetData Mesh = UE::VerseAssetsEditor::Tests::MakeFakeAssetData(UStaticMesh::StaticClass());

	TestNull(TEXT("Texture base rejects a StaticMesh"), UE::VerseAssetsEditor::FindUnreflectedVerseAssetBaseClass(Mesh, BaseClasses));
	return true;
}

/** The first matching base class wins, in the order given. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickerUnreflectedBaseClassFirstMatchTest,
	"System.Verse.Assets.Picker.UnreflectedBaseClassFirstMatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseAssetPickerUnreflectedBaseClassFirstMatchTest::RunTest(const FString& Parameters)
{
	UClass* const TextureBaseClass = verse::texture_base::StaticClass();
	UClass* const TextureClass = verse::texture::StaticClass();
	const FAssetData Texture = UE::VerseAssetsEditor::Tests::MakeFakeAssetData(UTexture2D::StaticClass());

	const TArray<TObjectKey<UClass>> TextureBaseFirst = { TextureBaseClass, TextureClass };
	TestEqual(TEXT("texture_base listed first wins"), UE::VerseAssetsEditor::FindUnreflectedVerseAssetBaseClass(Texture, TextureBaseFirst), TextureBaseClass);

	const TArray<TObjectKey<UClass>> TextureFirst = { TextureClass, TextureBaseClass };
	TestEqual(TEXT("texture listed first wins"), UE::VerseAssetsEditor::FindUnreflectedVerseAssetBaseClass(Texture, TextureFirst), TextureClass);
	return true;
}

/** A base class without an asset class wraps nothing. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickerUnreflectedBaseClassNullAssetClassTest,
	"System.Verse.Assets.Picker.UnreflectedBaseClassNullAssetClass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseAssetPickerUnreflectedBaseClassNullAssetClassTest::RunTest(const FString& Parameters)
{
	const TArray<TObjectKey<UClass>> BaseClasses = { verse::asset::StaticClass() };
	const FAssetData Texture = UE::VerseAssetsEditor::Tests::MakeFakeAssetData(UTexture2D::StaticClass());

	TestNull(TEXT("Asset base rejects a Texture2D"), UE::VerseAssetsEditor::FindUnreflectedVerseAssetBaseClass(Texture, BaseClasses));
	return true;
}

/** No base classes wrap nothing. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickerUnreflectedBaseClassNoBasesTest,
	"System.Verse.Assets.Picker.UnreflectedBaseClassNoBases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseAssetPickerUnreflectedBaseClassNoBasesTest::RunTest(const FString& Parameters)
{
	const TArray<TObjectKey<UClass>> NoBaseClasses;
	const FAssetData Texture = UE::VerseAssetsEditor::Tests::MakeFakeAssetData(UTexture2D::StaticClass());

	TestNull(TEXT("Empty base list rejects a Texture2D"), UE::VerseAssetsEditor::FindUnreflectedVerseAssetBaseClass(Texture, NoBaseClasses));
	return true;
}

/** Each base class lists its asset class once, and a base class without one lists nothing. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickerRootClassesTest,
	"System.Verse.Assets.Picker.RootClasses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseAssetPickerRootClassesTest::RunTest(const FString& Parameters)
{
	const FTopLevelAssetPath TexturePath = UTexture::StaticClass()->GetClassPathName();
	const FTopLevelAssetPath Texture2DPath = UTexture2D::StaticClass()->GetClassPathName();

	const TArray<TObjectKey<UClass>> TextureBase = { verse::texture::StaticClass() };
	TArray<FTopLevelAssetPath> AssetClasses;
	UE::VerseAssetsEditor::GetVerseAssetRootClasses(TextureBase, AssetClasses);
	TestTrue(TEXT("Texture base lists Texture2D only"), AssetClasses == TArray<FTopLevelAssetPath>{ Texture2DPath });

	const TArray<TObjectKey<UClass>> OverlappingBases = { verse::texture_base::StaticClass(), verse::texture::StaticClass(), verse::texture::StaticClass() };
	AssetClasses.Reset();
	UE::VerseAssetsEditor::GetVerseAssetRootClasses(OverlappingBases, AssetClasses);
	TestTrue(TEXT("Each asset class is listed once, in base class order"), AssetClasses == TArray<FTopLevelAssetPath>{ TexturePath, Texture2DPath });

	const TArray<TObjectKey<UClass>> AssetBase = { verse::asset::StaticClass() };
	AssetClasses.Reset();
	UE::VerseAssetsEditor::GetVerseAssetRootClasses(AssetBase, AssetClasses);
	TestTrue(TEXT("Asset base lists nothing"), AssetClasses.IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
