// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshBuildData.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "AssetCompilingManager.h"
#include "BoneWeights.h"
#include "ClothingAssetBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "Engine/NaniteAssemblyData.h"
#include "Engine/RendererSettings.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Hash/Blake3.h"
#include "IMeshReductionManagerModule.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshVertexBuffer.h"
#include "Rendering/SkinWeightProfile.h"
#include "Rendering/SkinWeightProfileDefaults.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "RenderUtils.h"
#include "ScopedTransaction.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshLegacyCustomVersions.h"
#include "SkeletalMeshProjectSettings.h"
#include "SkinnedAssetCompiler.h"
#include "StripDataFlags.h"
#include "Tests/AutomationCommon.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UnrealType.h"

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

	/** Builds a mesh with two LODs of two sections, which all have the skin weight profiles above and, unless it is left out, the morph target. */
	USkeletalMesh* MakeMesh(bool bWithMorphTarget = true)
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

			if (bWithMorphTarget)
			{
				Attributes.RegisterMorphTargetAttribute(AuthoredMorph, false);
			}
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
					if (bWithMorphTarget)
					{
						Attributes.GetVertexMorphPositionDelta(AuthoredMorph)[Vertex] = FVector3f(0.0f, 0.0f, 5.0f);
					}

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
	USkeletalMesh* MakeCheckedMesh(FAutomationTestBase& Test, bool bWithMorphTarget = true)
	{
		USkeletalMesh* Mesh = MakeMesh(bWithMorphTarget);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMorphTargetRefreshTest, "System.Engine.SkeletalMeshBuildData.MorphTargetRefresh", TestFlags)
bool FMorphTargetRefreshTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshEngineData& EngineData = Mesh->GetPartial<FSkeletalMeshEngineData>();

	// The components aren't registered, so only the mesh refreshes their active morph targets.
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(Mesh);
	Component->SetMorphTarget(AuthoredMorph, 1.0f);
	USkeletalMesh* OtherMesh = MakeCheckedMesh(*this);
	if (!OtherMesh)
	{
		return false;
	}
	USkeletalMeshComponent* OtherComponent = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	OtherComponent->SetSkeletalMeshAsset(OtherMesh);
	OtherComponent->SetMorphTarget(AuthoredMorph, 1.0f);
	TestEqual(TEXT("No morph target is active before the refresh"), Component->ActiveMorphTargets.Num(), 0);

	EngineData.InitMorphTargetsAndRebuildRenderData();
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	TestEqual(TEXT("The morph target can be looked up"), Mesh->FindMorphTargetIndex(AuthoredMorph), 0);
	TestEqual(TEXT("The morph target is active on the component"), Component->ActiveMorphTargets.Num(), 1);
	TestEqual(TEXT("A component with another mesh isn't refreshed"), OtherComponent->ActiveMorphTargets.Num(), 0);

	// The rebuild would bring back a morph target that the source meshes still have. The LOD models keep it here.
	for (int32 LODIndex = 0; LODIndex < Mesh->GetLODNum(); ++LODIndex)
	{
		Mesh->ModifyMeshDescription(LODIndex);
		FMeshDescription* Description = Mesh->GetMeshDescription(LODIndex);
		if (!TestNotNull(TEXT("The LOD has a source mesh"), Description) || !Description)
		{
			return false;
		}
		FSkeletalMeshAttributes(*Description).UnregisterMorphTargetAttribute(AuthoredMorph);
		USkeletalMesh::FCommitMeshDescriptionParams Params;
		Params.bUpdateMorphTargets = false;
		Mesh->CommitMeshDescription(LODIndex, Params);
	}
	TestEqual(TEXT("The mesh still has the morph target"), Mesh->GetNumMorphTargets(), 1);

	EngineData.UnregisterAllMorphTarget();
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	TestEqual(TEXT("The mesh has no morph target"), Mesh->GetNumMorphTargets(), 0);
	TestEqual(TEXT("A removed morph target can't be looked up"), Mesh->FindMorphTargetIndex(AuthoredMorph), static_cast<int32>(INDEX_NONE));
	for (const FSkeletalMeshLODModel& Model : Mesh->GetImportedModel()->LODModels)
	{
		TestEqual(TEXT("The LOD has no morph target"), Model.MorphTargets.Num(), 0);
	}
	TestEqual(TEXT("No morph target is active on the component"), Component->ActiveMorphTargets.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReleaseSkinWeightProfilesTest, "System.Engine.SkeletalMeshBuildData.ReleaseSkinWeightProfiles", TestFlags)
bool FReleaseSkinWeightProfilesTest::RunTest(const FString& Parameters)
{
	// Without the CPU copy of the base weights, a buffer needs a readback from the GPU
	const FScopedCVar<int32> AllowCPU(TEXT("r.SkinWeightProfile.AllowCPU"), 1);
	const FScopedCVar<bool> OnRenderThread(TEXT("r.SkinnedMesh.SkinWeightProfilesOnRenderThread"), false);
	// These are set directly, because setting the console variables changes every loaded mesh
	const TGuardValue<int32> ModeGuard(GSkinWeightProfilesLoadByDefaultMode, -1);
	const TGuardValue<int32> AllowedLODGuard(GSkinWeightProfilesAllowedFromLOD, -1);

	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
	if (!TestNotNull(TEXT("The mesh has render data"), RenderData) || !RenderData)
	{
		return false;
	}

	FTestWorldWrapper World;
	if (!TestTrue(TEXT("The world is created"), World.CreateTestWorld(EWorldType::Game)))
	{
		return false;
	}
	AActor* Actor = World.GetTestWorld()->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("The actor is spawned"), Actor) || !Actor)
	{
		return false;
	}
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor);
	Component->SetSkeletalMeshAsset(Mesh);
	Component->RegisterComponent();

	// The component uses the buffers of a profile at once when they exist.
	const FSkinWeightProfileStack Stack(HeavyProfile);
	for (FSkeletalMeshLODRenderData& LOD : RenderData->LODRenderData)
	{
		TestNotNull(TEXT("The profile has a buffer"), LOD.GetSkinWeightProfileVertexBuffer(Stack));
	}
	TestTrue(TEXT("The component uses the profile"), Component->SetSkinWeightProfile(HeavyProfile) && Component->IsUsingSkinWeightProfile());

	Mesh->GetPartial<FSkeletalMeshEngineData>().ReleaseSkinWeightProfileResources();
	for (const FSkeletalMeshLODRenderData& LOD : RenderData->LODRenderData)
	{
		TestFalse(TEXT("The buffer is released"), LOD.SkinWeightProfilesData.ContainsOverrideBuffer(Stack));
		TestTrue(TEXT("The profile itself stays"), LOD.SkinWeightProfilesData.ContainsProfile(HeavyProfile));
	}
	TestFalse(TEXT("The component doesn't use the released buffer"), Component->IsUsingSkinWeightProfile());
	TestTrue(TEXT("The component asks for its profile again"), Component->IsSkinWeightProfilePending());

	Component->DestroyComponent();
	World.DestroyTestWorld(true);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModelSerializationTest, "System.Engine.SkeletalMeshBuildData.ModelSerialization", TestFlags)
