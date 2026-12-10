// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ScopedTransaction.h"
#include "StructUtils/PropertyBag.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditDirectMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTattooBuilderMappings.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::CharacterEditTools::MaterialEditToolTests
{
	/** A config set with one "Face" reference mesh addressed by slot names. */
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> MakeConfigSet()
	{
		TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet(NewObject<UCharacterMaterialEditConfigSet>());
		ConfigSet->ReferenceMeshes.Add(TEXT("Face"), FCharacterMaterialReferenceMesh());
		return ConfigSet;
	}

	UCharacterMaterialAppearance* AddAppearance(TNotNull<UCharacterMaterialEditConfigSet*> InConfigSet, FName InName)
	{
		UCharacterMaterialAppearance* Appearance = NewObject<UCharacterMaterialAppearance>(InConfigSet);
		Appearance->DisplayName = FText::FromName(InName);
		InConfigSet->Appearances.Add(InName, Appearance);
		return Appearance;
	}

	UCharacterMaterialEditOverrideConfig* AddOverrides(TNotNull<UCharacterMaterialEditConfigSet*> InConfigSet, FName InMeshName,
		std::initializer_list<FCharacterMaterialEditOverride> InEntries)
	{
		UCharacterMaterialEditOverrideConfig* OverrideConfig = NewObject<UCharacterMaterialEditOverrideConfig>(InConfigSet);
		OverrideConfig->Overrides = TArray<FCharacterMaterialEditOverride>(InEntries);
		InConfigSet->MaterialOverrides.Add(InMeshName, OverrideConfig);
		return OverrideConfig;
	}

	FCharacterMaterialEditOverride MakeOverrideEntry(FName InSlotName)
	{
		FCharacterMaterialEditOverride Entry;
		Entry.MaterialSlot = InSlotName;
		return Entry;
	}

	TStrongObjectPtr<UCharacterMaterialEditTool> MakeTool(TNotNull<UCharacterMaterialEditConfigSet*> InConfigSet)
	{
		TStrongObjectPtr<UCharacterMaterialEditTool> Tool(NewObject<UCharacterMaterialEditTool>());
		UCharacterMaterialEditTool::FInitParams InitParams;
		InitParams.ConfigSet = InConfigSet;
		Tool->Initialize(InitParams);
		return Tool;
	}

	FCharacterMaterialMeshSlot MakeFaceSlot(FName InSlotName)
	{
		FCharacterMaterialMeshSlot Slot;
		Slot.MeshName = TEXT("Face");
		Slot.MaterialSlotName = InSlotName;
		return Slot;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolTemporaryAppearanceTest,
	"CharacterCreationTools.MaterialEdit.TemporaryAppearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolTemporaryAppearanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	if (GUndo)
	{
		AddWarning(TEXT("Skipped: a transaction is already active, and cancelling this test's transaction would cancel it too."));
		return true;
	}

	FScopedTransaction TestTransaction(FText::FromString(TEXT("Material edit tool regression test")));
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet = MakeConfigSet();
	UCharacterMaterialAppearance* Normal = AddAppearance(ConfigSet.Get(), TEXT("Normal"));
	UCharacterMaterialAppearance* Gray = AddAppearance(ConfigSet.Get(), TEXT("Gray"));
	Gray->bUserSelectable = false;
	ConfigSet->DefaultAppearance = TEXT("Normal");
	for (UCharacterMaterialAppearance* Appearance : { Normal, Gray })
	{
		UCharacterMaterialAppearanceSet* Set = NewObject<UCharacterMaterialAppearanceSet>(Appearance);
		Set->MeshName = TEXT("Face");
		Set->SlotMaterials.Add(TEXT("Skin"), UMaterial::GetDefaultMaterial(MD_Surface));
		Appearance->MaterialSets.Add(Set);
	}

	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	Mesh->GetMaterials().Add(FSkeletalMaterial(UMaterial::GetDefaultMaterial(MD_Surface), FName(TEXT("Skin"))));
	TStrongObjectPtr<UCharacterMaterialEditTool> Tool = MakeTool(ConfigSet.Get());
	// Selecting an appearance is a script operation, which needs the tool attached to an asset.
	const TSharedRef<FCharacterEditAssetLock> AssetLock = MakeShared<FCharacterEditAssetLock>(ConfigSet.Get());
	Tool->SetAssetLock(AssetLock);
	Tool->SetTargetMeshes({ { TEXT("Face"), Mesh.Get() } });

	int32 Commits = 0;
	int32 Changes = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView)
		{
			++Commits;
		});
	Tool->OnChanged.AddLambda([&Changes](FConstStructView)
		{
			++Changes;
		});

	TestEqual(TEXT("Hidden appearance is excluded from picker"), Tool->GetAppearances().Num(), 1);
	TestEqual(TEXT("Hidden appearance is listed on request"), Tool->GetAppearances(true).Num(), 2);
	TestTrue(TEXT("Hidden appearance remains available by key"), Tool->HasAppearance(TEXT("Gray")));
	TestTrue(TEXT("Temporary Gray applies"), Tool->SetPreviewAppearance(TEXT("Gray")));
	TestEqual(TEXT("Active label remains committed during preview"), Tool->GetActiveDisplayName().ToString(), FString(TEXT("Normal")));
	TestEqual(TEXT("Rendered appearance is Gray"), Tool->GetEffectiveAppearance(), FName(TEXT("Gray")));
	TestEqual(TEXT("Committed state stays Normal"), Tool->GetAppearanceState().ActiveAppearanceName, FName(TEXT("Normal")));
	UMaterialInterface* GrayMID = Mesh->GetMaterials()[0].MaterialInterface;
	TestNotNull(TEXT("Gray is applied as a material instance"), Cast<UMaterialInstanceDynamic>(GrayMID));

	const int32 ChangesBeforeParameters = Changes;
	int32 MaterialApplications = 0;
	Tool->OnMaterialsApplied.AddLambda([&MaterialApplications]()
		{
			++MaterialApplications;
		});
	Tool->SetPreviewMaterialParameters(TEXT("Gray"), FLinearColor::Red, 0.5f);
	TestTrue(TEXT("Parameter edits reuse the live instance"), Mesh->GetMaterials()[0].MaterialInterface == GrayMID);
	TestEqual(TEXT("Parameter edits do not reapply materials"), MaterialApplications, 0);
	TestEqual(TEXT("Parameter edits do not broadcast appearance changes"), Changes, ChangesBeforeParameters);

	Tool->SetTargetMeshes({ { TEXT("Face"), Mesh.Get() } });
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
	TestEqual(TEXT("Reselecting the committed appearance clears override"), Tool->GetPreviewAppearance(), NAME_None);
	TestEqual(TEXT("Reselecting the committed appearance commits, so the asset follows the tool"), Commits, 1);

	Tool->SetActiveAppearance(TEXT("Gray"));
	TestEqual(TEXT("Explicit selection commits once"), Commits, 2);

	Tool->SetActiveAppearance(TEXT("Missing"));
	TestEqual(TEXT("Selecting an unknown appearance does not commit"), Commits, 2);
	TestEqual(TEXT("Selecting an unknown appearance keeps the active one"), Tool->GetActiveAppearance(), FName(TEXT("Gray")));

	Tool->SetPreviewAppearance(TEXT("Normal"));
	Tool->SetActiveAppearance(TEXT("Normal"));
	TestEqual(TEXT("Selecting another appearance during a preview clears the preview"), Tool->GetPreviewAppearance(), NAME_None);
	TestEqual(TEXT("Selecting another appearance during a preview commits once"), Commits, 3);
	TestEqual(TEXT("Selecting another appearance during a preview renders it"), Tool->GetEffectiveAppearance(), FName(TEXT("Normal")));
	Tool->SetActiveAppearance(TEXT("Gray"));

	Tool->SetPreviewAppearance(TEXT("Gray"));
	MaterialApplications = 0;
	const int32 ChangesBeforeShutdown = Changes;
	Tool->Shutdown();
	TestEqual(TEXT("Shutdown does not notify material consumers"), MaterialApplications, 0);
	TestEqual(TEXT("Shutdown does not notify appearance observers"), Changes, ChangesBeforeShutdown);
	TestEqual(TEXT("Shutdown restores appearance without committing"), Commits, 4);
	TestEqual(TEXT("Shutdown releases override"), Tool->GetPreviewAppearance(), NAME_None);

	// Gray covers a slot absent from the committed appearance; clearing must restore that slot too.
	Mesh->GetMaterials().Add(FSkeletalMaterial(UMaterial::GetDefaultMaterial(MD_Surface), FName(TEXT("Extra"))));
	Gray->MaterialSets[0]->SlotMaterials.Add(TEXT("Extra"), UMaterial::GetDefaultMaterial(MD_Surface));
	UCharacterMaterialEditTool::FInitParams InitParams;
	InitParams.ConfigSet = ConfigSet.Get();
	Tool->Initialize(InitParams);
	MaterialApplications = 0;
	Tool->SetTargetMeshes({ { TEXT("Face"), Mesh.Get() } });
	TestEqual(TEXT("Host binding survives shutdown and initialization"), MaterialApplications, 1);
	UMaterialInterface* ExtraMaterial = Mesh->GetMaterials()[1].MaterialInterface;
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->ClearPreviewAppearance();
	TestTrue(TEXT("Clear restores slots absent from committed appearance"), Mesh->GetMaterials()[1].MaterialInterface == ExtraMaterial);

	FCharacterPreviewMaterialState StaleState;
	StaleState.ActiveAppearanceName = TEXT("RemovedAppearance");
	Tool->SetAppearanceState(StaleState);
	UMaterialInterface* OriginalMaterial = Mesh->GetMaterials()[0].MaterialInterface;
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->ClearPreviewAppearance();
	TestTrue(TEXT("Clear restores materials with a stale committed key"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);

	Tool->SetPreviewAppearance(TEXT("Gray"));
	MaterialApplications = 0;
	Tool->SetActiveAppearance(TEXT("RemovedAppearance"));
	TestEqual(TEXT("Selecting a key the config no longer defines applies nothing"), MaterialApplications, 0);
	TestEqual(TEXT("Selecting a key the config no longer defines keeps the preview"), Tool->GetPreviewAppearance(), FName(TEXT("Gray")));

	Tool->SetPreviewAppearance(TEXT("Gray"));
	MaterialApplications = 0;
	Tool->SetTargetMeshes({});
	TestEqual(TEXT("Detaching notifies material restoration once"), MaterialApplications, 1);
	TestTrue(TEXT("Detaching restores the old target material"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);

	Tool->SetTargetMeshes({ { TEXT("Face"), Mesh.Get() } });
	UCharacterMaterialAppearanceSet* DuplicateSet = NewObject<UCharacterMaterialAppearanceSet>(Gray);
	DuplicateSet->MeshName = TEXT("Face");
	DuplicateSet->SlotMaterials = Gray->MaterialSets[0]->SlotMaterials;
	Gray->MaterialSets.Add(DuplicateSet);
	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->ClearPreviewAppearance();
	TestTrue(TEXT("Repeated slot writes restore the original material"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);
	TestTrue(TEXT("Repeated writes restore slots absent from committed appearance"), Mesh->GetMaterials()[1].MaterialInterface == ExtraMaterial);

	Tool->SetPreviewAppearance(TEXT("Gray"));
	Tool->Shutdown();
	TestTrue(TEXT("Shutdown restores repeated slot writes"), Mesh->GetMaterials()[0].MaterialInterface == OriginalMaterial);

	Tool->OnChanged.Clear();
	Tool->OnCommitted.Clear();
	Tool->OnMaterialsApplied.Clear();
	Tool->SetAssetLock(nullptr);
	TestTransaction.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolSlotResolutionTest,
	"CharacterCreationTools.MaterialEdit.SlotResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolSlotResolutionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	// The appearance addresses logical slot "Skin", which lives at index 1 under a different actual name.
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet(NewObject<UCharacterMaterialEditConfigSet>());
	FCharacterMaterialReferenceMesh ReferenceMesh;
	ReferenceMesh.SlotReferenceMode = ECharacterMaterialSlotReferenceMode::SlotIndices;
	ReferenceMesh.SlotMaterials.Add(TEXT("Skin"), TSoftObjectPtr<UMaterialInterface>());
	ReferenceMesh.SlotIndices.Add(TEXT("Skin"), 1);
	ConfigSet->ReferenceMeshes.Add(TEXT("Item"), ReferenceMesh);

	UCharacterMaterialAppearance* Normal = AddAppearance(ConfigSet.Get(), TEXT("Normal"));
	ConfigSet->DefaultAppearance = TEXT("Normal");
	UCharacterMaterialAppearanceSet* Set = NewObject<UCharacterMaterialAppearanceSet>(Normal);
	Set->MeshName = TEXT("Item");
	Set->SlotMaterials.Add(TEXT("Skin"), UMaterial::GetDefaultMaterial(MD_Surface));
	Normal->MaterialSets.Add(Set);

	UMaterialInterface* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Cloth"))));
	Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("M_Item_Skin"))));

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool = MakeTool(ConfigSet.Get());
	Tool->SetTargetMeshes({ { TEXT("Item"), Mesh.Get() } });
	TestTrue(TEXT("Unmapped slot is untouched"), Mesh->GetMaterials()[0].MaterialInterface == DefaultMaterial);
	TestNotNull(TEXT("Logical slot resolves through its index"), Cast<UMaterialInstanceDynamic>(Mesh->GetMaterials()[1].MaterialInterface));
	Tool->Shutdown();

	// In SlotNames mode, a duplicate slot name skips only the later slot; the rest of the mesh stays editable.
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> NamedConfigSet = MakeConfigSet();
	UCharacterMaterialAppearance* NamedNormal = AddAppearance(NamedConfigSet.Get(), TEXT("Normal"));
	NamedConfigSet->DefaultAppearance = TEXT("Normal");
	UCharacterMaterialAppearanceSet* NamedSet = NewObject<UCharacterMaterialAppearanceSet>(NamedNormal);
	NamedSet->MeshName = TEXT("Face");
	NamedSet->SlotMaterials.Add(TEXT("Skin"), DefaultMaterial);
	NamedSet->SlotMaterials.Add(TEXT("Eyes"), DefaultMaterial);
	NamedNormal->MaterialSets.Add(NamedSet);

	TStrongObjectPtr<USkeletalMesh> NamedMesh(NewObject<USkeletalMesh>());
	NamedMesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Skin"))));
	NamedMesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Skin"))));
	NamedMesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Eyes"))));

	TStrongObjectPtr<UCharacterMaterialEditTool> NamedTool = MakeTool(NamedConfigSet.Get());
	AddExpectedMessage(TEXT("multiple material slots share the name 'Skin'"), EAutomationExpectedMessageFlags::Contains, 1);
	NamedTool->SetTargetMeshes({ { TEXT("Face"), NamedMesh.Get() } });
	TestTrue(TEXT("A duplicate slot name does not reject the mesh"), NamedTool->AreAllTargetMeshesAttached());
	TestNotNull(TEXT("The first duplicate slot is edited"), Cast<UMaterialInstanceDynamic>(NamedMesh->GetMaterials()[0].MaterialInterface));
	TestTrue(TEXT("The later duplicate slot is untouched"), NamedMesh->GetMaterials()[1].MaterialInterface == DefaultMaterial);
	TestNotNull(TEXT("Other slots are still edited"), Cast<UMaterialInstanceDynamic>(NamedMesh->GetMaterials()[2].MaterialInterface));
	NamedTool->Shutdown();

	// Edits land on the first slot of a name, so the authoring material for that name is the first slot's.
	TStrongObjectPtr<UMaterial> FirstMaterial(NewObject<UMaterial>(GetTransientPackage()));
	TStrongObjectPtr<UMaterial> SecondMaterial(NewObject<UMaterial>(GetTransientPackage()));
	TStrongObjectPtr<USkeletalMesh> SeededMesh(NewObject<USkeletalMesh>());
	SeededMesh->GetMaterials().Add(FSkeletalMaterial(FirstMaterial.Get(), FName(TEXT("Skin"))));
	SeededMesh->GetMaterials().Add(FSkeletalMaterial(SecondMaterial.Get(), FName(TEXT("Skin"))));

	FCharacterMaterialReferenceMesh SeededReferenceMesh;
	SeededReferenceMesh.Mesh = SeededMesh.Get();
	SeededReferenceMesh.SyncSlotMaterialsFromMesh();

	TestEqual(TEXT("A repeated slot name seeds one entry"), SeededReferenceMesh.SlotMaterials.Num(), 1);
	const TSoftObjectPtr<UMaterialInterface>* SeededMaterial = SeededReferenceMesh.SlotMaterials.Find(TEXT("Skin"));
	TestTrue(TEXT("The first slot's material seeds the name"), SeededMaterial && SeededMaterial->Get() == FirstMaterial.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolOverrideCatalogTest,
	"CharacterCreationTools.MaterialEdit.OverrideCatalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolOverrideCatalogTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet(NewObject<UCharacterMaterialEditConfigSet>());
	FCharacterMaterialReferenceMesh FaceReference;
	FaceReference.Mesh = TSoftObjectPtr<USkinnedAsset>(FSoftObjectPath(TEXT("/Game/Unloaded/Face.Face")));
	FCharacterMaterialReferenceMesh BodyReference;
	BodyReference.Mesh = TSoftObjectPtr<USkinnedAsset>(FSoftObjectPath(TEXT("/Game/Unloaded/Body.Body")));
	ConfigSet->ReferenceMeshes.Add(TEXT("Face"), FaceReference);
	ConfigSet->ReferenceMeshes.Add(TEXT("Body"), BodyReference);

	FCharacterMaterialEditOverride Skin = MakeOverrideEntry(TEXT("Skin"));
	Skin.Label = FText::FromString(TEXT("Face Skin"));
	FCharacterMaterialEditOverride Brows = MakeOverrideEntry(TEXT("Brows"));
	Brows.bAllowOverride = false;
	FCharacterMaterialEditOverride DuplicateSkin = Skin;
	DuplicateSkin.Label = FText::FromString(TEXT("Ignored duplicate"));
	AddOverrides(ConfigSet.Get(), TEXT("Face"), { Skin, MakeOverrideEntry(TEXT("Eyes")), Brows, DuplicateSkin, FCharacterMaterialEditOverride() });
	AddOverrides(ConfigSet.Get(), TEXT("Body"), { MakeOverrideEntry(TEXT("Cloth")) });
	AddOverrides(ConfigSet.Get(), TEXT("Unknown"), { Skin });
	ConfigSet->MaterialOverrides.Add(TEXT("NullConfig"), nullptr);

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool = MakeTool(ConfigSet.Get());
	const TArray<FCharacterMaterialOverrideSlotInfo> Slots = Tool->GetMaterialOverrideSlots();
	TestEqual(TEXT("Only allowed, named, known-mesh slots are offered once"), Slots.Num(), 3);

	// Meshes come from a TMap, so only the order within a mesh is defined.
	TArray<const FCharacterMaterialOverrideSlotInfo*> FaceSlots;
	TArray<const FCharacterMaterialOverrideSlotInfo*> BodySlots;
	for (const FCharacterMaterialOverrideSlotInfo& SlotInfo : Slots)
	{
		if (SlotInfo.Slot.MeshName == TEXT("Face"))
		{
			FaceSlots.Add(&SlotInfo);
		}
		else
		{
			BodySlots.Add(&SlotInfo);
		}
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

	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolOverrideApplicationTest,
	"CharacterCreationTools.MaterialEdit.OverrideApplication",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolOverrideApplicationTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet = MakeConfigSet();
	AddAppearance(ConfigSet.Get(), TEXT("Normal"));
	AddAppearance(ConfigSet.Get(), TEXT("Gray"));
	ConfigSet->DefaultAppearance = TEXT("Normal");

	FCharacterMaterialEditOverride Skin = MakeOverrideEntry(TEXT("Skin"));
	Skin.AllowedAppearances = { TEXT("Normal") };
	FCharacterMaterialEditOverride Brows = MakeOverrideEntry(TEXT("Brows"));
	Brows.bAllowOverride = false;
	AddOverrides(ConfigSet.Get(), TEXT("Face"), { Skin, MakeOverrideEntry(TEXT("Eyes")), Brows });

	UMaterialInterface* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	TStrongObjectPtr<UMaterial> OverrideMaterial(NewObject<UMaterial>(GetTransientPackage()));
	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	for (const TCHAR* SlotName : { TEXT("Skin"), TEXT("Eyes"), TEXT("Brows") })
	{
		Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(SlotName)));
	}

	auto MakeOverride = [&OverrideMaterial](FName InSlotName)
	{
		FCharacterMaterialOverride Override;
		Override.Slot = MakeFaceSlot(InSlotName);
		Override.Material = OverrideMaterial.Get();
		return Override;
	};
	auto GetSlotMaterial = [&Mesh](int32 InSlotIndex)
	{
		return Mesh->GetMaterials()[InSlotIndex].MaterialInterface.Get();
	};
	auto IsOverrideInstance = [&OverrideMaterial](const UMaterialInterface* InMaterial)
	{
		const UMaterialInstanceDynamic* Instance = Cast<UMaterialInstanceDynamic>(InMaterial);
		return Instance && Instance->Parent == OverrideMaterial.Get();
	};

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool = MakeTool(ConfigSet.Get());
	Tool->SetTargetMeshes({ { TEXT("Face"), Mesh.Get() } });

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

	// Script helpers edit the working state one slot at a time.
	TestTrue(TEXT("Script override of an allowed slot applies"), Tool->SetMaterialOverride(MakeFaceSlot(TEXT("Eyes")), OverrideMaterial.Get()));
	TestTrue(TEXT("Script override replaces the slot"), IsOverrideInstance(GetSlotMaterial(1)));
	TestFalse(TEXT("Script override of a disallowed slot is rejected"), Tool->SetMaterialOverride(MakeFaceSlot(TEXT("Brows")), OverrideMaterial.Get()));
	TestTrue(TEXT("Script removal of an override succeeds"), Tool->RemoveMaterialOverride(MakeFaceSlot(TEXT("Eyes"))));
	TestTrue(TEXT("Script removal restores the slot"), GetSlotMaterial(1) == DefaultMaterial);
	TestFalse(TEXT("Removing a missing override reports it"), Tool->RemoveMaterialOverride(MakeFaceSlot(TEXT("Eyes"))));

	Tool->PreviewMaterialOverrides(State);
	Tool->Shutdown();
	TestTrue(TEXT("Shutdown restores overridden slots"), GetSlotMaterial(0) == DefaultMaterial);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolOverrideParametersTest,
	"CharacterCreationTools.MaterialEdit.OverrideParameters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolOverrideParametersTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet = MakeConfigSet();
	AddAppearance(ConfigSet.Get(), TEXT("Normal"));
	ConfigSet->DefaultAppearance = TEXT("Normal");

	FCharacterMaterialEditOverride Skin = MakeOverrideEntry(TEXT("Skin"));
	Skin.SkipInheritanceParameters = { TEXT("Skipped") };
	AddOverrides(ConfigSet.Get(), TEXT("Face"), { Skin, MakeOverrideEntry(TEXT("Eyes")) });

	// A config whose values are written to both slots: ShineValue to Shine, SkippedValue to Skipped. Gloss is left to inheritance.
	UCharacterMaterialEditConfig* EditConfig = NewObject<UCharacterMaterialEditConfig>(ConfigSet.Get());
	EditConfig->CustomPropertiesStruct.AddProperty("ShineValue", EPropertyBagPropertyType::Float);
	EditConfig->CustomPropertiesStruct.AddProperty("SkippedValue", EPropertyBagPropertyType::Float);
	UCharacterMaterialEditDirectMappings* Direct = NewObject<UCharacterMaterialEditDirectMappings>(EditConfig);
	auto AddDirectMapping = [Direct](FName InPropertyName, FName InMaterialParameter)
	{
		FCharacterMaterialEditDirectMapping Mapping;
		Mapping.TargetMaterialSlots = { MakeFaceSlot("Skin"), MakeFaceSlot("Eyes") };
		Mapping.PropertyName = InPropertyName;
		Mapping.MaterialParameter = InMaterialParameter;
		Direct->DirectMappings.Add(Mapping);
	};
	AddDirectMapping("ShineValue", "Shine");
	AddDirectMapping("SkippedValue", "Skipped");
	EditConfig->Mappings.Add(Direct);
	ConfigSet->Configs.Add("Shine", EditConfig);
	FInstancedStruct InitialEditState;
	InitialEditState.InitializeAs(EditConfig->CustomPropertiesStruct.GetPropertyBagStruct(), EditConfig->CustomPropertiesStruct.GetValue().GetMemory());

	// One material both the slot and the overrides are built from, with parameters to carry over.
	TStrongObjectPtr<UMaterial> BaseMaterial(NewObject<UMaterial>(GetTransientPackage()));
	for (const FName ParameterName : { FName("Gloss"), FName("Shine"), FName("Skipped") })
	{
		UMaterialExpressionScalarParameter* Expression = NewObject<UMaterialExpressionScalarParameter>(BaseMaterial.Get());
		Expression->ParameterName = ParameterName;
		Expression->DefaultValue = 0.1f;
		BaseMaterial->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
	}
	BaseMaterial->PostEditChange();

	TStrongObjectPtr<UMaterialInstanceDynamic> SourceMaterial(UMaterialInstanceDynamic::Create(BaseMaterial.Get(), GetTransientPackage()));
	SourceMaterial->SetScalarParameterValue(TEXT("Gloss"), 0.7f);
	SourceMaterial->SetScalarParameterValue(TEXT("Skipped"), 0.9f);

	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	Mesh->GetMaterials().Add(FSkeletalMaterial(SourceMaterial.Get(), FName(TEXT("Skin"))));
	Mesh->GetMaterials().Add(FSkeletalMaterial(SourceMaterial.Get(), FName(TEXT("Eyes"))));

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool(NewObject<UCharacterMaterialEditTool>());
	UCharacterMaterialEditTool::FInitParams InitParams;
	InitParams.ConfigSet = ConfigSet.Get();
	InitParams.InitialParameterStates.Add("Shine", InitialEditState);
	Tool->Initialize(InitParams);
	Tool->SetTargetMeshes({ { TEXT("Face"), Mesh.Get() } });

	// Skin inherits the slot material's parameters except Skipped; Eyes keeps its override material's own.
	FCharacterMaterialOverrideState State;
	for (const TCHAR* SlotName : { TEXT("Skin"), TEXT("Eyes") })
	{
		FCharacterMaterialOverride& Override = State.Overrides.AddDefaulted_GetRef();
		Override.Slot = MakeFaceSlot(SlotName);
		Override.Material = BaseMaterial.Get();
	}
	State.Overrides[0].bInheritParameters = true;
	Tool->PreviewMaterialOverrides(State);

	auto GetScalar = [&Mesh](int32 InSlotIndex, FName InParameterName)
	{
		float Value = 0.0f;
		Mesh->GetMaterials()[InSlotIndex].MaterialInterface->GetScalarParameterValue(FHashedMaterialParameterInfo(InParameterName), Value);
		return Value;
	};
	TestEqual(TEXT("Inheriting override takes the slot material's value"), GetScalar(0, TEXT("Gloss")), 0.7f);
	TestEqual(TEXT("Skipped parameters keep the override material's value"), GetScalar(0, TEXT("Skipped")), 0.1f);
	TestEqual(TEXT("Non-inheriting override keeps the override material's value"), GetScalar(1, TEXT("Gloss")), 0.1f);

	const TArray<FCharacterMaterialSlotRestriction> Restrictions = Tool->GetOverrideRestrictions();
	const bool bHasRestrictions = TestEqual(TEXT("Every applied override is restricted"), Restrictions.Num(), 2);
	if (bHasRestrictions)
	{
		TestTrue(TEXT("Inheriting overrides accept edits"), Restrictions[0].bAcceptsEdits);
		TestTrue(TEXT("Inheriting overrides carry the skipped parameters"), Restrictions[0].SkippedParameters.Contains("Skipped"));
		TestFalse(TEXT("Non-inheriting overrides reject edits"), Restrictions[1].bAcceptsEdits);
	}

	auto PreviewValues = [&Tool](float InShine, float InSkipped)
	{
		FInstancedStruct Edit = Tool->GetState("Shine");
		const UScriptStruct* EditStruct = Edit.GetScriptStruct();
		CastFieldChecked<FFloatProperty>(EditStruct->FindPropertyByName("ShineValue"))->SetPropertyValue_InContainer(Edit.GetMutableMemory(), InShine);
		CastFieldChecked<FFloatProperty>(EditStruct->FindPropertyByName("SkippedValue"))->SetPropertyValue_InContainer(Edit.GetMutableMemory(), InSkipped);
		Tool->PreviewState("Shine", Edit);
	};
	const bool bHasEditState = TestTrue(TEXT("The tool holds a state for the edited config"), Tool->GetState("Shine").IsValid());
	if (!bHasEditState)
	{
		Tool->Shutdown();
		return true;
	}
	PreviewValues(0.3f, 0.4f);
	TestEqual(TEXT("An edit reaches an inheriting override"), GetScalar(0, "Shine"), 0.3f);
	TestEqual(TEXT("An edit does not reach a skipped parameter of an inheriting override"), GetScalar(0, "Skipped"), 0.1f);
	TestEqual(TEXT("An edit does not reach a non-inheriting override"), GetScalar(1, "Shine"), 0.1f);
	TestEqual(TEXT("An edit does not reach any parameter of a non-inheriting override"), GetScalar(1, "Skipped"), 0.1f);

	Tool->PreviewMaterialOverrides(FCharacterMaterialOverrideState());
	PreviewValues(0.5f, 0.6f);
	TestEqual(TEXT("Clearing overrides lifts the skipped parameters"), GetScalar(0, "Skipped"), 0.6f);
	TestEqual(TEXT("Clearing overrides lets edits reach the slot that had a non-inheriting override"), GetScalar(1, "Shine"), 0.5f);

	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolScriptValuesTest,
	"CharacterCreationTools.MaterialEdit.ScriptValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolScriptValuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	if (GUndo)
	{
		AddWarning(TEXT("Skipped: a transaction is already active, and canceling this test's transaction would cancel it too."));
		return true;
	}

	FScopedTransaction TestTransaction(FText::FromString(TEXT("Material edit tool script values test")));
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet = MakeConfigSet();
	UCharacterMaterialEditConfig* SkinConfig = NewObject<UCharacterMaterialEditConfig>(ConfigSet.Get());
	const FPropertyBagPropertyDesc GlossDesc(TEXT("Gloss"), EPropertyBagPropertyType::Float);
	const FPropertyBagPropertyDesc LabelDesc(TEXT("Label"), EPropertyBagPropertyType::String);
	FPropertyBagPropertyDesc ShineDesc(TEXT("Shine"), EPropertyBagPropertyType::Float);
	ShineDesc.SetMetaData(TEXT("ClampMin"), TEXT("0"));
	ShineDesc.SetMetaData(TEXT("ClampMax"), TEXT("0.1"));
	FPropertyBagPropertyDesc CountDesc(TEXT("Count"), EPropertyBagPropertyType::UInt64);
	CountDesc.SetMetaData(TEXT("ClampMax"), TEXT("100"));
	const FPropertyBagPropertyDesc TintDesc(TEXT("Tint"), EPropertyBagPropertyType::Struct, TBaseStructure<FLinearColor>::Get());
	SkinConfig->CustomPropertiesStruct.AddProperties({ GlossDesc, LabelDesc, ShineDesc, CountDesc, TintDesc });
	ConfigSet->Configs.Add(TEXT("Skin"), SkinConfig);

	FInstancedStruct InitialState;
	InitialState.InitializeAs(SkinConfig->CustomPropertiesStruct.GetPropertyBagStruct(), SkinConfig->CustomPropertiesStruct.GetValue().GetMemory());

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool(NewObject<UCharacterMaterialEditTool>());
	UCharacterMaterialEditTool::FInitParams InitParams;
	InitParams.ConfigSet = ConfigSet.Get();
	InitParams.InitialParameterStates.Add(TEXT("Skin"), InitialState);
	Tool->Initialize(InitParams);

	int32 Commits = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView)
		{
			++Commits;
		});

	TestEqual(TEXT("Edited configs are listed"), Tool->GetParameterConfigNames(), TArray<FName>({ TEXT("Skin") }));
	TestTrue(TEXT("Edited config resolves"), Tool->GetConfig(TEXT("Skin")) == SkinConfig);
	// Script calls need the tool attached to an asset, as the editor attaches it to the edited character.
	TestFalse(TEXT("A detached tool refuses script calls"), Tool->GetValues(TEXT("Skin")).IsValid());
	const TSharedRef<FCharacterEditAssetLock> AssetLock = MakeShared<FCharacterEditAssetLock>(ConfigSet.Get());
	Tool->SetAssetLock(AssetLock);

	FInstancedPropertyBag Values = Tool->GetValues(TEXT("Skin"));
	TestEqual(TEXT("Values hold every field"), Values.GetNumPropertiesInBag(), 5);
	Values.SetValueFloat(TEXT("Gloss"), 0.25f);
	Tool->SetValues(TEXT("Skin"), Values);
	TestEqual(TEXT("A typed value commits once"), Commits, 1);
	TestTrue(TEXT("Committed values are typed"), FMath::IsNearlyEqual(Tool->GetValues(TEXT("Skin")).GetValueFloat(TEXT("Gloss")).GetValue(), 0.25f));

	FInstancedPropertyBag MistypedValues;
	MistypedValues.AddProperty(TEXT("Gloss"), EPropertyBagPropertyType::String);
	TestFalse(TEXT("A value of another type is rejected"), Tool->SetValues(TEXT("Skin"), MistypedValues).IsValid());
	TestEqual(TEXT("A rejected value commits nothing"), Commits, 1);

	Values = Tool->GetValues(TEXT("Skin"));
	Values.SetValueString(TEXT("Label"), TEXT("Freckles"));
	const FInstancedPropertyBag Stored = Tool->SetValues(TEXT("Skin"), Values);
	TestEqual(TEXT("Typed values commit once"), Commits, 2);
	TestEqual(TEXT("Stored values are returned"), Stored.GetValueString(TEXT("Label")).GetValue(), FString(TEXT("Freckles")));
	TestTrue(TEXT("Default values come from the config"), Tool->GetDefaultValues(TEXT("Skin")).GetValueString(TEXT("Label")).GetValue().IsEmpty());

	TestFalse(TEXT("Unknown configs are rejected"), Tool->SetValues(TEXT("Eyes"), Values).IsValid());

	// 0.1 has no exact float, and the nearest float is above the double the clamp text parses to.
	Values = Tool->GetValues(TEXT("Skin"));
	Values.SetValueFloat(TEXT("Shine"), 0.1f);
	const FInstancedPropertyBag StoredAtBound = Tool->SetValues(TEXT("Skin"), Values);
	TestEqual(TEXT("A float at its decimal clamp bound commits"), Commits, 3);
	TestTrue(TEXT("A float at its decimal clamp bound is stored"),
		StoredAtBound.GetValueFloat(TEXT("Shine")).HasValue() && StoredAtBound.GetValueFloat(TEXT("Shine")).GetValue() == 0.1f);

	Values.SetValueFloat(TEXT("Shine"), 0.11f);
	TestFalse(TEXT("A float above its clamp is refused"), Tool->SetValues(TEXT("Skin"), Values).IsValid());
	TestEqual(TEXT("A refused float commits nothing"), Commits, 3);

	// Read as signed, this value is negative and passes the upper clamp.
	Values = Tool->GetValues(TEXT("Skin"));
	Values.SetValueUInt64(TEXT("Count"), TNumericLimits<uint64>::Max() - 5);
	TestFalse(TEXT("An unsigned 64-bit value above its clamp is refused"), Tool->SetValues(TEXT("Skin"), Values).IsValid());
	TestEqual(TEXT("A refused unsigned value commits nothing"), Commits, 3);

	Values = Tool->GetValues(TEXT("Skin"));
	Values.SetValueStruct(TEXT("Tint"), FLinearColor(0.1f, 0.2f, 0.3f, 1.0f));
	TestTrue(TEXT("A struct value is set"), Tool->SetValues(TEXT("Skin"), Values).IsValid());
	TestEqual(TEXT("A set struct commits once"), Commits, 4);

	// A state whose Gloss is a string, not the config's float, must not replace the working state.
	FInstancedPropertyBag MismatchedBag;
	MismatchedBag.AddProperty(TEXT("Gloss"), EPropertyBagPropertyType::String);
	FInstancedStruct MismatchedState;
	MismatchedState.InitializeAs(MismatchedBag.GetPropertyBagStruct(), MismatchedBag.GetValue().GetMemory());
	const FInstancedStruct StateBeforeMismatch = Tool->GetState(TEXT("Skin"));
	AddExpectedError(TEXT("ignoring a preview of config 'Skin'"), EAutomationExpectedErrorFlags::Contains, 1);
	Tool->PreviewState(TEXT("Skin"), MismatchedState);
	TestTrue(TEXT("A preview with a different layout is ignored"), Tool->GetState(TEXT("Skin")) == StateBeforeMismatch);
	AddExpectedError(TEXT("ignoring a new state for config 'Skin'"), EAutomationExpectedErrorFlags::Contains, 1);
	Tool->SetState(TEXT("Skin"), MismatchedState);
	TestTrue(TEXT("A new state with a different layout is ignored"), Tool->GetState(TEXT("Skin")) == StateBeforeMismatch);
	TestTrue(TEXT("The committed state keeps its layout"), Tool->GetCommittedState(TEXT("Skin")) == StateBeforeMismatch);

	Tool->Commit(TEXT("Skin"));
	TestEqual(TEXT("Unchanged commits are skipped"), Commits, 4);

	Tool->SetAssetLock(nullptr);
	Tool->OnCommitted.Clear();
	Tool->Shutdown();
	TestTransaction.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolChangePayloadTest,
	"CharacterCreationTools.MaterialEdit.ChangePayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolChangePayloadTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	if (GUndo)
	{
		AddWarning(TEXT("Skipped: a transaction is already active, and cancelling this test's transaction would cancel it too."));
		return true;
	}

	FScopedTransaction TestTransaction(FText::FromString(TEXT("Material edit tool change payload test")));
	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet = MakeConfigSet();
	AddAppearance(ConfigSet.Get(), TEXT("Normal"));
	TStrongObjectPtr<UCharacterMaterialEditTool> Tool(NewObject<UCharacterMaterialEditTool>());
	UCharacterMaterialEditTool::FInitParams InitParams;
	InitParams.ConfigSet = ConfigSet.Get();
	// Two configs, so a payload naming the wrong one fails.
	for (const TCHAR* ConfigName : { TEXT("Eyes"), TEXT("Skin") })
	{
		UCharacterMaterialEditConfig* Config = NewObject<UCharacterMaterialEditConfig>(ConfigSet.Get());
		Config->CustomPropertiesStruct.AddProperty(TEXT("Gloss"), EPropertyBagPropertyType::Float);
		ConfigSet->Configs.Add(ConfigName, Config);

		FInstancedStruct InitialState;
		InitialState.InitializeAs(Config->CustomPropertiesStruct.GetPropertyBagStruct(), Config->CustomPropertiesStruct.GetValue().GetMemory());
		InitParams.InitialParameterStates.Add(ConfigName, InitialState);
	}
	Tool->Initialize(InitParams);
	const TSharedRef<FCharacterEditAssetLock> AssetLock = MakeShared<FCharacterEditAssetLock>(ConfigSet.Get());
	Tool->SetAssetLock(AssetLock);

	struct FEvent
	{
		FName Name;
		bool bHasPayload = false;
		FCharacterMaterialEditChange Change;
	};
	TArray<FEvent> Events;
	auto Record = [&Events](FName InName, FConstStructView InPayload)
	{
		FEvent& Event = Events.Add_GetRef({ InName, InPayload.IsValid() });
		if (const FCharacterMaterialEditChange* Change = InPayload.GetPtr<const FCharacterMaterialEditChange>())
		{
			Event.Change = *Change;
		}
	};
	Tool->OnChanged.AddLambda([&Record](FConstStructView InPayload)
		{
			Record(TEXT("Changed"), InPayload);
		});
	Tool->OnCommitted.AddLambda([&Record](FConstStructView InPayload)
		{
			Record(TEXT("Committed"), InPayload);
		});

	FInstancedPropertyBag GlossValues;
	GlossValues.AddProperty(TEXT("Gloss"), EPropertyBagPropertyType::Float);
	GlossValues.SetValueFloat(TEXT("Gloss"), 0.25f);
	TestTrue(TEXT("A typed value is set"), Tool->SetValues(TEXT("Skin"), GlossValues).IsValid());
	const FEvent* Commit = Events.FindByPredicate([](const FEvent& Event) { return Event.Name == TEXT("Committed"); });
	if (TestNotNull(TEXT("A parameter edit commits"), Commit))
	{
		TestTrue(TEXT("The commit carries a material edit payload"), Commit->bHasPayload && Commit->Change.ConfigName != NAME_None);
		TestEqual(TEXT("The commit payload names the edited config"), Commit->Change.ConfigName, FName(TEXT("Skin")));
		TestEqual(TEXT("A parameter commit names no appearance"), Commit->Change.AppearanceName, FName(NAME_None));
	}
	TestTrue(TEXT("The commit is preceded by a change for the same config"), Events.Num() >= 2
		&& Events.Last().Name == TEXT("Committed") && Events.Last(1).Name == TEXT("Changed")
		&& Events.Last(1).Change.ConfigName == TEXT("Skin"));

	Events.Reset();
	Tool->SetActiveAppearance(TEXT("Normal"));
	TestEqual(TEXT("An appearance commit sends one change and one commit"), Events.Num(), 2);
	TestTrue(TEXT("An appearance commit names the appearance"), Events.Num() == 2
		&& Events[0].Name == TEXT("Changed") && Events[1].Name == TEXT("Committed")
		&& Events[1].Change.AppearanceName == TEXT("Normal") && Events[1].Change.ConfigName.IsNone());

