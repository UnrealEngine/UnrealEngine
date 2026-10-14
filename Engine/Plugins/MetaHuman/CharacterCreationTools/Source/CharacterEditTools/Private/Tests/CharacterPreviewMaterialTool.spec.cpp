// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/StrongObjectPtr.h"
#include "ScopedTransaction.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterPreviewMaterialToolTest,
	"CharacterCreationTools.PreviewMaterial.TemporaryAppearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterPreviewMaterialToolTest::RunTest(const FString& Parameters)
{
	FScopedTransaction TestTransaction(FText::FromString(TEXT("Preview material regression test")));
	TStrongObjectPtr<UCharacterPreviewMaterialsConfig> Catalog(NewObject<UCharacterPreviewMaterialsConfig>());
	UCharacterPreviewMaterialConfig* Normal = NewObject<UCharacterPreviewMaterialConfig>(Catalog.Get());
	UCharacterPreviewMaterialConfig* Gray = NewObject<UCharacterPreviewMaterialConfig>(Catalog.Get());
	TestTrue(TEXT("Appearances are selectable by default"), Normal->bUserSelectable);
	Normal->DisplayName = FText::FromString(TEXT("Normal"));
	Gray->DisplayName = FText::FromString(TEXT("Gray"));
	Gray->bUserSelectable = false;
	Catalog->Configs.Add(TEXT("Normal"), Normal);
	Catalog->Configs.Add(TEXT("Gray"), Gray);
	Catalog->DefaultAppearance = TEXT("Normal");
	Catalog->ReferenceMeshes.Add(TEXT("Face"), TSoftObjectPtr<USkeletalMesh>());
	for (UCharacterPreviewMaterialConfig* Appearance : {Normal, Gray})
	{
		UCharacterPreviewMaterialSet* Set = NewObject<UCharacterPreviewMaterialSet>(Appearance);
		Set->MeshName = TEXT("Face");
		Set->SlotMaterials.Add(TEXT("Skin"), UMaterial::GetDefaultMaterial(MD_Surface));
		Appearance->MaterialSets.Add(Set);
	}
	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	Mesh->GetMaterials().Add(FSkeletalMaterial(UMaterial::GetDefaultMaterial(MD_Surface), FName(TEXT("Skin"))));
	TStrongObjectPtr<UCharacterPreviewMaterialTool> Tool(NewObject<UCharacterPreviewMaterialTool>());
	UCharacterPreviewMaterialTool::FInitParams Init{ .ConfigSet = Catalog.Get() };
	Tool->Initialize(Init);
	Tool->SetTargetMeshes({{TEXT("Face"), Mesh.Get()}});
	int32 Commits = 0;
	int32 Changes = 0;
	Tool->OnCommitted.AddLambda([&Commits]() { ++Commits; });
	Tool->OnChanged.AddLambda([&Changes]() { ++Changes; });
	TestEqual(TEXT("Hidden appearance is excluded from picker"), Tool->GetAppearances().Num(), 1);
	TestTrue(TEXT("Hidden appearance remains available by key"), Tool->HasAppearance(TEXT("Gray")));
	TestTrue(TEXT("Temporary Gray applies"), Tool->SetPreviewAppearance(TEXT("Gray")));
	TestEqual(TEXT("Active label remains committed during preview"), Tool->GetActiveDisplayName().ToString(), FString(TEXT("Normal")));
	TestEqual(TEXT("Rendered appearance is Gray"), Tool->GetEffectiveAppearance(), FName(TEXT("Gray")));
	TestEqual(TEXT("Committed state stays Normal"), Tool->GetState().ActiveAppearanceName, FName(TEXT("Normal")));
	UMaterialInterface* GrayMID = Mesh->GetMaterials()[0].MaterialInterface;
	TestNotNull(TEXT("Gray is applied as a material instance"), Cast<UMaterialInstanceDynamic>(GrayMID));
	const int32 ChangesBeforeParameters = Changes;
	int32 MaterialApplications = 0;
	Tool->OnChanged.AddLambda([&MaterialApplications]() { ++MaterialApplications; });
	Tool->SetPreviewMaterialParameters(TEXT("Gray"), FLinearColor::Red, 0.5f);
	TestTrue(TEXT("Parameter edits reuse the live instance"), Mesh->GetMaterials()[0].MaterialInterface == GrayMID);
	TestEqual(TEXT("Parameter edits do not reapply materials"), MaterialApplications, 0);
	TestEqual(TEXT("Parameter edits do not broadcast appearance changes"), Changes, ChangesBeforeParameters);
	Tool->SetTargetMeshes({{TEXT("Face"), Mesh.Get()}});
	TestEqual(TEXT("Retarget retains temporary appearance"), Tool->GetEffectiveAppearance(), FName(TEXT("Gray")));
	TestFalse(TEXT("Missing appearance is rejected"), Tool->SetPreviewAppearance(TEXT("Missing")));
	TestEqual(TEXT("Failed apply preserves override"), Tool->GetPreviewAppearance(), FName(TEXT("Gray")));
	GrayMID = Mesh->GetMaterials()[0].MaterialInterface;
	Tool->ClearPreviewAppearance();
	TestEqual(TEXT("Clear restores committed appearance"), Tool->GetEffectiveAppearance(), FName(TEXT("Normal")));
	TestTrue(TEXT("Clear rebuilds the live material"), Mesh->GetMaterials()[0].MaterialInterface != GrayMID);
	TestEqual(TEXT("Temporary operations do not commit"), Commits, 0);
	TestTrue(TEXT("Temporary operations notify preview observers"), Changes > 0);
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->SetActiveAppearance(TEXT("Normal"));
	TestEqual(TEXT("Explicit selection clears override"), Tool->GetPreviewAppearance(), NAME_None);
	TestEqual(TEXT("Explicit selection commits once"), Commits, 1);
	Tool->SetPreviewAppearance(TEXT("Gray"));
	MaterialApplications = 0;
	const int32 ChangesBeforeShutdown = Changes;
	Tool->Shutdown();
	TestEqual(TEXT("Shutdown does not notify material consumers"), MaterialApplications, 0);
	TestEqual(TEXT("Shutdown does not notify appearance observers"), Changes, ChangesBeforeShutdown);
	TestEqual(TEXT("Shutdown restores appearance without committing"), Commits, 1);
	TestEqual(TEXT("Shutdown releases override"), Tool->GetPreviewAppearance(), NAME_None);
	// Gray covers a slot absent from the committed config; clear must restore that slot too.
	Mesh->GetMaterials().Add(FSkeletalMaterial(UMaterial::GetDefaultMaterial(MD_Surface), FName(TEXT("Extra"))));
	Gray->MaterialSets[0]->SlotMaterials.Add(TEXT("Extra"), UMaterial::GetDefaultMaterial(MD_Surface));
	Tool->Initialize(Init);
	MaterialApplications = 0;
	Tool->SetTargetMeshes({{TEXT("Face"), Mesh.Get()}});
	TestEqual(TEXT("Host binding survives shutdown and initialization"), MaterialApplications, 1);
	UMaterialInterface* ExtraMaterial = Mesh->GetMaterials()[1].MaterialInterface;
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->ClearPreviewAppearance();
	TestTrue(TEXT("Clear restores slots absent from committed config"), Mesh->GetMaterials()[1].MaterialInterface == ExtraMaterial);
	FCharacterPreviewMaterialState StaleState;
	StaleState.ActiveAppearanceName = TEXT("RemovedAppearance");
	Tool->SetState(StaleState);
	UMaterialInterface* OriginalMaterial = Mesh->GetMaterials()[0].MaterialInterface;
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->ClearPreviewAppearance();
	TestTrue(TEXT("Clear restores materials with a stale committed key"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);
	MaterialApplications = 0;
	Tool->SetPreviewAppearance(TEXT("Gray"));
	MaterialApplications = 0;
	Tool->SetActiveAppearance(TEXT("RemovedAppearance"));
	TestEqual(TEXT("Selecting a stale key notifies material restoration once"), MaterialApplications, 1);
	TestTrue(TEXT("Selecting a stale key restores the original material"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);
	Tool->SetPreviewAppearance(TEXT("Gray"));
	MaterialApplications = 0;
	Tool->SetTargetMeshes({});
	TestEqual(TEXT("Detaching notifies material restoration once"), MaterialApplications, 1);
	TestTrue(TEXT("Detaching restores the old target material"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);
	Tool->SetTargetMeshes({{TEXT("Face"), Mesh.Get()}});
	UCharacterPreviewMaterialSet* DuplicateSet = NewObject<UCharacterPreviewMaterialSet>(Gray);
	DuplicateSet->MeshName = TEXT("Face");
	DuplicateSet->SlotMaterials = Gray->MaterialSets[0]->SlotMaterials;
	Gray->MaterialSets.Add(DuplicateSet);
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->ClearPreviewAppearance();
	TestTrue(TEXT("Repeated slot writes restore the original material"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);
	TestTrue(TEXT("Repeated writes restore slots absent from committed config"), Mesh->GetMaterials()[1].MaterialInterface == ExtraMaterial);
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->Shutdown();
	TestTrue(TEXT("Shutdown restores repeated slot writes"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);
	Tool->OnChanged.Clear();
	Tool->OnCommitted.Clear();
	TestTransaction.Cancel();
	return true;
}

#endif
