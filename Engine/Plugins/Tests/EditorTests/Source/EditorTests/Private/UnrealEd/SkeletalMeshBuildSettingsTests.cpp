// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshBuildSettingsTestTypes.h"

#include "AssetCompilingManager.h"
#include "Engine/RendererSettings.h"
#include "Engine/SkeletalMeshSampling.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshEngineData.h"
#include "SkinnedAssetCompiler.h"
#include "SkinnedAssetEngineFunctions.h"
#include "UObject/Package.h"
#include "UObject/PerPlatformProperties.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletalMeshBuildSettingsTestTypes)

TOptional<FSkinnedAssetBuildSettings> FSkeletalMeshBuildSettingsTestExtension::GetBuildSettings(const ITargetPlatform& TargetPlatform) const
{
	return GetOwner().TestSettings;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::Private::SkeletalMeshBuildSettingsTest
{

// Builds a new mesh from the geometry of the engine's skeletal cube. False after an error if the cube can't be used.
bool BuildFromCube(FAutomationTestBase& Test, USkeletalMesh* Mesh)
{
	USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	FMeshDescription Description;
	if (!Test.TestNotNull(TEXT("The engine's skeletal cube"), Cube) || !Test.TestTrue(TEXT("The cube has a mesh description"), Cube->CloneMeshDescription(0, Description)))
	{
		return false;
	}

	Mesh->PreEditChange(nullptr);
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetSkeleton(Cube->GetPartial<FSkeletalMeshEngineData>().GetSkeleton());
	Mesh->SetRefSkeleton(Cube->GetRefSkeleton());
	Mesh->CalculateInvRefMatrices();
	Mesh->SetMaterials(Cube->GetMaterials());
	Mesh->AddLODInfo(*Cube->GetLODInfo(0));
	Mesh->GetImportedModel()->LODModels.Add(new FSkeletalMeshLODModel());
	Mesh->CreateMeshDescription(0, MoveTemp(Description));
	Mesh->CommitMeshDescription(0);
	Mesh->PostEditChange();
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	return true;
}

// The same for a mesh that is built with the given settings. Null after an error.
USkeletalMeshBuildSettingsTestMesh* BuildCube(FAutomationTestBase& Test, const TOptional<FSkinnedAssetBuildSettings>& Settings)
{
	USkeletalMeshBuildSettingsTestMesh* Mesh = NewObject<USkeletalMeshBuildSettingsTestMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	Mesh->TestSettings = Settings;
	return BuildFromCube(Test, Mesh) ? Mesh : nullptr;
}

int32 GetNumRenderLODs(const USkeletalMesh& Mesh)
{
	const FSkeletalMeshRenderData* RenderData = Mesh.GetResourceForRendering();
	return RenderData ? RenderData->LODRenderData.Num() : 0;
}

} // namespace UE::Private::SkeletalMeshBuildSettingsTest

/** A mesh whose class supplies no build settings is reported, and neither built nor given a key. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildSettingsMissingTest, "Editor.Meshes.SkeletalMesh.BuildSettings.Missing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshBuildSettingsMissingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshBuildSettingsTest;
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();

	// Catches: a mesh that is cached under a key with made up settings, where another mesh or a later build finds it
	AddExpectedErrorPlain(TEXT("its class SkeletalMeshBuildSettingsTestMesh doesn't return the build settings"), EAutomationExpectedErrorFlags::Contains, 0);
	USkeletalMeshBuildSettingsTestMesh* Mesh = BuildCube(*this, {});
	if (!Mesh)
	{
		return false;
	}
	TestEqual(TEXT("The mesh isn't built"), GetNumRenderLODs(*Mesh), 0);
	TestTrue(TEXT("The mesh has no key"), Mesh->BuildDerivedDataKey(Platform).IsEmpty());

	// Catches: a crash when the triangles to sample are read from render data that the mesh doesn't have
	Mesh->GetLODInfo(0)->bSupportUniformlyDistributedSampling = true;
	FSkeletalMeshSamplingInfo SamplingInfo;
	FSkeletalMeshSamplingRegion& Region = SamplingInfo.Regions.AddDefaulted_GetRef();
	Region.LODIndex = 0;
	Region.bSupportUniformlyDistributedSampling = true;
	Mesh->SetSamplingInfo(SamplingInfo);
	Mesh->Build();
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	TestEqual(TEXT("The mesh with a sampling region isn't built"), GetNumRenderLODs(*Mesh), 0);
	TestTrue(TEXT("The region has no triangles"), Mesh->GetSamplingInfo().GetRegionBuiltData(0).TriangleIndices.IsEmpty());

	// Catches: minimum LODs that are replaced by 0 because the mesh has no render data to compare them with
	Mesh->SetMinLod(FPerPlatformInt(0));
	FDataValidationContext ValidationContext;
	Mesh->IsDataValid(ValidationContext);
	TestEqual(TEXT("The minimum LOD isn't reported"), ValidationContext.GetNumWarnings(), 0u);

	// The same mesh is built when it has the settings
	Mesh->TestSettings = FSkinnedAssetEngineFunctions::MakeBuildSettings(*Platform);
	Mesh->Build();
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	TestEqual(TEXT("The mesh is built with the settings"), GetNumRenderLODs(*Mesh), 1);
	TestFalse(TEXT("The region has triangles with the settings"), Mesh->GetSamplingInfo().GetRegionBuiltData(0).TriangleIndices.IsEmpty());
	TestFalse(TEXT("The mesh has a key with the settings"), Mesh->BuildDerivedDataKey(Platform).IsEmpty());
	return true;
}

/** Every build setting changes the key, and skeletal meshes have those of the project. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildSettingsKeyTest, "Editor.Meshes.SkeletalMesh.BuildSettings.Key", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshBuildSettingsKeyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshBuildSettingsTest;
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();

	const FSkinnedAssetBuildSettings Settings = FSkinnedAssetEngineFunctions::MakeBuildSettings(*Platform);
	USkeletalMeshBuildSettingsTestMesh* Mesh = BuildCube(*this, Settings);
	if (!Mesh)
	{
		return false;
	}
	const FString Key = Mesh->BuildDerivedDataKey(Platform);

	// Catches: a setting that changes without a rebuild, so that meshes keep the data of the old setting
	const auto TestChange = [this, Mesh, Platform, &Settings, &Key](const TCHAR* What, TFunctionRef<void(FSkinnedAssetBuildSettings&)> Change)
	{
		FSkinnedAssetBuildSettings Changed = Settings;
		Change(Changed);
		Mesh->TestSettings = Changed;
		TestNotEqual(What, Mesh->BuildDerivedDataKey(Platform), Key);
		Mesh->TestSettings = Settings;
		TestEqual(TEXT("The key is back with the setting"), Mesh->BuildDerivedDataKey(Platform), Key);
	};
	TestChange(TEXT("MaxGPUSkinBones is in the key"), [](FSkinnedAssetBuildSettings& Changed) { ++Changed.MaxGPUSkinBones; });
	TestChange(TEXT("DefaultBoneInfluenceLimit is in the key"), [](FSkinnedAssetBuildSettings& Changed) { ++Changed.DefaultBoneInfluenceLimit; });
	TestChange(TEXT("bUnlimitedBoneInfluences is in the key"), [](FSkinnedAssetBuildSettings& Changed) { Changed.bUnlimitedBoneInfluences = !Changed.bUnlimitedBoneInfluences; });
	TestChange(TEXT("bStoreDuplicatedVertices is in the key"), [](FSkinnedAssetBuildSettings& Changed) { Changed.bStoreDuplicatedVertices = !Changed.bStoreDuplicatedVertices; });

	// Builds on other threads read the project's setting
	FAssetCompilingManager::Get().FinishAllCompilation();
	URendererSettings* RendererSettings = GetMutableDefault<URendererSettings>();
	const int32 OtherLimit = Settings.DefaultBoneInfluenceLimit == 7 ? 6 : 7;
	const TGuardValue<FPerPlatformInt> Guard(RendererSettings->DefaultBoneInfluenceLimit, FPerPlatformInt(OtherLimit));
	const TOptional<FSkinnedAssetBuildSettings> MeshSettings = GetMutableDefault<USkeletalMesh>()->GetPartial<FSkinnedAssetExtension>().GetBuildSettings(*Platform);
	if (TestTrue(TEXT("Skeletal meshes have settings"), MeshSettings.IsSet()) && MeshSettings)
	{
		TestEqual(TEXT("The bone influence limit is the project's"), MeshSettings->DefaultBoneInfluenceLimit, OtherLimit);
		TestEqual(TEXT("The most bones of a section"), MeshSettings->MaxGPUSkinBones, Settings.MaxGPUSkinBones);
		TestEqual(TEXT("Unlimited bone influences"), MeshSettings->bUnlimitedBoneInfluences, Settings.bUnlimitedBoneInfluences);
		TestEqual(TEXT("Duplicated vertices"), MeshSettings->bStoreDuplicatedVertices, Settings.bStoreDuplicatedVertices);
	}
	return true;
}

/** The render data of clothing is in the key of a mesh when one of its sections has the clothing. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildSettingsClothingKeyTest, "Editor.Meshes.SkeletalMesh.BuildSettings.ClothingKey", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshBuildSettingsClothingKeyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshBuildSettingsTest;
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();

	// Not the test mesh: what skeletal meshes add to the key for clothing comes from their own extension
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!BuildFromCube(*this, Mesh))
	{
		return false;
	}
	USkeletalMeshBuildSettingsTestClothing* Clothing = NewObject<USkeletalMeshBuildSettingsTestClothing>(Mesh);
	Clothing->SetAssetGuid(FGuid(1, 2, 3, 4));
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetMeshClothingAssets({ Clothing });

	// The sections get their clothing from the user data when the key is built
	FSkeletalMeshLODModel& LODModel = Mesh->GetImportedModel()->LODModels[0];
	if (!TestFalse(TEXT("The mesh has a section"), LODModel.Sections.IsEmpty()))
	{
		return false;
	}
	FGuid& SectionClothing = LODModel.UserSectionsData.FindOrAdd(LODModel.Sections[0].OriginalDataSectionIndex).ClothingData.AssetGuid;
	const FString KeyWithoutClothing = Mesh->BuildDerivedDataKey(Platform);
	Clothing->TestRenderDataGuid = FGuid(5, 6, 7, 8);
	TestEqual(TEXT("Clothing that no section has isn't in the key"), Mesh->BuildDerivedDataKey(Platform), KeyWithoutClothing);

	// Catches: a mesh that keeps the render data of its old clothing after the clothing is built again
	SectionClothing = Clothing->GetAssetGuid();
	const FString Key = Mesh->BuildDerivedDataKey(Platform);
	Clothing->TestRenderDataGuid = FGuid(5, 6, 7, 9);
	TestNotEqual(TEXT("Other render data of the clothing gives another key"), Mesh->BuildDerivedDataKey(Platform), Key);

	// Catches: a key that changes for all clothing that has no render data of its own, so that those meshes are built again
	Clothing->TestRenderDataGuid.Invalidate();
	const FString KeyWithoutRenderData = Mesh->BuildDerivedDataKey(Platform);
	TestNotEqual(TEXT("The key had the render data"), KeyWithoutRenderData, Key);
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetMeshClothingAssets({});
	TestEqual(TEXT("Clothing without render data adds nothing to the key"), KeyWithoutRenderData, Mesh->BuildDerivedDataKey(Platform));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