bool FModelSerializationTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshModel& Model = *Mesh->GetImportedModel();

	// The model is the same after saving and loading it
	TArray<uint8> Saved;
	{
		FMemoryWriter Ar(Saved, /*bIsPersistent=*/ true);
		Model.Serialize(Ar, Mesh, {});
	}
	FSkeletalMeshModel Loaded;
	{
		FMemoryReader Ar(Saved, /*bIsPersistent=*/ true);
		Loaded.Serialize(Ar, Mesh, {});
		TestTrue(TEXT("Loading reads all that was saved"), !Ar.IsError() && Ar.AtEnd());
	}
	TestEqual(TEXT("The loaded model has the LODs"), Loaded.LODModels.Num(), 2);
	TArray<uint8> SavedAgain;
	{
		FMemoryWriter Ar(SavedAgain, /*bIsPersistent=*/ true);
		Loaded.Serialize(Ar, Mesh, {});
	}
	TestTrue(TEXT("The loaded model is saved as the same bytes"), SavedAgain == Saved);

	// The GUID of old content is in derived data keys. It is made from the path name with its terminating zero, the number of LODs and each LOD
	TArray<uint8> Hashed;
	{
		FMemoryWriter Ar(Hashed, /*bIsPersistent=*/ true);
		int32 NumLODs = Model.LODModels.Num();
		Ar << NumLODs;
		for (FSkeletalMeshLODModel& LODModel : Model.LODModels)
		{
			LODModel.Serialize(Ar, Mesh, /*bOwnerHasVertexColors=*/ true);
		}
	}
	const FString PathName = Mesh->GetPathName();
	FSHA1 Sha;
	Sha.Update(reinterpret_cast<const uint8*>(*PathName), (PathName.Len() + 1) * sizeof(TCHAR));
	Sha.Update(Hashed.GetData(), Hashed.Num());
	Sha.Final();
	uint32 Hash[5];
	Sha.GetHash(reinterpret_cast<uint8*>(Hash));
	Model.GenerateGUIDFromHash(Mesh);
	TestEqual(TEXT("The GUID"), Model.SkeletalMeshModelGUID, FGuid(Hash[0] ^ Hash[4], Hash[1], Hash[2], Hash[3]));
	TestTrue(TEXT("The GUID is a hash"), Model.bGuidIsHash);

	// Derived data has the wireframe of sections only if the mesh is built with it, whatever the version of the archive
	TArray<FSkelMeshSection>& Sections = Model.LODModels[0].Sections;
	Sections[0].WireframeBaseIndex = 12;
	Sections[0].NumWireLines = 34;
	TArray<uint8> SectionBytes[2];
	for (const bool bHasWireframe : { false, true })
	{
		TArray<uint8>& Bytes = SectionBytes[bHasWireframe ? 1 : 0];
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/ true);
		FSkelMeshSection::SerializeDerivedData(Writer, Sections, bHasWireframe);

		TArray<FSkelMeshSection> LoadedSections;
		LoadedSections.SetNum(5);
		FMemoryReader Reader(Bytes, /*bIsPersistent=*/ true);
		FSkelMeshSection::SerializeDerivedData(Reader, LoadedSections, bHasWireframe);
		TestTrue(TEXT("Loading reads all sections"), !Reader.IsError() && Reader.AtEnd());
		if (TestEqual(TEXT("Number of loaded sections"), LoadedSections.Num(), 2))
		{
			TestEqual(TEXT("The first wireframe index"), LoadedSections[0].WireframeBaseIndex, bHasWireframe ? 12u : 0u);
			TestEqual(TEXT("The number of wireframe lines"), LoadedSections[0].NumWireLines, bHasWireframe ? 34u : 0u);
			TestEqual(TEXT("The number of vertices"), LoadedSections[1].SoftVertices.Num(), Sections[1].SoftVertices.Num());
		}
	}
	TestEqual(TEXT("The wireframe is two numbers for each section"), SectionBytes[1].Num() - SectionBytes[0].Num(), static_cast<int32>(2 * 2 * sizeof(uint32)));

	// Derived data with the wireframe has the format of a saved array of sections
	TArray<uint8> ArrayBytes;
	{
		FMemoryWriter Ar(ArrayBytes, /*bIsPersistent=*/ true);
		Ar << Sections;
	}
	TestTrue(TEXT("The sections are saved as the same bytes"), ArrayBytes == SectionBytes[1]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacyReductionDataTest, "System.Engine.SkeletalMeshBuildData.LegacyReductionData", TestFlags)