#if WITH_EDITOR
	// Called directly: the edits above are nested in the test transaction, which cannot be undone on its own.
	Events.Reset();
	Tool->PreEditUndo();
	Tool->PostEditUndo();
	TestEqual(TEXT("Undo sends one change and one commit"), Events.Num(), 2);
	TestTrue(TEXT("Undo sends OnChanged before OnCommitted"), Events.Num() == 2
		&& Events[0].Name == TEXT("Changed") && Events[1].Name == TEXT("Committed"));
	TestTrue(TEXT("Undo sends empty payloads, so listeners re-read"), Events.Num() == 2 && !Events[0].bHasPayload && !Events[1].bHasPayload);
#endif

	Tool->SetAssetLock(nullptr);
	Tool->OnChanged.Clear();
	Tool->OnCommitted.Clear();
	Tool->Shutdown();
	TestTransaction.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditConfigOverlapTest,
	"CharacterCreationTools.MaterialEdit.ConfigOverlap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditConfigOverlapTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet = MakeConfigSet();
	auto AddDirectConfig = [&ConfigSet](FName InToolName, FName InParameter)
	{
		UCharacterMaterialEditConfig* Config = NewObject<UCharacterMaterialEditConfig>(ConfigSet.Get());
		UCharacterMaterialEditDirectMappings* Direct = NewObject<UCharacterMaterialEditDirectMappings>(Config);
		FCharacterMaterialEditDirectMapping Mapping;
		Mapping.TargetMaterialSlots.Add(MakeFaceSlot(TEXT("Skin")));
		Mapping.PropertyName = TEXT("Value");
		Mapping.MaterialParameter = InParameter;
		Direct->DirectMappings.Add(Mapping);
		Config->Mappings.Add(Direct);
		ConfigSet->Configs.Add(InToolName, Config);
	};

	AddDirectConfig(TEXT("Skin"), TEXT("Gloss"));
	AddDirectConfig(TEXT("Makeup"), TEXT("Roughness"));
	// No overlap: the configs write different parameters on the same slot.
	ConfigSet->LogOverlappingConfigs();

	AddDirectConfig(TEXT("Blush"), TEXT("Gloss"));
	AddExpectedError(TEXT("both write parameter 'Gloss' on 'Face' slot 'Skin'"), EAutomationExpectedErrorFlags::Contains, 1);
	ConfigSet->LogOverlappingConfigs();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditToolSlotMaterialInstancesTest,
	"CharacterCreationTools.TattooBuilder.MaterialEdit.SlotMaterialInstances",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditToolSlotMaterialInstancesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::MaterialEditToolTests;

	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet = MakeConfigSet();
	UCharacterMaterialAppearance* Normal = AddAppearance(ConfigSet.Get(), TEXT("Normal"));
	Normal->bUseTattooBuilder = true;
	ConfigSet->DefaultAppearance = TEXT("Normal");
	AddOverrides(ConfigSet.Get(), TEXT("Face"), { MakeOverrideEntry(TEXT("Skin")), MakeOverrideEntry(TEXT("Eyes")) });

	UCharacterMaterialEditConfig* TattooConfig = NewObject<UCharacterMaterialEditConfig>(ConfigSet.Get());
	UCharacterMaterialEditTattooBuilderMappings* TattooMappings = NewObject<UCharacterMaterialEditTattooBuilderMappings>(TattooConfig);
	FCharacterMaterialEditTattooBuilderMapping& TattooMapping = TattooMappings->Mappings.AddDefaulted_GetRef();
	TattooMapping.Appearances.Add(TEXT("Normal"));
	FCharacterTattooBuilderSurfaceBinding& TattooBinding = TattooMapping.SurfaceBindings.AddDefaulted_GetRef();
	TattooBinding.Surface = TEXT("Face");
	TattooBinding.TargetMaterialSlots.Add(MakeFaceSlot(TEXT("Skin")));
	TattooBinding.Material.ColorTextureParameter = TEXT("TattooColor");
	TattooConfig->Mappings.Add(TattooMappings);
	ConfigSet->Configs.Add(TEXT("TattooBuilder"), TattooConfig);

	UMaterialInterface* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Skin"))));
	Mesh->GetMaterials().Add(FSkeletalMaterial(DefaultMaterial, FName(TEXT("Eyes"))));

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool = MakeTool(ConfigSet.Get());
	TestTrue(TEXT("Unbound tool has no slot instances"), Tool->GetSlotMaterialInstances(MakeFaceSlot(TEXT("Skin"))).IsEmpty());

	Tool->SetTargetMeshes({ { TEXT("Face"), Mesh.Get() } });
	const TArray<UMaterialInstanceDynamic*> TattooSkin = Tool->GetSlotMaterialInstances(MakeFaceSlot(TEXT("Skin")));
	if (TestEqual(TEXT("A tattoo-mapped slot gets a MID even when its appearance leaves the material unchanged"), TattooSkin.Num(), 1))
	{
		TestTrue(TEXT("The tattoo MID is installed on the slot"), TattooSkin[0] == Mesh->GetMaterials()[0].MaterialInterface);
	}

	// Skin inherits parameters (accepts edits), Eyes doesn't.
	FCharacterMaterialOverrideState State;
	for (const TCHAR* SlotName : { TEXT("Skin"), TEXT("Eyes") })
	{
		FCharacterMaterialOverride& Override = State.Overrides.AddDefaulted_GetRef();
		Override.Slot = MakeFaceSlot(SlotName);
		Override.Material = DefaultMaterial;
	}
	State.Overrides[0].bInheritParameters = true;
	Tool->PreviewMaterialOverrides(State);

	const TArray<UMaterialInstanceDynamic*> Skin = Tool->GetSlotMaterialInstances(MakeFaceSlot(TEXT("Skin")));
	if (TestEqual(TEXT("The editable slot gives its MID"), Skin.Num(), 1))
	{
		TestTrue(TEXT("It is the MID on the mesh slot"), Skin[0] == Mesh->GetMaterials()[0].MaterialInterface);
	}
	TestNotNull(TEXT("The non-inheriting override is a MID too"), Cast<UMaterialInstanceDynamic>(Mesh->GetMaterials()[1].MaterialInterface));
	TestTrue(TEXT("A slot whose override does not accept edits gives nothing"), Tool->GetSlotMaterialInstances(MakeFaceSlot(TEXT("Eyes"))).IsEmpty());

	UCharacterMaterialEditOverrideConfig* OverrideConfig = ConfigSet->MaterialOverrides.FindRef(TEXT("Face")).Get();
	OverrideConfig->Overrides[0].SkipInheritanceParameters.Add(TEXT("TattooColor"));
	Tool->PreviewMaterialOverrides(State);
	TestTrue(TEXT("A tattoo binding excluded by the override exposes no writable MID"), Tool->GetSlotMaterialInstances(MakeFaceSlot(TEXT("Skin"))).IsEmpty());
	TestTrue(TEXT("An unknown slot gives nothing"), Tool->GetSlotMaterialInstances(MakeFaceSlot(TEXT("Teeth"))).IsEmpty());

	Tool->Shutdown();
	TestTrue(TEXT("A detached tool gives nothing"), Tool->GetSlotMaterialInstances(MakeFaceSlot(TEXT("Skin"))).IsEmpty());
	return true;
}

#endif
