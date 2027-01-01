// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshBuildData.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "BoneWeights.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "ScopedTransaction.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshLegacyCustomVersions.h"
#include "SkinnedAssetCompiler.h"
#include "UObject/Package.h"

namespace UE::SkeletalMeshBuildData::Tests
{
namespace
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	const FName AuthoredMorph("Authored");
	const FName HeavyProfile("Heavy");
	const FName LightProfile("Light");

	/** Keeps the edits that a test makes out of the editor's undo history. */
	struct FDiscardedTransaction : FScopedTransaction
	{
		FDiscardedTransaction() : FScopedTransaction(INVTEXT("SkeletalMeshBuildData test")) {}
		~FDiscardedTransaction() { Cancel(); }
	};

	/** Builds a mesh with two LODs of two sections, which all have the morph target and the skin weight profiles above. */
	USkeletalMesh* MakeMesh()
	{
		const FName RootBone("Root");
		USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
		{
			FReferenceSkeletonModifier Modifier(Skeleton);
			Modifier.Add(FMeshBoneInfo(RootBone, RootBone.ToString(), INDEX_NONE), FTransform::Identity);
		}
		FReferenceSkeleton RefSkeleton;
		{
			FReferenceSkeletonModifier Modifier(RefSkeleton, Skeleton);
			Modifier.Add(FMeshBoneInfo(RootBone, RootBone.ToString(), INDEX_NONE), FTransform::Identity);
		}

		const FName SlotNames[] = { FName("Slot0"), FName("Slot1") };
		TArray<FSkeletalMaterial> Materials;
		for (const FName SlotName : SlotNames)
		{
			Materials.Emplace(nullptr, SlotName, SlotName);
		}

		USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		Mesh->PreEditChange(nullptr);
		Mesh->GetPartial<FSkeletalMeshEngineData>().SetSkeleton(Skeleton);
		Mesh->SetRefSkeleton(RefSkeleton);
		Mesh->CalculateInvRefMatrices();
		Mesh->SetMaterials(MoveTemp(Materials));

		for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
		{
			FMeshDescription Description;
			FSkeletalMeshAttributes Attributes(Description);
			Attributes.Register();

			const FBoneID BoneID = Attributes.CreateBone();
			Attributes.GetBoneNames().Set(BoneID, RootBone);
			Attributes.GetBoneParentIndices().Set(BoneID, INDEX_NONE);
			Attributes.GetBonePoses().Set(BoneID, FTransform::Identity);

			Attributes.RegisterMorphTargetAttribute(AuthoredMorph, false);
			Attributes.RegisterSkinWeightAttribute(HeavyProfile);
			Attributes.RegisterSkinWeightAttribute(LightProfile);

			for (int32 SectionIndex = 0; SectionIndex < 2; ++SectionIndex)
			{
				const FPolygonGroupID PolygonGroup = Description.CreatePolygonGroup();
				Attributes.GetPolygonGroupMaterialSlotNames().Set(PolygonGroup, SlotNames[SectionIndex]);

				const FVector3f Offset(SectionIndex * 20.0f, 0.0f, 0.0f);
				const FVector3f Corners[] = { FVector3f(0.0f, 0.0f, 0.0f), FVector3f(0.0f, 10.0f, 0.0f), FVector3f(10.0f, 0.0f, 0.0f) };
				TArray<FVertexInstanceID> Instances;
				for (const FVector3f& Corner : Corners)
				{
					const FVertexID Vertex = Description.CreateVertex();
					Attributes.GetVertexPositions()[Vertex] = Corner + Offset;
					Attributes.GetVertexMorphPositionDelta(AuthoredMorph)[Vertex] = FVector3f(0.0f, 0.0f, 5.0f);

					const FVertexInstanceID Instance = Description.CreateVertexInstance(Vertex);
					Attributes.GetVertexInstanceUVs().Set(Instance, 0, FVector2f(Corner.X, Corner.Y) / 10.0f);
					Attributes.GetVertexInstanceNormals()[Instance] = FVector3f(0.0f, 0.0f, 1.0f);
					Attributes.GetVertexInstanceTangents()[Instance] = FVector3f(1.0f, 0.0f, 0.0f);
					Attributes.GetVertexInstanceBinormalSigns()[Instance] = 1.0f;
					Instances.Add(Instance);
				}
				Description.CreateTriangle(PolygonGroup, { Instances[0], Instances[1], Instances[2] });
			}

			const UE::AnimationCore::FBoneWeight RootWeight(0, 1.0f);
			for (const FName Profile : { FName(NAME_None), HeavyProfile, LightProfile })
			{
				FSkinWeightsVertexAttributesRef SkinWeights = Attributes.GetVertexSkinWeights(Profile);
				for (const FVertexID Vertex : Description.Vertices().GetElementIDs())
				{
					SkinWeights.Set(Vertex, TConstArrayView<UE::AnimationCore::FBoneWeight>(&RootWeight, 1));
				}
			}

			FSkeletalMeshLODInfo LODInfo;
			LODInfo.BuildSettings.bRecomputeNormals = false;
			LODInfo.BuildSettings.bRecomputeTangents = false;
			LODInfo.ReductionSettings.NumOfTrianglesPercentage = 1.0f;
			LODInfo.ReductionSettings.NumOfVertPercentage = 1.0f;
			LODInfo.ReductionSettings.MaxDeviationPercentage = 0.0f;
			LODInfo.ReductionSettings.BaseLOD = LODIndex;
			Mesh->AddLODInfo(LODInfo);
			Mesh->GetImportedModel()->LODModels.Add(new FSkeletalMeshLODModel());
			Mesh->CreateMeshDescription(LODIndex, MoveTemp(Description));
			Mesh->CommitMeshDescription(LODIndex);
		}

		Mesh->PostEditChange();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
		return Mesh;
	}