bool FLegacyReductionDataTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}

	// Only the counts are used. Vertices would be written in the current format
	const auto SetCounts = [](FSkeletalMeshLODModel& LODModel, int32 NumVertices, uint32 NumTriangles)
	{
		FSkelMeshSection& Section = LODModel.Sections.AddDefaulted_GetRef();
		Section.NumVertices = NumVertices;
		Section.NumTriangles = NumTriangles;
		LODModel.bIsBuildDataAvailable = true;
	};
	FSkeletalMeshModel Model;
	Model.LODModels.Add(new FSkeletalMeshLODModel());
	Model.LODModels.Add(new FSkeletalMeshLODModel());
	SetCounts(Model.LODModels[0], 30, 10);
	SetCounts(Model.LODModels[1], 15, 5);
	FSkeletalMeshLODModel SourceModel;
	SetCounts(SourceModel, 300, 100);

	// Old versions saved the data that a LOD was reduced from. Now its vertex and triangle counts are saved
	class FOldVersionWriter : public FMemoryWriter
	{
	public:
		explicit FOldVersionWriter(TArray<uint8>& Bytes) : FMemoryWriter(Bytes, /*bIsPersistent=*/ true)
		{
			FCustomVersionContainer Versions = FCurrentCustomVersions::GetAll();
			Versions.SetVersion(FUE5MainStreamObjectVersion::GUID, FUE5MainStreamObjectVersion::ConvertReductionBaseSkeletalMeshBulkDataToInlineReductionCacheData - 1, TEXT("Old"));
			SetCustomVersions(Versions);
		}
		virtual void UsingCustomVersion(const FGuid&) override {}
	};
	TArray<uint8> Saved;
	FOldVersionWriter Writer(Saved);
	{
		FStripDataFlags StripFlags(Writer);
		int32 NumLODs = Model.LODModels.Num();
		Writer << NumLODs;
		for (FSkeletalMeshLODModel& LODModel : Model.LODModels)
		{
			LODModel.Serialize(Writer, Mesh, /*bOwnerHasVertexColors=*/ false);
		}
		Writer << Model.SkeletalMeshModelGUID;
		Writer << Model.bGuidIsHash;

		TArray<uint8> SourceBytes;
		{
			FOldVersionWriter SourceWriter(SourceBytes);
			int32 Version = 0;
			int32 LicenseeVersion = 0;
			TMap<FString, TArray<FMorphTargetDelta>> NoMorphTargets;
			SourceWriter << Version << LicenseeVersion;
			SourceModel.Serialize(SourceWriter, Mesh, /*bOwnerHasVertexColors=*/ false);
			SourceWriter << NoMorphTargets;
		}
		FReductionBaseSkeletalMeshBulkData SourceData[2];
		TArray<FReductionBaseSkeletalMeshBulkData*> SourceDataOfLODs;
		for (FReductionBaseSkeletalMeshBulkData& Data : SourceData)
		{
			Data.BulkData.Lock(LOCK_READ_WRITE);
			FMemory::Memcpy(Data.BulkData.Realloc(SourceBytes.Num()), SourceBytes.GetData(), SourceBytes.Num());
			Data.BulkData.Unlock();
			SourceDataOfLODs.Add(&Data);
		}
		FReductionBaseSkeletalMeshBulkData::Serialize(Writer, SourceDataOfLODs, Mesh, /*bOwnerHasVertexColors=*/ false);
	}

	// A LOD that was simplified gets the counts of its source, others get their own
	const auto TestCounts = [this, &Saved, &Writer, &Model, &SourceModel, Mesh](const TArray<bool>& HasLODBeenSimplified, const TCHAR* What)
	{
		FSkeletalMeshModel Loaded;
		FMemoryReader Reader(Saved, /*bIsPersistent=*/ true);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		FSkeletalMeshModelLegacyLoadInputs Inputs;
		Inputs.HasLODBeenSimplified = HasLODBeenSimplified;
		Loaded.Serialize(Reader, Mesh, Inputs);
		TestTrue(FString::Printf(TEXT("%s: loading reads all that was saved"), What), !Reader.IsError() && Reader.AtEnd());
		if (TestEqual(FString::Printf(TEXT("%s: number of counts"), What), Loaded.InlineReductionCacheDatas.Num(), 2))
		{
			for (int32 LODIndex = 0; LODIndex < 2; ++LODIndex)
			{
				const bool bSimplified = !HasLODBeenSimplified.IsValidIndex(LODIndex) || HasLODBeenSimplified[LODIndex];
				FInlineReductionCacheData Expected;
				Expected.SetCacheGeometryInfo(bSimplified ? SourceModel : Model.LODModels[LODIndex]);
				TestEqual(FString::Printf(TEXT("%s: vertices of LOD %d"), What, LODIndex), Loaded.InlineReductionCacheDatas[LODIndex].CacheLODVertexCount, Expected.CacheLODVertexCount);
				TestEqual(FString::Printf(TEXT("%s: triangles of LOD %d"), What, LODIndex), Loaded.InlineReductionCacheDatas[LODIndex].CacheLODTriCount, Expected.CacheLODTriCount);
			}
		}
		Loaded.EmptyOriginalReductionSourceMeshData();
	};
	TestCounts({ true, false }, TEXT("LOD 0 simplified"));
	TestCounts({ false }, TEXT("LOD 1 without info"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacyVertexBufferTest, "System.Engine.SkeletalMeshBuildData.LegacyVertexBuffer", TestFlags)
bool FLegacyVertexBufferTest::RunTest(const FString& Parameters)
{
	// Old versions saved the GPU skin vertices in the LOD model. Loading must read past them
	class FOldVersionWriter : public FMemoryWriter
	{
	public:
		FOldVersionWriter(TArray<uint8>& Bytes, int32 SkeletalMeshVersion) : FMemoryWriter(Bytes, /*bIsPersistent=*/ true)
		{
			FCustomVersionContainer Versions = FCurrentCustomVersions::GetAll();
			Versions.SetVersion(FSkeletalMeshCustomVersion::GUID, SkeletalMeshVersion, TEXT("Old"));
			SetCustomVersions(Versions);
		}
		virtual void UsingCustomVersion(const FGuid&) override {}
	};

	const auto TestVersion = [this](int32 Version, bool bFullPrecisionUVs, bool bStripVertices, TOptional<int32> BrokenVertexCount = {})
	{
		const FString What = FString::Printf(TEXT("Version %d, full precision %d, stripped %d, broken count %d"), Version, bFullPrecisionUVs, bStripVertices, BrokenVertexCount.Get(0));
		TArray<uint8> Saved;
		FOldVersionWriter Writer(Saved, Version);

		int32 Empty = 0;
		uint8 IndexSize = sizeof(uint16);
		int32 IndexElementSize = sizeof(uint16);
		uint32 NumVertices = 3;
		uint32 NumTexCoords = 2;
		FString BulkDataID(TEXT("ID"));
		bool bIsBuildDataAvailable = true;
		bool bIsBulkDataEmpty = true;
		int32 MaxImportVertex = 7;
		{
			FStripDataFlags ModelStripFlags(Writer);
			Writer << Empty; // Sections
			Writer << Empty; // User section data
			Writer << IndexSize << IndexElementSize << Empty; // Index buffer
			Writer << Empty; // Active bones
			Writer << Empty; // Imported mesh infos
			Writer << Empty; // Legacy size
			Writer << NumVertices;
			Writer << Empty; // Required bones
			Writer << Empty; // Raw point indices
			Writer << BulkDataID << bIsBuildDataAvailable << bIsBulkDataEmpty;
			Writer << Empty; // Mesh to import vertex map
			Writer << MaxImportVertex;
			Writer << NumTexCoords;
		}
		{
			// The format of FStripDataFlags, which only takes flags from the caller when cooking
			uint8 GlobalStripFlags = bStripVertices ? static_cast<uint8>(FStripDataFlags::EStrippedData::AudioVisual) : 0;
			uint8 ClassStripFlags = 0;
			Writer << GlobalStripFlags << ClassStripFlags;
			Writer << NumTexCoords << bFullPrecisionUVs;
			if (Version < FSkeletalMeshCustomVersion::UseSeparateSkinWeightBuffer)
			{
				bool bExtraBoneInfluences = true;
				Writer << bExtraBoneInfluences;
			}
			FVector MeshExtension(1.0);
			FVector MeshOrigin(2.0);
			Writer << MeshExtension << MeshOrigin;

			const auto WriteVertices = [&Writer, NumVertices]<typename VertexType>(VertexType Vertex)
			{
				Vertex.Position = FVector3f(1.0f, 2.0f, 3.0f);
				TArray<VertexType> Vertices;
				Vertices.Init(Vertex, NumVertices);
				Vertices.BulkSerialize(Writer);
			};
			if (BrokenVertexCount)
			{
				int32 VertexSize = sizeof(TGPUSkinVertexFloat16Uvs<2>);
				Writer << VertexSize << *BrokenVertexCount;
			}
			else if (!bStripVertices && bFullPrecisionUVs)
			{
				WriteVertices(TGPUSkinVertexFloat32Uvs<2>{});
			}
			else if (!bStripVertices)
			{
				WriteVertices(TGPUSkinVertexFloat16Uvs<2>{});
			}
		}
		if (Version >= FSkeletalMeshCustomVersion::UseSeparateSkinWeightBuffer)
		{
			FSkinWeightVertexBuffer SkinWeights;
			Writer << SkinWeights;
		}
		Writer << IndexSize << IndexElementSize << Empty; // Adjacency index buffer
		Writer << Empty; // Morph targets
		int32 Marker = 0x12345678;
		Writer << Marker;

		FSkeletalMeshLODModel Loaded;
		FMemoryReader Reader(Saved, /*bIsPersistent=*/ true);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		Loaded.Serialize(Reader, GetTransientPackage(), /*bOwnerHasVertexColors=*/ false);
		if (BrokenVertexCount)
		{
			TestTrue(What + TEXT(": loading gives an error"), Reader.IsError());
			return;
		}
		int32 LoadedMarker = 0;
		Reader << LoadedMarker;
		TestEqual(What + TEXT(": the data after the model"), LoadedMarker, Marker);
		TestTrue(What + TEXT(": loading reads all that was saved"), !Reader.IsError() && Reader.AtEnd());
		TestEqual(What + TEXT(": number of vertices"), Loaded.NumVertices, NumVertices);
		TestEqual(What + TEXT(": number of texture coordinates"), Loaded.NumTexCoords, NumTexCoords);
		TestEqual(What + TEXT(": highest imported vertex"), Loaded.MaxImportVertex, MaxImportVertex);
	};
	for (const int32 Version : { FSkeletalMeshCustomVersion::UseSharedColorBufferFormat, FSkeletalMeshCustomVersion::RemoveSourceData })
	{
		TestVersion(Version, /*bFullPrecisionUVs=*/ false, /*bStripVertices=*/ false);
		TestVersion(Version, /*bFullPrecisionUVs=*/ true, /*bStripVertices=*/ false);
		TestVersion(Version, /*bFullPrecisionUVs=*/ false, /*bStripVertices=*/ true);
	}

	AddExpectedError(TEXT("The legacy vertex buffer in .* is invalid"), EAutomationExpectedErrorFlags::Contains, 1);
	TestVersion(FSkeletalMeshCustomVersion::RemoveSourceData, /*bFullPrecisionUVs=*/ false, /*bStripVertices=*/ false, /*BrokenVertexCount=*/ -1);
	// More vertices than there is data
	TestVersion(FSkeletalMeshCustomVersion::RemoveSourceData, /*bFullPrecisionUVs=*/ false, /*bStripVertices=*/ false, /*BrokenVertexCount=*/ MAX_int32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshDescriptionFromLODModelTest, "System.Engine.SkeletalMeshBuildData.MeshDescriptionFromLODModel", TestFlags)
bool FMeshDescriptionFromLODModelTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}

	TArray<FSoftSkinVertex>& SoftVertices = Mesh->GetImportedModel()->LODModels[1].Sections[1].SoftVertices;
	if (!TestFalse(TEXT("The section has no vertices"), SoftVertices.IsEmpty()))
	{
		return false;
	}
	SoftVertices[0].Color = FColor::Red;
	for (const bool bHasVertexColors : { false, true })
	{
		Mesh->SetHasVertexColors(bHasVertexColors);

		FMeshDescription Description;
		Mesh->GetPartial<FSkeletalMeshBuildData>().GetMeshDescriptionFromLODModel(1, Description);
		const FSkeletalMeshConstAttributes Attributes(Description);
		TestEqual(TEXT("Number of triangles"), Description.Triangles().Num(), 2);
		TestTrue(TEXT("The morph target"), Attributes.GetMorphTargetNames().Contains(AuthoredMorph));
		TestTrue(TEXT("The skin weight profile"), Attributes.GetSkinWeightProfileNames().Contains(HeavyProfile));

		if (TestEqual(TEXT("Number of bones"), Attributes.GetNumBones(), 1))
		{
			TestEqual(TEXT("The bone's name"), Attributes.GetBoneNames().Get(FBoneID(0)), FName("Root"));
		}

		TArray<FName> SlotNames;
		for (const FPolygonGroupID PolygonGroup : Description.PolygonGroups().GetElementIDs())
		{
			SlotNames.Add(Attributes.GetPolygonGroupMaterialSlotNames().Get(PolygonGroup));
		}
		TestTrue(TEXT("The material slots"), SlotNames == TArray<FName>({ FName("Slot0"), FName("Slot1") }));

		bool bHasRed = false;
		for (const FVertexInstanceID Instance : Description.VertexInstances().GetElementIDs())
		{
			bHasRed |= Attributes.GetVertexInstanceColors().Get(Instance) == FVector4f(1.0f, 0.0f, 0.0f, 1.0f);
		}
		TestEqual(TEXT("The vertex color is there if the mesh has vertex colors"), bHasRed, bHasVertexColors);
	}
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
	// The clothing types are in modules above this one
	const UClass* ClothingType = FindObject<UClass>(nullptr, TEXT("/Script/ClothingSystemRuntimeCommon.ClothingAssetCommon"));
	const FStructProperty* ClothingGuidProperty = ClothingType ? FindFProperty<FStructProperty>(ClothingType, TEXT("AssetGuid")) : nullptr;
	if (!TestNotNull(TEXT("The clothing type has a GUID"), ClothingGuidProperty) || !ClothingGuidProperty)
	{
		return false;
	}
	UClothingAssetBase* Clothing = NewObject<UClothingAssetBase>(OldMesh, ClothingType);
	*ClothingGuidProperty->ContainerPtrToValuePtr<FGuid>(Clothing) = ClothingGuid;
	OldMesh->GetPartial<FSkeletalMeshEngineData>().SetMeshClothingAssets({ nullptr, Clothing });

	OldMesh->GetPartial<FSkeletalMeshBuildData>().RemoveLegacyClothingSections();
	const FSkeletalMeshLODModel& OldModel = OldMesh->GetImportedModel()->LODModels[0];
	if (!TestEqual(TEXT("The copy is removed"), OldModel.Sections.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The copy's vertices are removed"), static_cast<int32>(OldModel.NumVertices), 3);
	TestEqual(TEXT("The copy's indices are removed"), OldModel.IndexBuffer.Num(), 3);
	TestTrue(TEXT("The original section has the clothing"), OldModel.Sections[0].HasClothingData() && OldModel.Sections[0].ClothingData.AssetGuid == ClothingGuid);
	TestEqual(TEXT("The original section refers to the clothing asset"), static_cast<int32>(OldModel.Sections[0].CorrespondClothAssetIndex), 1);
	TestEqual(TEXT("The original section has the copy's bones"), OldModel.Sections[0].BoneMap.Num(), 1);
	TestFalse(TEXT("The original section isn't a legacy one any more"), OldModel.Sections[0].bLegacyClothingSection_DEPRECATED);
	TestTrue(TEXT("The user data of the original section has the clothing"), OldModel.UserSectionsData.FindChecked(0).ClothingData.AssetGuid == ClothingGuid);

	USkeletalMesh* NewMesh = MakeLegacyMesh(GetTransientPackage());
	NewMesh->GetPartial<FSkeletalMeshBuildData>().RemoveLegacyClothingSections();
	TestEqual(TEXT("A mesh with the current version doesn't change"), NewMesh->GetImportedModel()->LODModels[0].Sections.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDerivedDataKeyTest, "System.Engine.SkeletalMeshBuildData.DerivedDataKey", TestFlags)
bool FDerivedDataKeyTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshBuildData& BuildData = Mesh->GetPartial<FSkeletalMeshBuildData>();
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	const int32 DirectConversionOverride = USkeletalMesh::GetDirectConversionOverride();

	const FString Key = BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride);
	TestFalse(TEXT("The key isn't empty"), Key.IsEmpty());
	TestEqual(TEXT("The key doesn't change by building it"), BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride), Key);
	TestEqual(TEXT("The mesh has the same key"), Mesh->BuildDerivedDataKey(Platform), Key);

	// Builds on other threads read the project's setting
	FAssetCompilingManager::Get().FinishAllCompilation();
	URendererSettings* RendererSettings = GetMutableDefault<URendererSettings>();
	{
		const int32 CurrentLimit = RendererSettings->DefaultBoneInfluenceLimit.GetValueForPlatform(*Platform->IniPlatformName());
		const TGuardValue<FPerPlatformInt> Guard(RendererSettings->DefaultBoneInfluenceLimit, FPerPlatformInt(CurrentLimit == 7 ? 6 : 7));
		TestNotEqual(TEXT("The project's bone influence limit is in the key"), BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride), Key);
	}
	{
		// Both are below what the two skinning console variables limit the key to
		const int32 CurrentMax = RendererSettings->MaxSkinBones.GetValueForPlatform(*Platform->IniPlatformName());
		const TGuardValue<FPerPlatformInt> Guard(RendererSettings->MaxSkinBones, FPerPlatformInt(CurrentMax == 20 ? 21 : 20));
		TestNotEqual(TEXT("The project's maximum number of bones is in the key"), BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride), Key);
	}
	TestEqual(TEXT("The key is back after the project's settings are"), BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride), Key);

	FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(1);
	if (!TestNotNull(TEXT("LOD 1 has settings"), LODInfo))
	{
		return false;
	}
	LODInfo->BuildSettings.bUseFullPrecisionUVs = !LODInfo->BuildSettings.bUseFullPrecisionUVs;
	TestNotEqual(TEXT("The build settings of each LOD are in the key"), BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride), Key);
	LODInfo->BuildSettings.bUseFullPrecisionUVs = !LODInfo->BuildSettings.bUseFullPrecisionUVs;
	TestEqual(TEXT("The key is back after the LOD's setting is"), BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride), Key);

	BuildData.InvalidateImportedModel();
	TestNotEqual(TEXT("A new id of the imported model changes the key"), BuildData.BuildDerivedDataKey(Platform, DirectConversionOverride), Key);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectSettingsTest, "System.Engine.SkeletalMeshBuildData.ProjectSettings", TestFlags)
