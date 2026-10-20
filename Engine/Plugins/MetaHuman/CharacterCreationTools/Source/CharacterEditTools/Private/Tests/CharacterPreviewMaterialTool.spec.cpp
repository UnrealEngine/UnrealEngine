// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterPreviewMaterialOverrideCatalogTest,
	"CharacterCreationTools.PreviewMaterial.OverrideCatalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterPreviewMaterialOverrideCatalogTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UCharacterPreviewMaterialsConfig> Catalog(NewObject<UCharacterPreviewMaterialsConfig>());
	Catalog->ReferenceMeshes.Add(TEXT("Face"), TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(TEXT("/Game/Unloaded/Face.Face"))));
	Catalog->ReferenceMeshes.Add(TEXT("Body"), TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(TEXT("/Game/Unloaded/Body.Body"))));

	auto AddOverrides = [&Catalog](FName MeshName, std::initializer_list<FCharacterMaterialEditOverride> Entries)
	{
		UCharacterMaterialEditOverrideConfig* OverrideConfig = NewObject<UCharacterMaterialEditOverrideConfig>(Catalog.Get());
		OverrideConfig->Overrides = TArray<FCharacterMaterialEditOverride>(Entries);
		Catalog->MaterialOverrides.Add(MeshName, OverrideConfig);
	};

	FCharacterMaterialEditOverride Skin;
	Skin.MaterialSlot = TEXT("Skin");
	Skin.Label = FText::FromString(TEXT("Face Skin"));
	FCharacterMaterialEditOverride Eyes;
	Eyes.MaterialSlot = TEXT("Eyes");
	FCharacterMaterialEditOverride Brows;
	Brows.MaterialSlot = TEXT("Brows");
	Brows.bAllowOverride = false;
	FCharacterMaterialEditOverride DuplicateSkin = Skin;
	DuplicateSkin.Label = FText::FromString(TEXT("Ignored duplicate"));
	FCharacterMaterialEditOverride Unassigned;
	FCharacterMaterialEditOverride Cloth;
	Cloth.MaterialSlot = TEXT("Cloth");
	AddOverrides(TEXT("Face"), { Skin, Eyes, Brows, DuplicateSkin, Unassigned });
	AddOverrides(TEXT("Body"), { Cloth });
	AddOverrides(TEXT("Unknown"), { Skin });
	Catalog->MaterialOverrides.Add(TEXT("NullConfig"), nullptr);

	TStrongObjectPtr<UCharacterPreviewMaterialTool> Tool(NewObject<UCharacterPreviewMaterialTool>());
	UCharacterPreviewMaterialTool::FInitParams Init{ .ConfigSet = Catalog.Get() };
	Tool->Initialize(Init);

	const TArray<FCharacterMaterialOverrideSlotInfo> Slots = Tool->GetMaterialOverrideSlots();
	TestEqual(TEXT("Only allowed, named, known-mesh slots are offered once"), Slots.Num(), 3);

	// Meshes come from a TMap, so only the order within a mesh is defined.
	TArray<const FCharacterMaterialOverrideSlotInfo*> FaceSlots;
	TArray<const FCharacterMaterialOverrideSlotInfo*> BodySlots;
	for (const FCharacterMaterialOverrideSlotInfo& SlotInfo : Slots)
	{
		(SlotInfo.Slot.MeshName == TEXT("Face") ? FaceSlots : BodySlots).Add(&SlotInfo);
	}
	TestEqual(TEXT("Disallowed slots are skipped"), FaceSlots.Num(), 2);
	TestEqual(TEXT("Other meshes are included"), BodySlots.Num(), 1);
	if (FaceSlots.Num() == 2 && BodySlots.Num() == 1)
	{
		TestEqual(TEXT("Configured slot order is preserved"), FaceSlots[0]->Slot.MaterialSlotName, FName(TEXT("Skin")));
		TestEqual(TEXT("Authored label is followed by the slot name"), FaceSlots[0]->Label.ToString(), FString(TEXT("Face Skin (Skin)")));
		TestEqual(TEXT("Slot name is the label fallback"), FaceSlots[1]->Label.ToString(), FString(TEXT("Eyes")));
		TestEqual(TEXT("Other meshes keep their slots"), BodySlots[0]->Slot.MaterialSlotName, FName(TEXT("Cloth")));
	}
	TestFalse(TEXT("Catalog does not load reference meshes"), Catalog->ReferenceMeshes.FindRef(TEXT("Face")).IsLoaded());
	TestFalse(TEXT("Catalog does not load other reference meshes"), Catalog->ReferenceMeshes.FindRef(TEXT("Body")).IsLoaded());
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterPreviewMaterialOverrideApplicationTest,
	"CharacterCreationTools.PreviewMaterial.OverrideApplication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterPreviewMaterialOverrideApplicationTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UCharacterPreviewMaterialsConfig> Catalog(NewObject<UCharacterPreviewMaterialsConfig>());
	UCharacterPreviewMaterialConfig* Normal = NewObject<UCharacterPreviewMaterialConfig>(Catalog.Get());
	UCharacterPreviewMaterialConfig* Gray = NewObject<UCharacterPreviewMaterialConfig>(Catalog.Get());
	Catalog->Configs.Add(TEXT("Normal"), Normal);
	Catalog->Configs.Add(TEXT("Gray"), Gray);
	Catalog->DefaultAppearance = TEXT("Normal");
	Catalog->ReferenceMeshes.Add(TEXT("Face"), TSoftObjectPtr<USkeletalMesh>());

	FCharacterMaterialEditOverride Skin;
	Skin.MaterialSlot = TEXT("Skin");
	Skin.AllowedAppearances = { TEXT("Normal") };
	FCharacterMaterialEditOverride Eyes;
	Eyes.MaterialSlot = TEXT("Eyes");
	FCharacterMaterialEditOverride Brows;
	Brows.MaterialSlot = TEXT("Brows");
	Brows.bAllowOverride = false;
	UCharacterMaterialEditOverrideConfig* OverrideConfig = NewObject<UCharacterMaterialEditOverrideConfig>(Catalog.Get());
	OverrideConfig->Overrides = { Skin, Eyes, Brows };
	Catalog->MaterialOverrides.Add(TEXT("Face"), OverrideConfig);

	UMaterialInterface* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	TStrongObjectPtr<UMaterial> OverrideMaterial(NewObject<UMaterial>(GetTransientPackage()));
	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	for (const TCHAR* SlotName : { TEXT("Skin"), TEXT("Eyes"), TEXT("Brows") })
	{
		Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(SlotName)));
	}

	auto MakeOverride = [&OverrideMaterial](FName SlotName)
	{
		FCharacterMaterialOverride Override;
		Override.Slot.MeshName = TEXT("Face");
		Override.Slot.MaterialSlotName = SlotName;
		Override.Material = OverrideMaterial.Get();
		return Override;
	};
	auto GetSlotMaterial = [&Mesh](int32 SlotIndex)
	{
		return Mesh->GetMaterials()[SlotIndex].MaterialInterface.Get();
	};
	auto IsOverrideInstance = [&OverrideMaterial](const UMaterialInterface* Material)
	{
		const UMaterialInstanceDynamic* Instance = Cast<UMaterialInstanceDynamic>(Material);
		return Instance && Instance->Parent == OverrideMaterial.Get();
	};

	TStrongObjectPtr<UCharacterPreviewMaterialTool> Tool(NewObject<UCharacterPreviewMaterialTool>());
	UCharacterPreviewMaterialTool::FInitParams Init{ .ConfigSet = Catalog.Get() };
	Tool->Initialize(Init);
	Tool->SetTargetMeshes({{TEXT("Face"), Mesh.Get()}});

	FCharacterMaterialOverrideState State;
	State.Overrides = { MakeOverride(TEXT("Skin")), MakeOverride(TEXT("Eyes")), MakeOverride(TEXT("Brows")), MakeOverride(TEXT("Unlisted")) };
	Tool->PreviewMaterialOverrides(State);
	TestTrue(TEXT("Allowed override replaces the slot"), IsOverrideInstance(GetSlotMaterial(0)));
	TestTrue(TEXT("Unrestricted override replaces the slot"), IsOverrideInstance(GetSlotMaterial(1)));
	TestTrue(TEXT("Slots with overrides disallowed are untouched"), GetSlotMaterial(2) == DefaultMaterial);

	Tool->SetPreviewAppearance(TEXT("Gray"));
	TestTrue(TEXT("Appearance outside AllowedAppearances is not overridden"), GetSlotMaterial(0) == DefaultMaterial);
	TestTrue(TEXT("Overrides without a restriction apply in every appearance"), IsOverrideInstance(GetSlotMaterial(1)));
	Tool->ClearPreviewAppearance();
	TestTrue(TEXT("Leaving the appearance re-applies the override"), IsOverrideInstance(GetSlotMaterial(0)));

	State.Overrides[1].bEnabled = false;
	Tool->PreviewMaterialOverrides(State);
	TestTrue(TEXT("Disabling an override restores the slot"), GetSlotMaterial(1) == DefaultMaterial);
	TestTrue(TEXT("Other overrides stay applied"), IsOverrideInstance(GetSlotMaterial(0)));

	Tool->PreviewMaterialOverrides(FCharacterMaterialOverrideState());
	TestTrue(TEXT("Clearing overrides restores every slot"), GetSlotMaterial(0) == DefaultMaterial && GetSlotMaterial(1) == DefaultMaterial);

	Tool->PreviewMaterialOverrides(State);
	Tool->Shutdown();
	TestTrue(TEXT("Shutdown restores overridden slots"), GetSlotMaterial(0) == DefaultMaterial);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterPreviewMaterialOverrideRestrictionsTest,
	"CharacterCreationTools.PreviewMaterial.OverrideRestrictions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterPreviewMaterialOverrideRestrictionsTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UCharacterPreviewMaterialsConfig> Catalog(NewObject<UCharacterPreviewMaterialsConfig>());
	UCharacterPreviewMaterialConfig* Normal = NewObject<UCharacterPreviewMaterialConfig>(Catalog.Get());
	Catalog->Configs.Add(TEXT("Normal"), Normal);
	Catalog->DefaultAppearance = TEXT("Normal");
	Catalog->ReferenceMeshes.Add(TEXT("Face"), TSoftObjectPtr<USkeletalMesh>());

	FCharacterMaterialEditOverride Skin;
	Skin.MaterialSlot = TEXT("Skin");
	Skin.SkipInheritanceParameters = { TEXT("Gloss") };
	FCharacterMaterialEditOverride Eyes;
	Eyes.MaterialSlot = TEXT("Eyes");
	UCharacterMaterialEditOverrideConfig* OverrideConfig = NewObject<UCharacterMaterialEditOverrideConfig>(Catalog.Get());
	OverrideConfig->Overrides = { Skin, Eyes };
	Catalog->MaterialOverrides.Add(TEXT("Face"), OverrideConfig);

	UMaterialInterface* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Skin"))));
	Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Eyes"))));

	TStrongObjectPtr<UCharacterPreviewMaterialTool> Tool(NewObject<UCharacterPreviewMaterialTool>());
	UCharacterPreviewMaterialTool::FInitParams Init{ .ConfigSet = Catalog.Get() };
	Tool->Initialize(Init);
	Tool->SetTargetMeshes({{TEXT("Face"), Mesh.Get()}});

	FCharacterMaterialOverrideState State;
	for (const TCHAR* SlotName : { TEXT("Skin"), TEXT("Eyes") })
	{
		FCharacterMaterialOverride& Override = State.Overrides.AddDefaulted_GetRef();
		Override.Slot.MeshName = TEXT("Face");
		Override.Slot.MaterialSlotName = SlotName;
		Override.Material = DefaultMaterial;
	}
	State.Overrides[0].bInheritParameters = true;
	Tool->PreviewMaterialOverrides(State);

	const TArray<FCharacterMaterialSlotRestriction>& Restrictions = Tool->GetOverrideRestrictions();
	TestEqual(TEXT("Every applied override is restricted"), Restrictions.Num(), 2);
	if (Restrictions.Num() != 2)
	{
		Tool->Shutdown();
		return false;
	}
	TestTrue(TEXT("Inheriting overrides accept edits"), Restrictions[0].bAcceptsEdits);
	TestTrue(TEXT("Inheriting overrides carry the skipped parameters"), Restrictions[0].SkippedParameters.Contains(TEXT("Gloss")));
	TestFalse(TEXT("Non-inheriting overrides reject edits"), Restrictions[1].bAcceptsEdits);

	// Edit tools write through the context, which must honor the restrictions copied onto their targets.
	TArray<FCharacterMaterialEditTarget> Targets;
	for (const FCharacterMaterialSlotRestriction& Restriction : Restrictions)
	{
		FCharacterMaterialEditTarget& Target = Targets.AddDefaulted_GetRef();
		Target.Slot = Restriction.Slot;
		Target.Material = UMaterialInstanceDynamic::Create(DefaultMaterial, Tool.Get());
		Target.bAcceptsEdits = Restriction.bAcceptsEdits;
		Target.SkippedParameters = Restriction.SkippedParameters;
	}
	FCharacterMaterialEditApplyContext Context;
	Context.TargetMaterials = Targets;
	TestNotNull(TEXT("Inheriting slot resolves"), Context.ResolveSlotMaterial(Restrictions[0].Slot));
	TestNull(TEXT("Non-inheriting slot does not resolve"), Context.ResolveSlotMaterial(Restrictions[1].Slot));
	TestTrue(TEXT("Unlisted parameters are written"), Context.CanWriteParameter(Restrictions[0].Slot, TEXT("Roughness")));
	TestFalse(TEXT("Skipped parameters are not written"), Context.CanWriteParameter(Restrictions[0].Slot, TEXT("Gloss")));
	TestFalse(TEXT("Non-inheriting slots write nothing"), Context.CanWriteParameter(Restrictions[1].Slot, TEXT("Roughness")));

	Tool->PreviewMaterialOverrides(FCharacterMaterialOverrideState());
	TestEqual(TEXT("Clearing overrides clears restrictions"), Tool->GetOverrideRestrictions().Num(), 0);
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterPreviewMaterialOverrideInheritanceTest,
	"CharacterCreationTools.PreviewMaterial.OverrideInheritance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterPreviewMaterialOverrideInheritanceTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UCharacterPreviewMaterialsConfig> Catalog(NewObject<UCharacterPreviewMaterialsConfig>());
	UCharacterPreviewMaterialConfig* Normal = NewObject<UCharacterPreviewMaterialConfig>(Catalog.Get());
	Catalog->Configs.Add(TEXT("Normal"), Normal);
	Catalog->DefaultAppearance = TEXT("Normal");
	Catalog->ReferenceMeshes.Add(TEXT("Face"), TSoftObjectPtr<USkeletalMesh>());

	FCharacterMaterialEditOverride Skin;
	Skin.MaterialSlot = TEXT("Skin");
	Skin.SkipInheritanceParameters = { TEXT("Skipped") };
	FCharacterMaterialEditOverride Eyes;
	Eyes.MaterialSlot = TEXT("Eyes");
	UCharacterMaterialEditOverrideConfig* OverrideConfig = NewObject<UCharacterMaterialEditOverrideConfig>(Catalog.Get());
	OverrideConfig->Overrides = { Skin, Eyes };
	Catalog->MaterialOverrides.Add(TEXT("Face"), OverrideConfig);

	// One material both the slot and the overrides are built from, with parameters to carry over.
	TStrongObjectPtr<UMaterial> BaseMaterial(NewObject<UMaterial>(GetTransientPackage()));
	for (const TCHAR* ParameterName : { TEXT("Gloss"), TEXT("Skipped") })
	{
		UMaterialExpressionScalarParameter* Expression = NewObject<UMaterialExpressionScalarParameter>(BaseMaterial.Get());
		Expression->ParameterName = ParameterName;
		Expression->DefaultValue = 0.1f;
		BaseMaterial->GetExpressionCollection().AddExpression(Expression);
	}
	BaseMaterial->PostEditChange();

	UMaterialInstanceDynamic* SourceMaterial = UMaterialInstanceDynamic::Create(BaseMaterial.Get(), GetTransientPackage());
	SourceMaterial->SetScalarParameterValue(TEXT("Gloss"), 0.7f);
	SourceMaterial->SetScalarParameterValue(TEXT("Skipped"), 0.9f);
	TStrongObjectPtr<UMaterialInstanceDynamic> SourceHolder(SourceMaterial);

	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	Mesh->GetMaterials().Add(FSkeletalMaterial(SourceMaterial, FName(TEXT("Skin"))));
	Mesh->GetMaterials().Add(FSkeletalMaterial(SourceMaterial, FName(TEXT("Eyes"))));

	TStrongObjectPtr<UCharacterPreviewMaterialTool> Tool(NewObject<UCharacterPreviewMaterialTool>());
	UCharacterPreviewMaterialTool::FInitParams Init{ .ConfigSet = Catalog.Get() };
	Tool->Initialize(Init);
	Tool->SetTargetMeshes({{TEXT("Face"), Mesh.Get()}});

	FCharacterMaterialOverrideState State;
	for (const TCHAR* SlotName : { TEXT("Skin"), TEXT("Eyes") })
	{
		FCharacterMaterialOverride& Override = State.Overrides.AddDefaulted_GetRef();
		Override.Slot.MeshName = TEXT("Face");
		Override.Slot.MaterialSlotName = SlotName;
		Override.Material = BaseMaterial.Get();
	}
	State.Overrides[0].bInheritParameters = true;
	Tool->PreviewMaterialOverrides(State);

	auto GetScalar = [&Mesh](int32 SlotIndex, FName ParameterName)
	{
		float Value = 0.0f;
		Mesh->GetMaterials()[SlotIndex].MaterialInterface->GetScalarParameterValue(FHashedMaterialParameterInfo(ParameterName), Value);
		return Value;
	};
	TestEqual(TEXT("Inheriting override takes the slot material's value"), GetScalar(0, TEXT("Gloss")), 0.7f);
	TestEqual(TEXT("Skipped parameters keep the override material's value"), GetScalar(0, TEXT("Skipped")), 0.1f);
	TestEqual(TEXT("Non-inheriting override keeps the override material's value"), GetScalar(1, TEXT("Gloss")), 0.1f);

	Tool->Shutdown();
	return true;
}

#endif
