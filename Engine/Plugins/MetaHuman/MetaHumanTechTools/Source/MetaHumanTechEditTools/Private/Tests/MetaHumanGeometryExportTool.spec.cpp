// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanGeometryExportTool.h"
#include "MetaHumanSkeletalMeshEditToolConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanGeometryExportInputGCTest,
	"MetaHuman.TechTools.GeometryExport.RetainsCachedInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMetaHumanGeometryExportInputGCTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UMetaHumanGeometryExportTool> Tool(NewObject<UMetaHumanGeometryExportTool>());
	TWeakObjectPtr<UMetaHumanSkeletalMeshEditToolConfig> MeshConfig;
	TWeakObjectPtr<UCharacterPreviewMaterialsConfig> PreviewConfig;
	TWeakObjectPtr<UCharacterMaterialEditConfig> MaterialConfig;
	TWeakObjectPtr<UObject> BagObject;
	TWeakObjectPtr<const UPropertyBag> BagSchema;
	const FName MaterialToolName(TEXT("Skin"));
	{
		UMetaHumanGeometryExportTool::FInitParams InitParams;
		MeshConfig = NewObject<UMetaHumanSkeletalMeshEditToolConfig>();
		PreviewConfig = NewObject<UCharacterPreviewMaterialsConfig>();
		MaterialConfig = NewObject<UCharacterMaterialEditConfig>();
		PreviewConfig->DefaultAppearance = TEXT("TestAppearance");
		PreviewConfig->Configs.Add(PreviewConfig->DefaultAppearance, NewObject<UCharacterPreviewMaterialConfig>());
		InitParams.Input.MeshConfig = MeshConfig.Get();
		InitParams.Input.PreviewMaterialsConfig = PreviewConfig.Get();
		FMetaHumanGeometryExportMaterialState& MaterialState = InitParams.Input.MaterialStates.AddDefaulted_GetRef();
		MaterialState.ToolName = MaterialToolName;
		MaterialState.Config = MaterialConfig.Get();
		Tool->Initialize(InitParams);

		// Exercise replacement through the commit path as well as initialization. No other owner retains this bag.
		FInstancedPropertyBag UpdatedState;
		UpdatedState.AddProperty(TEXT("Object"), EPropertyBagPropertyType::Object, UObject::StaticClass());
		BagObject = NewObject<UCharacterPreviewMaterialConfig>();
		UpdatedState.SetValueObject(TEXT("Object"), BagObject.Get());
		BagSchema = UpdatedState.GetPropertyBagStruct();
		Tool->SetMaterialState(MaterialToolName, UpdatedState);
	}

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("Mesh config is retained"), MeshConfig.IsValid());
	TestTrue(TEXT("Preview config is retained"), PreviewConfig.IsValid());
	TestTrue(TEXT("Material config is retained"), MaterialConfig.IsValid());
	TestTrue(TEXT("Updated bag schema is retained"), BagSchema.IsValid());
	TestTrue(TEXT("Updated bag object is retained"), BagObject.IsValid());
	if (PreviewConfig.IsValid())
	{
		TestEqual(TEXT("Appearance lookup survives GC"), Tool->GetAppearanceNames().Num(), 1);
		TestEqual(TEXT("Default appearance survives GC"), Tool->GetDefaultAppearance(), FName(TEXT("TestAppearance")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