bool FProjectSettingsTest::RunTest(const FString& Parameters)
{
	const ITargetPlatform* StreamingPlatform = nullptr;
	for (const ITargetPlatform* Platform : GetTargetPlatformManagerRef().GetTargetPlatforms())
	{
		if (Platform->SupportsFeature(ETargetPlatformFeatures::MeshLODStreaming) && !Platform->HasEditorOnlyData())
		{
			StreamingPlatform = Platform;
			break;
		}
	}
	if (!TestNotNull(TEXT("There is a platform that streams mesh LODs"), StreamingPlatform))
	{
		return false;
	}

	// Builds on other threads read the settings
	FAssetCompilingManager::Get().FinishAllCompilation();
	const FScopedCVar<int32> MeshStreaming(TEXT("r.MeshStreaming"), 1);
	URendererSettings* Settings = GetMutableDefault<URendererSettings>();
	const TGuardValue<FPerPlatformInt> LimitGuard(Settings->DefaultBoneInfluenceLimit, FPerPlatformInt(5));
	const TGuardValue<FPerPlatformBool> StreamGuard(Settings->bStreamSkeletalMeshLODs, FPerPlatformBool(false));
	const TGuardValue<FPerPlatformBool> DiscardGuard(Settings->bDiscardSkeletalMeshOptionalLODs, FPerPlatformBool(false));

	// The project's settings are those of the default object, not of any other that is created
	URendererSettings* OtherSettings = NewObject<URendererSettings>(GetTransientPackage(), NAME_None, RF_Transient);
	OtherSettings->DefaultBoneInfluenceLimit = FPerPlatformInt(7);
	OtherSettings->bStreamSkeletalMeshLODs = FPerPlatformBool(true);
	OtherSettings->bDiscardSkeletalMeshOptionalLODs = FPerPlatformBool(true);

	TestEqual(TEXT("A mesh without a bone influence limit has the project's"), FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(0, StreamingPlatform), 5);
	TestEqual(TEXT("A mesh's own bone influence limit comes first"), FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(3, StreamingPlatform), 3);

	// The two settings have different values each time, so that reading one for the other fails
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	TestFalse(TEXT("The mesh leaves LOD streaming to the project"), Mesh->GetOverrideLODStreamingSettings());
	TestFalse(TEXT("LODs aren't streamed when neither setting is on"), Mesh->GetEnableLODStreaming(StreamingPlatform));
	TestEqual(TEXT("Optional LODs are kept when neither setting is on"), Mesh->GetMaxNumOptionalLODs(StreamingPlatform), static_cast<int32>(MAX_MESH_LOD_COUNT));

	Settings->bStreamSkeletalMeshLODs = FPerPlatformBool(true);
	TestTrue(TEXT("LODs are streamed when the project streams them"), Mesh->GetEnableLODStreaming(StreamingPlatform));
	TestEqual(TEXT("Optional LODs are kept when LODs are streamed"), Mesh->GetMaxNumOptionalLODs(StreamingPlatform), static_cast<int32>(MAX_MESH_LOD_COUNT));

	Settings->bStreamSkeletalMeshLODs = FPerPlatformBool(false);
	Settings->bDiscardSkeletalMeshOptionalLODs = FPerPlatformBool(true);
	TestFalse(TEXT("LODs aren't streamed when optional LODs are discarded"), Mesh->GetEnableLODStreaming(StreamingPlatform));
	TestEqual(TEXT("Optional LODs are discarded when the project discards them"), Mesh->GetMaxNumOptionalLODs(StreamingPlatform), 0);

	// A platform's own value wins over the default
	Settings->bStreamSkeletalMeshLODs.PerPlatform.Add(*StreamingPlatform->IniPlatformName(), true);
	TestTrue(TEXT("The value for the platform is read"), Mesh->GetEnableLODStreaming(StreamingPlatform));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDuplicateTest, "System.Engine.SkeletalMeshBuildData.Duplicate", TestFlags)
