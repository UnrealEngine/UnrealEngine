// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Tools/MetaHumanConformFromCustomMeshInteractiveTool.h"

#include "Components/DynamicMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MetaHumanPreviewTestUtils.h"
#include "Tools/MetaHumanConformFromTemplateInteractiveTool.h"
#include "Tools/MetaHumanConformPreviewAppearance.h"
#include "Tools/MetaHumanConformTargetScene.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanConformPreviewAppearanceTest, "MetaHuman.ConformPreview.Appearance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanConformPreviewAppearanceTest::RunTest(const FString&)
{
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet(NewObject<UCharacterMaterialEditConfigSet>());
	ConfigSet->Appearances.Add(TEXT("Normal"), NewObject<UCharacterMaterialAppearance>(ConfigSet.Get()));
	ConfigSet->Appearances.Add(TEXT("Gray"), NewObject<UCharacterMaterialAppearance>(ConfigSet.Get()));
	ConfigSet->DefaultAppearance = TEXT("Normal");
	TStrongObjectPtr<UCharacterMaterialEditTool> MaterialTool(NewObject<UCharacterMaterialEditTool>());
	UCharacterMaterialEditTool::FInitParams InitParams;
	InitParams.ConfigSet = ConfigSet.Get();
	InitParams.ToolName = TEXT("ConformPreviewTest");
	MaterialTool->Initialize(InitParams);

	TStrongObjectPtr<UWorld> World(UWorld::CreateWorld(EWorldType::EditorPreview, false));
	TStrongObjectPtr<UMaterial> PreviewMaterial(NewObject<UMaterial>());
	for (const FName Parameter : { FName(TEXT("Opacity")), FName(TEXT("DepthOffset")) })
	{
		UMaterialExpressionScalarParameter* Expression = NewObject<UMaterialExpressionScalarParameter>(PreviewMaterial.Get());
		Expression->ParameterName = Parameter;
		PreviewMaterial->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
	}
	UMaterialExpressionVectorParameter* Color = NewObject<UMaterialExpressionVectorParameter>(PreviewMaterial.Get());
	Color->ParameterName = TEXT("BaseColor");
	PreviewMaterial->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Color);
	PreviewMaterial->UpdateCachedExpressionData();
	TStrongObjectPtr<UStaticMesh> Source(NewObject<UStaticMesh>());
	UMaterialInterface* SourceMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	Source->GetStaticMaterials().Add(FStaticMaterial(SourceMaterial));
	const UMetaHumanTargetPreviewLoader::FResultPtr Geometry = UE::MetaHuman::Tests::MakePreviewGeometry();

	for (UClass* PropertyClass :
		{ UMetaHumanConformFromTemplateInteractiveToolProperties::StaticClass(), UMetaHumanConformFromCustomMeshInteractiveToolProperties::StaticClass() })
	{
		TStrongObjectPtr<UMetaHumanConformPreviewProperties> Properties(NewObject<UMetaHumanConformPreviewProperties>(GetTransientPackage(), PropertyClass));
		TStrongObjectPtr<UMetaHumanConformTargetScene> Scene(NewObject<UMetaHumanConformTargetScene>());
		TStrongObjectPtr<UMetaHumanConformPreviewAppearance> Appearance(NewObject<UMetaHumanConformPreviewAppearance>());
		int32 PropertyNotifications = 0;
		Appearance->Initialize(
			Properties.Get(), MaterialTool.Get(), TEXT("Gray"), FSimpleDelegate::CreateLambda([&PropertyNotifications]() { ++PropertyNotifications; }));
		Scene->Initialize(World.Get());
		Scene->AddTargetMesh(UE::Geometry::FDynamicMesh3(Geometry->Meshes[0]->Mesh), Source.Get(), PreviewMaterial.Get());
		Appearance->SetTargetScene(Scene.Get());
		UDynamicMeshComponent* Component = Scene->GetTargetMeshComponent(0);
		auto CheckScalar = [this, &Component](const TCHAR* Message, FName Parameter, float Expected)
		{
			UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0));
			if (TestNotNull(TEXT("Preview material is applied to the component"), MID))
			{
				float Value = 0;
				TestTrue(TEXT("Preview parameter exists"), MID->GetScalarParameterValue(FMaterialParameterInfo(Parameter), Value));
				TestEqual(Message, Value, Expected);
			}
		};
		TestTrue(TEXT("Both property types discover the character matcap"), Properties->bHasGrayAppearance);
		Properties->bUsePreviewMaterial = true;
		Properties->bUseGrayMaterialOnMetaHuman = true;
		Properties->Overlay = EMetaHumanConformTargetOverlay::OverlayTarget;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, bUseGrayMaterialOnMetaHuman));
		CheckScalar(TEXT("Target overlay biases the target forward"), TEXT("DepthOffset"), -100.0f);
		TestEqual(TEXT("Character matcap is a temporary override"), MaterialTool->GetPreviewAppearance(), FName(TEXT("Gray")));
		TestEqual(TEXT("Committed character appearance is preserved"), MaterialTool->GetActiveAppearance(), FName(TEXT("Normal")));

		Properties->Overlay = EMetaHumanConformTargetOverlay::OverlayCharacter;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, Overlay));
		CheckScalar(TEXT("Character overlay biases the target behind"), TEXT("DepthOffset"), 100.0f);
		Properties->Overlay = EMetaHumanConformTargetOverlay::NoOverlay;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, Overlay));
		CheckScalar(TEXT("No overlay removes the bias"), TEXT("DepthOffset"), 0.0f);
		Properties->Overlay = EMetaHumanConformTargetOverlay::OverlayTarget;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, Overlay));

		MaterialTool->ClearPreviewAppearance();
		TestFalse(TEXT("External appearance changes update the checkbox"), Properties->bUseGrayMaterialOnMetaHuman);
		CheckScalar(TEXT("External matcap removal disables overlay"), TEXT("DepthOffset"), 0.0f);
		TestEqual(TEXT("External change refreshes the property panel once"), PropertyNotifications, 1);
		Properties->bUseGrayMaterialOnMetaHuman = true;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, bUseGrayMaterialOnMetaHuman));
		Properties->bUsePreviewMaterial = false;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, bUsePreviewMaterial));
		TestTrue(TEXT("Disabling target matcap restores source materials"), Component->GetMaterial(0) == SourceMaterial);

		Properties->bUsePreviewMaterial = true;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, bUsePreviewMaterial));
		CheckScalar(TEXT("Re-enabling matcap restores the selected overlay"), TEXT("DepthOffset"), -100.0f);
		Properties->TargetMeshColor = FLinearColor::Yellow;
		Properties->TargetMeshOpacity = 0.4f;
		Appearance->HandlePropertyModified(GET_MEMBER_NAME_CHECKED(UMetaHumanConformPreviewProperties, TargetMeshColor));
		FLinearColor AppliedColor;
		TestTrue(TEXT("Applied material has the color parameter"),
			Component->GetMaterial(0)->GetVectorParameterValue(FMaterialParameterInfo(TEXT("BaseColor")), AppliedColor));
		TestEqual(TEXT("Shared target color is applied"), AppliedColor, FLinearColor::Yellow);
		CheckScalar(TEXT("Shared target opacity is applied"), TEXT("Opacity"), 0.4f);
		TestFalse(TEXT("Target selection stays with the owning tool"), Appearance->HandlePropertyModified(TEXT("HeadMesh")));

		const int32 NotificationsBeforeShutdown = PropertyNotifications;
		Appearance->Shutdown();
		TestEqual(TEXT("Shutdown removes the temporary override"), MaterialTool->GetPreviewAppearance(), NAME_None);
		MaterialTool->SetPreviewAppearance(TEXT("Gray"));
		MaterialTool->ClearPreviewAppearance();
		TestEqual(TEXT("Shutdown unbinds appearance notifications"), PropertyNotifications, NotificationsBeforeShutdown);
		Scene->Shutdown();
	}
	World->DestroyWorld(false);
	MaterialTool->Shutdown();

	TStrongObjectPtr<UMetaHumanConformFromTemplateInteractiveToolProperties> Template(NewObject<UMetaHumanConformFromTemplateInteractiveToolProperties>());
	TStrongObjectPtr<UMetaHumanConformFromCustomMeshInteractiveToolProperties> Custom(NewObject<UMetaHumanConformFromCustomMeshInteractiveToolProperties>());
	const FString CacheKey = TEXT("ConformPreviewAppearanceTest");
	Template->Overlay = EMetaHumanConformTargetOverlay::OverlayCharacter;
	Template->TargetMeshOpacity = 0.25f;
	Template->bHasGrayAppearance = true;
	Template->SaveProperties(nullptr, CacheKey);
	Custom->Overlay = EMetaHumanConformTargetOverlay::OverlayTarget;
	Custom->TargetMeshOpacity = 0.75f;
	Custom->SaveProperties(nullptr, CacheKey);
	Template->Overlay = Custom->Overlay = EMetaHumanConformTargetOverlay::NoOverlay;
	Template->TargetMeshOpacity = Custom->TargetMeshOpacity = 1.0f;
	Template->bHasGrayAppearance = false;
	Template->RestoreProperties(nullptr, CacheKey);
	Custom->RestoreProperties(nullptr, CacheKey);
	TestEqual(TEXT("Template restores inherited overlay independently"), Template->Overlay, EMetaHumanConformTargetOverlay::OverlayCharacter);
	TestEqual(TEXT("Custom mesh restores inherited overlay independently"), Custom->Overlay, EMetaHumanConformTargetOverlay::OverlayTarget);
	TestEqual(TEXT("Template restores inherited opacity"), Template->TargetMeshOpacity, 0.25f);
	TestEqual(TEXT("Custom mesh restores inherited opacity"), Custom->TargetMeshOpacity, 0.75f);
	TestFalse(TEXT("Availability remains transient when properties are inherited"), Template->bHasGrayAppearance);
	return true;
}
#endif
