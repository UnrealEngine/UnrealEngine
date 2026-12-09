// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MetaHumanGeometryExportTool.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "MetaHumanSkeletalMeshEditToolConfig.h"
#include "Misc/NotNull.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"

/** Reaches the material step directly, so tests need no solved geometry. */
struct FMetaHumanGeometryExportToolTestAccess
{
	static bool ApplySolvedMeshMaterials(TNotNull<const UMetaHumanGeometryExportTool*> InTool, const FMetaHumanGeometryExportInput& InInput,
		const FMetaHumanSkelMeshToolMeshTargets& InTargets)
	{
		return InTool->ApplySolvedMeshMaterials(InInput, InTargets, NAME_None);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanGeometryExportInputGCTest,
	"MetaHuman.TechTools.GeometryExport.RetainsCachedInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMetaHumanGeometryExportInputGCTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UMetaHumanGeometryExportTool> Tool(NewObject<UMetaHumanGeometryExportTool>());
	TWeakObjectPtr<UMetaHumanSkeletalMeshEditToolConfig> MeshConfig;
	TWeakObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet;
	TWeakObjectPtr<UCharacterMaterialEditConfig> MaterialConfig;
	TWeakObjectPtr<UObject> BagObject;
	TWeakObjectPtr<const UPropertyBag> BagSchema;
	const FName MaterialToolName(TEXT("Skin"));
	{
		UMetaHumanGeometryExportTool::FInitParams InitParams;
		MeshConfig = NewObject<UMetaHumanSkeletalMeshEditToolConfig>();
		ConfigSet = NewObject<UCharacterMaterialEditConfigSet>();
		MaterialConfig = NewObject<UCharacterMaterialEditConfig>(ConfigSet.Get());
		ConfigSet->DefaultAppearance = TEXT("TestAppearance");
		ConfigSet->Appearances.Add(ConfigSet->DefaultAppearance, NewObject<UCharacterMaterialAppearance>(ConfigSet.Get()));
		ConfigSet->Configs.Add(MaterialToolName, MaterialConfig.Get());
		InitParams.Input.MeshConfig = MeshConfig.Get();
		InitParams.Input.MaterialEditConfigSet = ConfigSet.Get();
		FMetaHumanGeometryExportMaterialState& MaterialState = InitParams.Input.MaterialStates.AddDefaulted_GetRef();
		MaterialState.ToolName = MaterialToolName;
		Tool->Initialize(InitParams);

		// Exercise replacement through the commit path as well as initialization. No other owner retains this bag.
		FInstancedPropertyBag UpdatedState;
		UpdatedState.AddProperty(TEXT("Object"), EPropertyBagPropertyType::Object, UObject::StaticClass());
		BagObject = NewObject<UCharacterMaterialAppearance>();
		UpdatedState.SetValueObject(TEXT("Object"), BagObject.Get());
		BagSchema = UpdatedState.GetPropertyBagStruct();
		Tool->SetMaterialState(MaterialToolName, UpdatedState);
	}

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("Mesh config is retained"), MeshConfig.IsValid());
	TestTrue(TEXT("Material-edit config set is retained"), ConfigSet.IsValid());
	TestTrue(TEXT("Material config is retained"), MaterialConfig.IsValid());
	TestTrue(TEXT("Updated bag schema is retained"), BagSchema.IsValid());
	TestTrue(TEXT("Updated bag object is retained"), BagObject.IsValid());
	if (ConfigSet.IsValid())
	{
		TestEqual(TEXT("Appearance lookup survives GC"), Tool->GetAppearanceNames().Num(), 1);
		TestEqual(TEXT("Default appearance survives GC"), Tool->GetDefaultAppearance(), FName(TEXT("TestAppearance")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanGeometryExportSkippedMeshTest,
	"MetaHuman.TechTools.GeometryExport.SkippedMaterialMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMetaHumanGeometryExportSkippedMeshTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet(NewObject<UCharacterMaterialEditConfigSet>());
	ConfigSet->DefaultAppearance = TEXT("Normal");
	ConfigSet->Appearances.Add(ConfigSet->DefaultAppearance, NewObject<UCharacterMaterialAppearance>(ConfigSet.Get()));
	ConfigSet->ReferenceMeshes.Add(TEXT("Face"), FCharacterMaterialReferenceMesh());

	FMetaHumanGeometryExportInput Input;
	Input.MaterialEditConfigSet = ConfigSet.Get();
	Input.CharacterName = TEXT("SkippedMeshTest");

	UMaterialInterface* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	TStrongObjectPtr<USkeletalMesh> FaceMesh(NewObject<USkeletalMesh>());
	FaceMesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Skin"))));
	TStrongObjectPtr<USkeletalMesh> BodyMesh(NewObject<USkeletalMesh>());
	BodyMesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Skin"))));

	FMetaHumanSkelMeshToolMeshTargets Targets;
	Targets.FaceMesh = FaceMesh.Get();
	Targets.BodyMesh = BodyMesh.Get();

	const TStrongObjectPtr<UMetaHumanGeometryExportTool> Tool(NewObject<UMetaHumanGeometryExportTool>());

	// The config set has no Body reference mesh, so the tool skips the body and the material step must report failure.
	AddExpectedMessage(TEXT("target mesh name 'Body' is not a reference mesh"), EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("Material preparation for 'SkippedMeshTest'"), EAutomationExpectedMessageFlags::Contains, 1);
	TestFalse(TEXT("A skipped mesh fails the material step"), FMetaHumanGeometryExportToolTestAccess::ApplySolvedMeshMaterials(Tool.Get(), Input, Targets));

	ConfigSet->ReferenceMeshes.Add(TEXT("Body"), FCharacterMaterialReferenceMesh());
	TestTrue(TEXT("The material step succeeds once both meshes attach"), FMetaHumanGeometryExportToolTestAccess::ApplySolvedMeshMaterials(Tool.Get(), Input, Targets));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