bool FDuplicateTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}

	// A duplicate is serialized from the mesh, so it only has the same model if the model is read where it was written
	USkeletalMesh* Copy = DuplicateObject<USkeletalMesh>(Mesh, GetTransientPackage());
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Copy });
	const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
	const FSkeletalMeshModel* CopyModel = Copy->GetImportedModel();
	TestTrue(TEXT("The copy has its own model"), CopyModel != nullptr && CopyModel != Model);
	if (!CopyModel || !TestEqual(TEXT("Number of LODs"), CopyModel->LODModels.Num(), Model->LODModels.Num()))
	{
		return false;
	}
	for (int32 LODIndex = 0; LODIndex < Model->LODModels.Num(); ++LODIndex)
	{
		const FSkeletalMeshLODModel& LODModel = Model->LODModels[LODIndex];
		const FSkeletalMeshLODModel& CopyLODModel = CopyModel->LODModels[LODIndex];
		TestEqual(TEXT("Number of sections"), CopyLODModel.Sections.Num(), LODModel.Sections.Num());
		TestTrue(TEXT("The vertices"), CopyLODModel.NumVertices == LODModel.NumVertices && CopyLODModel.MaxImportVertex == LODModel.MaxImportVertex);
		TestTrue(TEXT("The indices"), CopyLODModel.IndexBuffer == LODModel.IndexBuffer);
		TestTrue(TEXT("The morph target"), CopyLODModel.MorphTargets.Contains(AuthoredMorph));
	}
	TestEqual(TEXT("Number of imported vertices"), Copy->GetPartial<FSkeletalMeshBuildData>().GetNumImportedVertices(), Mesh->GetPartial<FSkeletalMeshBuildData>().GetNumImportedVertices());

	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	TestEqual(TEXT("The copy has the same key"), Copy->BuildDerivedDataKey(Platform), Mesh->BuildDerivedDataKey(Platform));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClassSchemaTest, "System.Engine.SkeletalMeshBuildData.ClassSchema", TestFlags)