	/** Returns the mesh, or null after reporting an error if the build didn't give the two LODs of two sections. */
	USkeletalMesh* MakeCheckedMesh(FAutomationTestBase& Test)
	{
		USkeletalMesh* Mesh = MakeMesh();
		const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
		if (!Test.TestNotNull(TEXT("The mesh has an imported model"), Model))
		{
			return nullptr;
		}
		if (!Test.TestEqual(TEXT("Number of LODs"), Model->LODModels.Num(), 2)
			|| !Test.TestEqual(TEXT("Number of sections in LOD 0"), Model->LODModels[0].Sections.Num(), 2)
			|| !Test.TestEqual(TEXT("Number of sections in LOD 1"), Model->LODModels[1].Sections.Num(), 2))
		{
			return nullptr;
		}
		return Mesh;
	}

	TMap<FName, FMorphTargetLODModel> MakeMorphs(TConstArrayView<FName> Names)
	{
		TMap<FName, FMorphTargetLODModel> Morphs;
		for (const FName Name : Names)
		{
			FMorphTargetDelta& Delta = Morphs.Add(Name).Vertices.AddDefaulted_GetRef();
			Delta.PositionDelta = FVector3f(1.0f, 0.0f, 0.0f);
		}
		return Morphs;
	}

	TArray<FName> GetProfileNames(const USkeletalMesh& Mesh)
	{
		TArray<FName> Names;
		for (const FSkinWeightProfileInfo& Profile : Mesh.GetSkinWeightProfiles())
		{
			Names.Add(Profile.Name);
		}
		Names.Sort(FNameLexicalLess());
		return Names;
	}

	bool HasSourceProfile(const USkeletalMesh& Mesh, int32 LODIndex, FName Name)
	{
		const FMeshDescription* Description = Mesh.GetMeshDescription(LODIndex);
		return Description && FSkeletalMeshConstAttributes(*Description).GetSkinWeightProfileNames().Contains(Name);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMorphTargetNamesTest, "System.Engine.SkeletalMeshBuildData.MorphTargetNames", TestFlags)
bool FMorphTargetNamesTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshBuildData& BuildData = Mesh->GetPartial<FSkeletalMeshBuildData>();
	const FName Alpha("Alpha");
	const FName Zeta("Zeta");