bool FClassSchemaTest::RunTest(const FString& Parameters)
{
	// A class that leaves the build's versions out doesn't cook its meshes again when they change, and one that adds more cooks them all again.
	// What the build adds isn't checked, as it changes with each version.
	FBlake3 MeshHasher;
	FAppendToClassSchemaContext MeshContext(&MeshHasher);
	USkeletalMesh::AppendToClassSchema(MeshContext);

	FBlake3 ExpectedHasher;
	FAppendToClassSchemaContext ExpectedContext(&ExpectedHasher);
	USkinnedAsset::AppendToClassSchema(ExpectedContext);
	const FBlake3Hash BaseHash = ExpectedHasher.Finalize();
	FSkeletalMeshBuildData::AppendToClassSchema(ExpectedContext);

	const FBlake3Hash MeshHash = MeshHasher.Finalize();
	TestTrue(TEXT("The class adds the build's versions to its schema"), MeshHash != BaseHash);
	TestTrue(TEXT("Nothing else adds to it"), MeshHash == ExpectedHasher.Finalize());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNewMeshTest, "System.Engine.SkeletalMeshBuildData.NewMesh", TestFlags)
bool FNewMeshTest::RunTest(const FString& Parameters)
{
	const USkeletalMesh* NewMesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	const FSkeletalMeshModel* NewModel = NewMesh->GetImportedModel();
	TestTrue(TEXT("A new mesh has an imported model without LODs"), NewModel != nullptr && NewModel->LODModels.IsEmpty());
	TestEqual(TEXT("A new mesh has no imported vertices"), NewMesh->GetPartial<FSkeletalMeshBuildData>().GetNumImportedVertices(), 0);
	TestFalse(TEXT("A new mesh isn't built"), NewMesh->IsInitialBuildDone());

	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	TestTrue(TEXT("A mesh is built after its first build"), Mesh->IsInitialBuildDone());
	TestEqual(TEXT("Number of imported vertices"), Mesh->GetPartial<FSkeletalMeshBuildData>().GetNumImportedVertices(), 6);

	const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
	TestEqual(TEXT("The build makes room for what the reduction of each LOD keeps"), Model->InlineReductionCacheDatas.Num(), 2);
	Mesh->SetNumSourceModels(1);
	TestEqual(TEXT("Removing an LOD removes what its reduction kept"), Model->InlineReductionCacheDatas.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReductionTest, "System.Engine.SkeletalMeshBuildData.Reduction", TestFlags)
bool FReductionTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshBuildData& BuildData = Mesh->GetPartial<FSkeletalMeshBuildData>();
	FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(1);
	if (!TestNotNull(TEXT("LOD 1 has settings"), LODInfo))
	{
		return false;
	}

	const bool bHasReduction = FModuleManager::Get().LoadModuleChecked<IMeshReductionManagerModule>("MeshReductionInterface").GetSkeletalMeshReductionInterface() != nullptr;
	TestFalse(TEXT("An LOD with all its triangles isn't reduced"), BuildData.IsReductionActive(1));
	LODInfo->ReductionSettings.NumOfTrianglesPercentage = 0.5f;
	TestEqual(TEXT("An LOD with half its triangles is reduced, if the project has mesh reduction"), BuildData.IsReductionActive(1), bHasReduction);
	TestFalse(TEXT("The setting of an LOD doesn't reduce another one"), BuildData.IsReductionActive(0));
	TestFalse(TEXT("An LOD that isn't there isn't reduced"), BuildData.IsReductionActive(5));

	FMeshNaniteSettings NaniteSettings = Mesh->GetNaniteSettings();
	NaniteSettings.bEnabled = true;
	NaniteSettings.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
	NaniteSettings.FallbackPercentTriangles = 0.5f;
	Mesh->SetNaniteSettings(NaniteSettings);
	TestFalse(TEXT("A mesh with morph targets keeps its LOD 0"), BuildData.IsNaniteFallbackPotentiallyReduced());

	Mesh->SetMorphTargetNames({});
	TestTrue(TEXT("Without them, Nanite may replace it"), BuildData.IsNaniteFallbackPotentiallyReduced());
	NaniteSettings.FallbackPercentTriangles = 1.0f;
	Mesh->SetNaniteSettings(NaniteSettings);
	TestFalse(TEXT("A fallback with all the triangles isn't reduced"), BuildData.IsNaniteFallbackPotentiallyReduced());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoneInfluenceWarningTest, "System.Engine.SkeletalMeshBuildData.BoneInfluenceWarning", TestFlags)
bool FBoneInfluenceWarningTest::RunTest(const FString& Parameters)
{
	const ITargetPlatform* MobilePlatform = nullptr;
	for (const ITargetPlatform* Platform : GetTargetPlatformManagerRef().GetTargetPlatforms())
	{
		if (Platform->SupportsFeature(ETargetPlatformFeatures::MobileRendering))
		{
			MobilePlatform = Platform;
			break;
		}
	}
	if (!MobilePlatform)
	{
		AddInfo(TEXT("Skipped: no target platform here has mobile rendering"));
		return true;
	}

	constexpr bool bWithMorphTarget = false;
	USkeletalMesh* Mesh = MakeCheckedMesh(*this, bWithMorphTarget);
	if (!Mesh)
	{
		return false;
	}

	// A build for the platform replaces the sections of the imported model, so they are changed after it
	TestTrue(TEXT("The platform's data is there"), Mesh->IsCachedCookedPlatformDataLoaded(MobilePlatform));
	TArray<FSkelMeshSection>& Sections = Mesh->GetImportedModel()->LODModels[0].Sections;
	if (!TestFalse(TEXT("The mesh has a section"), Sections.IsEmpty()))
	{
		return false;
	}

	// Catches: no warning over the limit, or one at the limit, which would be the second
	AddExpectedMessagePlain(TEXT("has more than 12 max bone influences"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Sections[0].MaxBoneInfluences = 12;
	Mesh->IsCachedCookedPlatformDataLoaded(MobilePlatform);
	Sections[0].MaxBoneInfluences = 13;
	Mesh->IsCachedCookedPlatformDataLoaded(MobilePlatform);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlatformRenderDataTest, "System.Engine.SkeletalMeshBuildData.PlatformRenderData", TestFlags)
bool FPlatformRenderDataTest::RunTest(const FString& Parameters)
{
	// Morph targets can need other data for the running platform than the mesh renders with, so this mesh has none
	constexpr bool bWithMorphTarget = false;
	USkeletalMesh* Mesh = MakeCheckedMesh(*this, bWithMorphTarget);
	if (!Mesh)
	{
		return false;
	}
	ITargetPlatformManagerModule& PlatformManager = GetTargetPlatformManagerRef();
	const ITargetPlatform* RunningPlatform = PlatformManager.GetRunningTargetPlatform();
	const ITargetPlatform* CookPlatform = nullptr;
	for (const ITargetPlatform* Platform : PlatformManager.GetTargetPlatforms())
	{
		if (Platform != RunningPlatform && Platform->IniPlatformName() == RunningPlatform->IniPlatformName() && Platform->RequiresCookedData() && !Platform->IsServerOnly())
		{
			CookPlatform = Platform;
			break;
		}
	}
	if (!TestNotNull(TEXT("There is a cook platform"), CookPlatform))
	{
		return false;
	}

	FSkeletalMeshRenderData& RenderData = *Mesh->GetResourceForRendering();
	const bool bPlatformsShareData = Mesh->BuildDerivedDataKey(CookPlatform) == Mesh->BuildDerivedDataKey(RunningPlatform);
	TestTrue(TEXT("The cook platform's data is there once the cook asks for it"), Mesh->IsCachedCookedPlatformDataLoaded(CookPlatform));
	TestEqual(TEXT("It is next to the running platform's data, unless it is the same"), RenderData.NextCachedRenderData.IsValid(), !bPlatformsShareData);
	if (!RenderData.NextCachedRenderData)
	{
		RenderData.NextCachedRenderData = MakeUnique<FSkeletalMeshRenderData>();
	}
	Mesh->ClearAllCachedCookedPlatformData();
	TestFalse(TEXT("The data of the other platforms is gone after the cook"), RenderData.NextCachedRenderData.IsValid());
	TestEqual(TEXT("The mesh still has the data it renders with"), RenderData.LODRenderData.Num(), 2);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FScopedSkeletalMeshRenderData ScopedData(Mesh);
	{
		// Without this scope, the game thread would wait for its own lock
		const FSkinnedAssetAsyncBuildScope AsyncBuildScope(Mesh);
		FSkeletalMeshBuildData::GetPlatformSkeletalMeshRenderData(RunningPlatform, ScopedData);
		TestEqual(TEXT("The mesh renders with the data of the running platform's key"), Mesh->GetResourceForRendering()->DerivedDataKey, Mesh->BuildDerivedDataKey(RunningPlatform));
		TestTrue(TEXT("The running platform has the data the mesh renders with"), ScopedData.GetData() != nullptr && ScopedData.GetData() == Mesh->GetResourceForRendering());

		FSkeletalMeshBuildData::GetPlatformSkeletalMeshRenderData(CookPlatform, ScopedData);
		const FSkeletalMeshRenderData* CookData = ScopedData.GetData();
		if (TestNotNull(TEXT("The cook platform has data"), CookData))
		{
			TestEqual(TEXT("Number of LODs for the cook platform"), CookData->LODRenderData.Num(), 2);
		}

		FSkeletalMeshBuildData::GetPlatformSkeletalMeshRenderData(CookPlatform, ScopedData);
		TestTrue(TEXT("The data of the cook platform is kept"), ScopedData.GetData() == CookData);
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNoBuildCodeTest, "System.Engine.SkeletalMeshBuildData.NoBuildCode", TestFlags)
bool FNoBuildCodeTest::RunTest(const FString& Parameters)
{
	// The base class itself has no partial that overrides the functions
	FSkinnedAssetBuildFunctions& Functions = GetMutableDefault<USkinnedAsset>()->GetPartial<FSkinnedAssetBuildFunctions>();
	AddExpectedErrorPlain(TEXT("can't be loaded or saved with its editor data"), EAutomationExpectedErrorFlags::Contains, 2);

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Functions.SerializeImportedModel(Writer);
	TestTrue(TEXT("Saving without the imported model is an error"), Writer.IsError());

	Bytes.AddZeroed(16);
	FMemoryReader Reader(Bytes);
	Functions.SerializeImportedModel(Reader);
	TestTrue(TEXT("Loading without the imported model is an error"), Reader.IsError());

	TestFalse(TEXT("The asset isn't built"), Functions.IsInitialBuildDone());

	// Each of these reports what is missing and leaves the asset without it
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	AddExpectedErrorPlain(TEXT("has no derived data key"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("The asset has no key"), Functions.BuildDerivedDataKey(Platform, USkeletalMesh::GetDirectConversionOverride()).IsEmpty());

	AddExpectedErrorPlain(TEXT("gets no render data"), EAutomationExpectedErrorFlags::Contains, 1);
	FSkinnedAssetCompilationContext Context;
	Functions.CacheDerivedData(Context);

	AddExpectedErrorPlain(TEXT("has no render data for the platform"), EAutomationExpectedErrorFlags::Contains, 1);
	constexpr bool bIsSerializeSaving = false;
	TestNull(TEXT("The platform has no render data"), Functions.GetPlatformRenderData(Platform, bIsSerializeSaving));

	AddExpectedErrorPlain(TEXT("can't be loaded with its editor data"), EAutomationExpectedErrorFlags::Contains, 1);
	FMemoryReader LegacyReader(Bytes);
	Functions.SkipLegacySourceModel(LegacyReader);
	TestTrue(TEXT("Loading an old asset without its source model is an error"), LegacyReader.IsError());

	AddExpectedErrorPlain(TEXT("doesn't stream its LODs"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("The LODs aren't streamed"), Functions.StreamsLODsByDefault(*Platform));

	AddExpectedErrorPlain(TEXT("keeps its optional LODs"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("The optional LODs are kept"), Functions.DiscardsOptionalLODsByDefault(*Platform));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySourceModelTest, "System.Engine.SkeletalMeshBuildData.LegacySourceModel", TestFlags)
bool FLegacySourceModelTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = MakeCheckedMesh(*this);
	if (!Mesh)
	{
		return false;
	}
	FSkeletalMeshLODModel& LODModel = Mesh->GetImportedModel()->LODModels[0];
	const int32 NumSections = LODModel.Sections.Num();

	// The mesh goes on reading after the copy, so all of it has to be read
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	LODModel.Serialize(Writer, Mesh, Mesh->GetHasVertexColors());
	const int64 CopySize = Writer.Tell();
	int32 Marker = 1234;
	Writer << Marker;

	FMemoryReader Reader(Bytes);
	Mesh->GetPartial<FSkeletalMeshBuildData>().SkipLegacySourceModel(Reader);
	TestFalse(TEXT("The copy can be read"), Reader.IsError());
	TestTrue(TEXT("The copy has data"), CopySize > 0);
	TestEqual(TEXT("The reader is at the end of the copy"), Reader.Tell(), CopySize);
	TestEqual(TEXT("The mesh keeps its own model"), Mesh->GetImportedModel()->LODModels[0].Sections.Num(), NumSections);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNaniteAssemblyKeyTest, "System.Engine.SkeletalMeshBuildData.NaniteAssemblyKey", TestFlags)
bool FNaniteAssemblyKeyTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Part = MakeCheckedMesh(*this);
	USkeletalMesh* Assembly = MakeCheckedMesh(*this);
	if (!Part || !Assembly)
	{
		return false;
	}
	const ITargetPlatform* Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();

	FMeshNaniteSettings NaniteSettings = Assembly->GetNaniteSettings();
	NaniteSettings.bEnabled = true;
	NaniteSettings.NaniteAssemblyData.Parts.AddDefaulted_GetRef().MeshObjectPath = FSoftObjectPath(Part);
	NaniteSettings.NaniteAssemblyData.Nodes.AddDefaulted_GetRef().PartIndex = 0;
	Assembly->SetNaniteSettings(NaniteSettings);
	Assembly->RecacheNaniteAssemblyReferences();
	const FString Key = Assembly->BuildDerivedDataKey(Platform);
	TestEqual(TEXT("The key doesn't change by building it"), Assembly->BuildDerivedDataKey(Platform), Key);

	// An assembly is built from its parts, so it has to be built again when one of them changes
	Part->GetPartial<FSkeletalMeshBuildData>().InvalidateImportedModel();
	const bool bIsNaniteBuilt = DoesTargetPlatformSupportNanite(Platform) || Assembly->GetPartial<FSkeletalMeshBuildData>().IsNaniteFallbackPotentiallyReduced();
	const bool bPartsAreInKey = NaniteAssembliesSupported() && bIsNaniteBuilt;
	TestEqual(TEXT("A changed part changes the key, where assemblies are built"), Assembly->BuildDerivedDataKey(Platform) != Key, bPartsAreInKey);

	Assembly->ClearCachedNaniteAssemblyReferences();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookDependenciesTest, "System.Engine.SkeletalMeshBuildData.CookDependencies", TestFlags)
bool FCookDependenciesTest::RunTest(const FString& Parameters)
{
	// Only the data of a mesh with morph targets depends on the console variable
	for (const bool bWithMorphTarget : { true, false })
	{
		USkeletalMesh* Mesh = MakeCheckedMesh(*this, bWithMorphTarget);
		if (!Mesh)
		{
			return false;
		}

		FObjectSaveContextData CookData;
		CookData.TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		UE::Cook::FCookEventContext CookContext(CookData);
		Mesh->OnCookEvent(UE::Cook::ECookEvent::PlatformCookDependencies, CookContext);
		const TArray<UE::Cook::FCookDependency>* Dependencies = CookData.BuildResultDependencies.Find(UE::Cook::BuildResult::NAME_Load);
		if (!TestNotNull(TEXT("The cook event records load dependencies"), Dependencies))
		{
			return false;
		}

		const UE::Cook::FCookDependency* BuildVersion = Dependencies->FindByPredicate([](const UE::Cook::FCookDependency& Each)
		{
			return Each.GetFunctionName() == FName("HashSkeletalMeshBuildVersionForCook");
		});
		if (TestNotNull(TEXT("The build version is recorded"), BuildVersion))
		{
			FCbFieldViewIterator Args = BuildVersion->GetFunctionArgs();
			++Args; // The version of the arguments
			TestEqual(TEXT("It is the mesh's"), Args->AsInt32(), static_cast<int32>(Mesh->GetBuildVersion()));
		}
		const bool bHasConsoleVariable = Dependencies->ContainsByPredicate([](const UE::Cook::FCookDependency& Each)
		{
			return Each.GetType() == UE::Cook::ECookDependency::ConsoleVariable;
		});
		TestEqual(TEXT("The console variable is recorded for a mesh with morph targets"), bHasConsoleVariable, bWithMorphTarget);

		FObjectSaveContextData NotCookingData;
		UE::Cook::FCookEventContext NotCookingContext(NotCookingData);
		Mesh->OnCookEvent(UE::Cook::ECookEvent::PlatformCookDependencies, NotCookingContext);
		TestTrue(TEXT("A save that isn't a cook records nothing"), NotCookingData.BuildResultDependencies.IsEmpty());
	}
	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