	BuildData.SetMorphTargetsForLOD(0, MakeMorphs({ Zeta, Alpha }));
	TestEqual(TEXT("New names come after the existing one, sorted"), TArray<FName>(Mesh->GetMorphTargetNames()), TArray<FName>({ AuthoredMorph, Alpha, Zeta }));
	TestEqual(TEXT("The index of a new name can be looked up"), Mesh->FindMorphTargetIndex(Zeta), 2);
	TestTrue(TEXT("The LOD has the new morph target"), Mesh->GetImportedModel()->LODModels[0].MorphTargets.Contains(Zeta));

	BuildData.SetMorphTargetsForLOD(0, MakeMorphs({ Zeta }));
	TestEqual(TEXT("A name that no LOD has any more is removed"), TArray<FName>(Mesh->GetMorphTargetNames()), TArray<FName>({ AuthoredMorph, Zeta }));

	for (FSkeletalMeshLODModel& Model : Mesh->GetImportedModel()->LODModels)
	{
		Model.MorphTargets.Empty();
	}
	BuildData.RebuildMorphTargetNamesFromLODModels(true);
	TestEqual(TEXT("Unused names stay when asked to"), TArray<FName>(Mesh->GetMorphTargetNames()), TArray<FName>({ AuthoredMorph, Zeta }));
	BuildData.RebuildMorphTargetNamesFromLODModels();
	TestEqual(TEXT("A name that only the source mesh has stays"), TArray<FName>(Mesh->GetMorphTargetNames()), TArray<FName>({ AuthoredMorph }));
	TestEqual(TEXT("The index of a removed name can't be looked up"), Mesh->FindMorphTargetIndex(Zeta), static_cast<int32>(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintFunctionsTest, "System.Engine.SkeletalMeshBuildData.BlueprintFunctions", TestFlags)
bool FBlueprintFunctionsTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshBuildData& BuildData = Mesh->GetPartial<FSkeletalMeshBuildData>();
	const FDiscardedTransaction Transaction;
	const FName Renamed("Renamed");

	// The component isn't registered, so only the mesh edits refresh its active morph targets.
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(Mesh);
	Component->SetMorphTarget(Renamed, 1.0f);
	TestEqual(TEXT("No morph target is active before the rename"), Component->ActiveMorphTargets.Num(), 0);

	TestTrue(TEXT("RenameMorphTarget succeeds"), BuildData.RenameMorphTarget(AuthoredMorph, Renamed));
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	TestEqual(TEXT("The morph target has the new name"), TArray<FName>(Mesh->GetMorphTargetNames()), TArray<FName>({ Renamed }));
	TestEqual(TEXT("The renamed morph target is active on the component"), Component->ActiveMorphTargets.Num(), 1);
	TestTrue(TEXT("RemoveMorphTarget succeeds"), BuildData.RemoveMorphTarget(Renamed));
	TestEqual(TEXT("The morph target is removed"), Mesh->GetNumMorphTargets(), 0);
	TestEqual(TEXT("The removed morph target isn't active on the component"), Component->ActiveMorphTargets.Num(), 0);
	TestFalse(TEXT("RemoveMorphTarget fails for a name that is gone"), BuildData.RemoveMorphTarget(Renamed));

	TestTrue(TEXT("RemoveSkinWeightProfile succeeds"), BuildData.RemoveSkinWeightProfile(HeavyProfile, true));
	TestEqual(TEXT("The other profile stays"), GetProfileNames(*Mesh), TArray<FName>({ LightProfile }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinWeightProfilesTest, "System.Engine.SkeletalMeshBuildData.SkinWeightProfiles", TestFlags)
bool FSkinWeightProfilesTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshBuildData& BuildData = Mesh->GetPartial<FSkeletalMeshBuildData>();
	const FDiscardedTransaction Transaction;
	const FName Renamed("Renamed");
	const FName Missing("Missing");

	TestFalse(TEXT("Rename refuses an empty name"), BuildData.RenameSkinWeightProfile(HeavyProfile, NAME_None));
	TestFalse(TEXT("Rename refuses a name in use"), BuildData.RenameSkinWeightProfile(HeavyProfile, LightProfile));
	TestFalse(TEXT("Rename refuses a missing profile"), BuildData.RenameSkinWeightProfile(Missing, Renamed));
	TestTrue(TEXT("Rename to the same name succeeds"), BuildData.RenameSkinWeightProfile(HeavyProfile, HeavyProfile));
	TestEqual(TEXT("None of these changed the profiles"), GetProfileNames(*Mesh), TArray<FName>({ HeavyProfile, LightProfile }));

	TestTrue(TEXT("Rename succeeds"), BuildData.RenameSkinWeightProfile(HeavyProfile, Renamed, true));
	TestEqual(TEXT("The mesh lists the new name"), GetProfileNames(*Mesh), TArray<FName>({ LightProfile, Renamed }));
	for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
	{
		TestTrue(FString::Printf(TEXT("The source mesh of LOD %d has the new name"), LODIndex), HasSourceProfile(*Mesh, LODIndex, Renamed));
		TestFalse(FString::Printf(TEXT("The source mesh of LOD %d lost the old name"), LODIndex), HasSourceProfile(*Mesh, LODIndex, HeavyProfile));
		const TMap<FName, FImportedSkinWeightProfileData>& Profiles = Mesh->GetImportedModel()->LODModels[LODIndex].SkinWeightProfiles;
		TestTrue(FString::Printf(TEXT("The model of LOD %d has the new name"), LODIndex), Profiles.Contains(Renamed));
		TestFalse(FString::Printf(TEXT("The model of LOD %d lost the old name"), LODIndex), Profiles.Contains(HeavyProfile));
	}

	TestFalse(TEXT("Remove returns false for a missing profile"), BuildData.RemoveSkinWeightProfiles({ Missing }));
	TestTrue(TEXT("Remove succeeds"), BuildData.RemoveSkinWeightProfiles({ Renamed, LightProfile }, true));
	TestEqual(TEXT("No profile is left"), Mesh->GetNumSkinWeightProfiles(), 0);
	TestFalse(TEXT("The source mesh of LOD 1 has no profile"), HasSourceProfile(*Mesh, 1, LightProfile));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRemoveMeshSectionTest, "System.Engine.SkeletalMeshBuildData.RemoveMeshSection", TestFlags)
bool FRemoveMeshSectionTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshBuildData& BuildData = Mesh->GetPartial<FSkeletalMeshBuildData>();
	const FDiscardedTransaction Transaction;

	AddExpectedMessagePlain(TEXT("LOD5 does not exist in the mesh"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	BuildData.RemoveMeshSection(5, 0);
	AddExpectedMessagePlain(TEXT("Section 7 does not exist in LOD0"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	BuildData.RemoveMeshSection(0, 7);

	BuildData.RemoveMeshSection(0, 1);
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	FSkeletalMeshLODModel& Model = Mesh->GetImportedModel()->LODModels[0];
	if (!TestEqual(TEXT("The section is still in the model"), Model.Sections.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("The section is disabled"), Model.Sections[1].bDisabled);
	TestTrue(TEXT("The section's user data is disabled"), Model.UserSectionsData.FindChecked(Model.Sections[1].OriginalDataSectionIndex).bDisabled);
	TestFalse(TEXT("The other section is enabled"), Model.Sections[0].bDisabled);

	Model.UserSectionsData.FindChecked(Model.Sections[0].OriginalDataSectionIndex).ClothingData.AssetGuid = FGuid::NewGuid();
	AddExpectedMessagePlain(TEXT("clothing is currently bound to Lod0 Section 0"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	BuildData.RemoveMeshSection(0, 0);
	TestFalse(TEXT("A section with clothing stays enabled"), Model.Sections[0].bDisabled);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSectionDataTest, "System.Engine.SkeletalMeshBuildData.SectionData", TestFlags)
bool FSectionDataTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshBuildData& BuildData = Mesh->GetPartial<FSkeletalMeshBuildData>();
	TArray<FSkelMeshSection>& Sections0 = Mesh->GetImportedModel()->LODModels[0].Sections;
	TArray<FSkelMeshSection>& Sections1 = Mesh->GetImportedModel()->LODModels[1].Sections;
	FSkeletalMeshLODInfo* LODInfo0 = Mesh->GetLODInfo(0);
	FSkeletalMeshLODInfo* LODInfo1 = Mesh->GetLODInfo(1);
	if (!TestNotNull(TEXT("LOD 0 has settings"), LODInfo0) || !TestNotNull(TEXT("LOD 1 has settings"), LODInfo1))
	{
		return false;
	}

	// Material indices
	LODInfo0->LODMaterialMap = { 9, 0 };
	Sections0[0].MaterialIndex = 0;
	Sections0[1].MaterialIndex = 9;
	LODInfo1->LODMaterialMap.Empty();
	Sections1[0].MaterialIndex = 9;
	Sections1[0].OriginalDataSectionIndex = 9;
	Sections1[1].MaterialIndex = 9;
	Sections1[1].OriginalDataSectionIndex = 1;
	BuildData.ValidateAllLodMaterialIndexes();
	TestEqual(TEXT("An invalid entry of the material map is cleared"), LODInfo0->LODMaterialMap[0], static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("A valid entry of the material map stays"), LODInfo0->LODMaterialMap[1], 0);
	TestEqual(TEXT("An invalid material index becomes that of the material map"), static_cast<int32>(Sections0[1].MaterialIndex), 0);
	TestEqual(TEXT("Without a map it becomes the original section index"), static_cast<int32>(Sections1[1].MaterialIndex), 1);
	TestEqual(TEXT("Without a valid original section index it becomes 0"), static_cast<int32>(Sections1[0].MaterialIndex), 0);

	// The LOD up to which a section is generated
	Sections0[0].GenerateUpToLodIndex = 0;
	Sections0[1].GenerateUpToLodIndex = 1;
	Sections1[0].GenerateUpToLodIndex = 0;
	Sections1[1].GenerateUpToLodIndex = INDEX_NONE;
	BuildData.UpdateGenerateUpToData();
	TestEqual(TEXT("The section's own LOD stays"), Sections0[0].GenerateUpToLodIndex, 0);
	TestEqual(TEXT("A later LOD stays"), Sections0[1].GenerateUpToLodIndex, 1);
	TestEqual(TEXT("An earlier LOD is raised to the section's own"), Sections1[0].GenerateUpToLodIndex, 1);
	TestEqual(TEXT("An unset LOD stays unset"), Sections1[1].GenerateUpToLodIndex, static_cast<int32>(INDEX_NONE));

	// Bones to remove
	const FName Hand("Hand");
	const FName Foot("Foot");
	BuildData.AddBoneToReductionSetting(1, Hand);
	BuildData.AddBoneToReductionSetting(1, TArray<FName>({ Hand, Foot }));
	BuildData.AddBoneToReductionSetting(5, Hand);
	TestEqual(TEXT("LOD 1 removes each bone once"), LODInfo1->BonesToRemove.Num(), 2);
	TestEqual(TEXT("LOD 0 removes no bone"), LODInfo0->BonesToRemove.Num(), 0);

	// Vertex colors
	if (!TestTrue(TEXT("The section has vertices"), Sections0[0].SoftVertices.Num() > 0))
	{
		return false;
	}
	const FVector3f Position = Sections0[0].SoftVertices[0].Position;
	Sections0[0].SoftVertices[0].Color = FColor(10, 20, 30, 40);
	Mesh->SetHasVertexColors(false);
	TestEqual(TEXT("A mesh without vertex colors returns none"), BuildData.GetVertexColorData().Num(), 0);
	Mesh->SetHasVertexColors(true);
	const TMap<FVector3f, FColor> Colors = BuildData.GetVertexColorData();
	const FColor* Color = Colors.Find(Position);
	if (TestNotNull(TEXT("The position has a color"), Color))
	{
		TestEqual(TEXT("The vertex's color"), *Color, FColor(10, 20, 30, 40));
	}
	TestEqual(TEXT("An LOD that doesn't exist returns no colors"), BuildData.GetVertexColorData(5).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacyClothingSectionsTest, "System.Engine.SkeletalMeshBuildData.LegacyClothingSections", TestFlags)
bool FLegacyClothingSectionsTest::RunTest(const FString& Parameters)
{
	const FGuid ClothingGuid = FGuid::NewGuid();
	const auto MakeLegacyMesh = [&ClothingGuid](UPackage* Package)
	{
		// Section 1 is the clothing copy of section 0.
		USkeletalMesh* Mesh = NewObject<USkeletalMesh>(Package, NAME_None, RF_Transient);
		FSkeletalMeshLODModel* Model = new FSkeletalMeshLODModel();
		Mesh->GetImportedModel()->LODModels.Add(Model);
		Model->Sections.SetNum(2);
		for (int32 SectionIndex = 0; SectionIndex < 2; ++SectionIndex)
		{
			FSkelMeshSection& Section = Model->Sections[SectionIndex];
			Section.BaseVertexIndex = SectionIndex * 3;
			Section.BaseIndex = SectionIndex * 3;
			Section.NumTriangles = 1;
			Section.NumVertices = 3;
			Section.SoftVertices.SetNumZeroed(3);
			Section.OriginalDataSectionIndex = SectionIndex;
			Model->UserSectionsData.Add(SectionIndex);
		}
		Model->Sections[0].bLegacyClothingSection_DEPRECATED = true;
		Model->Sections[0].CorrespondClothSectionIndex_DEPRECATED = 1;
		Model->Sections[1].ClothingData.AssetGuid = ClothingGuid;
		Model->Sections[1].ClothMappingDataLODs.AddDefaulted_GetRef().SetNum(3);
		Model->Sections[1].BoneMap = { 4 };
		Model->IndexBuffer = { 0, 1, 2, 3, 4, 5 };
		Model->NumVertices = 6;
		return Mesh;
	};

	// A mesh has the version that its package was saved with. A package without a skeletal mesh was saved without a version for
	// them, which counts as older than all versions.
	UPackage* TexturePackage = LoadPackage(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture"), LOAD_None);
	if (!TestNotNull(TEXT("The texture's package loads"), TexturePackage))
	{
		return false;
	}
	USkeletalMesh* OldMesh = MakeLegacyMesh(TexturePackage);
	if (!TestTrue(TEXT("The mesh has an old version"), OldMesh->GetLinkerCustomVersion(FSkeletalMeshCustomVersion::GUID) < FSkeletalMeshCustomVersion::RemoveDuplicatedClothingSections))
	{
		return false;
	}
	OldMesh->GetPartial<FSkeletalMeshBuildData>().RemoveLegacyClothingSections();
	const FSkeletalMeshLODModel& OldModel = OldMesh->GetImportedModel()->LODModels[0];
	if (!TestEqual(TEXT("The copy is removed"), OldModel.Sections.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The copy's vertices are removed"), static_cast<int32>(OldModel.NumVertices), 3);
	TestEqual(TEXT("The copy's indices are removed"), OldModel.IndexBuffer.Num(), 3);
	TestTrue(TEXT("The original section has the clothing"), OldModel.Sections[0].HasClothingData() && OldModel.Sections[0].ClothingData.AssetGuid == ClothingGuid);
	TestEqual(TEXT("The original section has the copy's bones"), OldModel.Sections[0].BoneMap.Num(), 1);
	TestFalse(TEXT("The original section isn't a legacy one any more"), OldModel.Sections[0].bLegacyClothingSection_DEPRECATED);
	TestTrue(TEXT("The user data of the original section has the clothing"), OldModel.UserSectionsData.FindChecked(0).ClothingData.AssetGuid == ClothingGuid);

	USkeletalMesh* NewMesh = MakeLegacyMesh(GetTransientPackage());
	NewMesh->GetPartial<FSkeletalMeshBuildData>().RemoveLegacyClothingSections();
	TestEqual(TEXT("A mesh with the current version doesn't change"), NewMesh->GetImportedModel()->LODModels[0].Sections.Num(), 2);
	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
