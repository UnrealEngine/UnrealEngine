// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BoneContainer.h"
#include "BoneWeights.h"
#include "ClothingAsset.h"
#include "CoreTypes.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "Engine/NaniteAssemblyData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Hash/xxhash.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "LODUtilities.h"
#include "Memory/SharedBuffer.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ReferenceSkeleton.h"
#include "RenderUtils.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshReductionSettings.h"
#include "SkinnedAssetCompiler.h"
#include "SkinnedMeshComponentScopes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SkeletalSimplifier::Tests
{
	/** Which of the two builds a mesh goes through: LOD by LOD from its import data, or all LODs directly from their mesh descriptions. */
	enum class EMeshBuildPath : uint8
	{
		ImportData,
		Direct,
	};

	static const TCHAR* LexToString(const EMeshBuildPath Path)
	{
		return Path == EMeshBuildPath::Direct ? TEXT("Direct") : TEXT("ImportData");
	}

	static void FinishMeshCompilation(USkeletalMesh& Mesh)
	{
		USkinnedAsset* SkinnedAssets[] = { &Mesh };
		FSkinnedAssetCompilingManager::Get().FinishCompilation(SkinnedAssets);
	}

	/** Builds the mesh under a new key, so that the result can't come from the cache. */
	static void BuildUncached(USkeletalMesh& Mesh)
	{
		{
			FScopedSkeletalMeshPostEditChange ScopedPostEditChange(&Mesh);
			Mesh.InvalidateDeriveDataCacheGUID();
		}
		FinishMeshCompilation(Mesh);
	}

	/** Copies the mesh into a package of its own, where an assembly can find it by path. */
	static USkeletalMesh* CopyMesh(USkeletalMesh& Source, const EMeshBuildPath Path, const FString& Name)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/SkeletalMeshBuildPathTests/%s"), *Name));
		Package->MarkAsFullyLoaded();
		USkeletalMesh* Mesh = DuplicateObject<USkeletalMesh>(&Source, Package, *Name);
		FinishMeshCompilation(*Mesh);
		// The copy has the flags of the source asset, and the editor never collects standalone objects
		Mesh->ClearFlags(RF_Standalone);

		// The build version chooses the build. Assets only ever move to a newer one, so there is no function to set it.
		const FEnumProperty* BuildVersionProperty = FindFProperty<FEnumProperty>(USkeletalMesh::StaticClass(), TEXT("BuildVersion"));
		if (ensure(BuildVersionProperty))
		{
			*BuildVersionProperty->ContainerPtrToValuePtr<ESkeletalMeshBuildVersion>(Mesh) =
				Path == EMeshBuildPath::Direct ? ESkeletalMeshBuildVersion::Latest : ESkeletalMeshBuildVersion::Initial;
		}
		BuildUncached(*Mesh);
		return Mesh;
	}

	/** Hashes everything the last build of the mesh stored: morph targets, LOD models, render data and Nanite data. Zero if nothing was stored. */
	static uint64 HashBuiltData(const USkeletalMesh& Mesh, int64& OutSize)
	{
		using namespace UE::DerivedData;

		OutSize = 0;
		const FSkeletalMeshRenderData* RenderData = Mesh.GetResourceForRendering();
		if (!RenderData)
		{
			return 0;
		}

		uint64 Hash = 0;
		GetCache().WaitForIdle();
		FRequestOwner Owner(EPriority::Blocking);
		GetCache().GetValue({{UE::FSharedString(Mesh.GetPathName()), ConvertLegacyCacheKey(RenderData->DerivedDataKey)}}, Owner,
			[&Hash, &OutSize](FCacheGetValueResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					const FSharedBuffer Data = Response.Value.GetData().Decompress();
					Hash = FXxHash64::HashBuffer(Data.GetView()).Hash;
					OutSize = int64(Data.GetSize());
				}
			});
		Owner.Wait();
		return Hash;
	}

	/** Builds the mesh twice, checks that both builds store the same data, and logs its hash to compare builds of different editors. */
	static void TestBuiltData(FAutomationTestBase& Test, const FString& What, USkeletalMesh& Mesh, const EMeshBuildPath Path)
	{
		Test.TestEqual(FString::Printf(TEXT("%s: converts mesh descriptions directly"), *What), Mesh.ShouldUseDirectConversion(), Path == EMeshBuildPath::Direct);

		// The first build may still correct the section data that is part of the key
		BuildUncached(Mesh);

		int64 Sizes[2];
		uint64 Hashes[2];
		for (int32 Index = 0; Index < 2; ++Index)
		{
			BuildUncached(Mesh);
			Hashes[Index] = HashBuiltData(Mesh, Sizes[Index]);
		}

		Test.TestTrue(FString::Printf(TEXT("%s: the build stores data"), *What), Sizes[0] > 0);
		Test.TestEqual(FString::Printf(TEXT("%s: size of the data of two builds"), *What), Sizes[0], Sizes[1]);
		Test.TestEqual(FString::Printf(TEXT("%s: hash of the data of two builds"), *What), Hashes[0], Hashes[1]);
		Test.AddInfo(FString::Printf(TEXT("BuiltData %s: %016llx, %lld bytes"), *What, Hashes[0], Sizes[0]));
	}

	static void EnableNanite(USkeletalMesh& Mesh, const FNaniteAssemblyData& AssemblyData = {})
	{
		FMeshNaniteSettings Settings = Mesh.GetNaniteSettings();
		Settings.bEnabled = true;
		Settings.NaniteAssemblyData = AssemblyData;
		Mesh.SetNaniteSettings(Settings);
	}

	/** Gives LOD 0 what a character mesh can have on top of its geometry: a morph target, a skin weight profile, a bone to remove and clothing. */
	static bool AddCharacterFeatures(FAutomationTestBase& Test, USkeletalMesh& Mesh, const FName MorphName, const FName ProfileName)
	{
		FMeshDescription* MeshDescription = Mesh.GetMeshDescription(0);
		if (!Test.TestNotNull(TEXT("LOD 0 has a mesh description"), MeshDescription))
		{
			return false;
		}

		FSkeletalMeshAttributes Attributes(*MeshDescription);
		Attributes.RegisterMorphTargetAttribute(MorphName, /*bIncludeNormals*/ false);
		Attributes.RegisterSkinWeightAttribute(ProfileName);
		TVertexAttributesRef<FVector3f> MorphDeltas = Attributes.GetVertexMorphPositionDelta(MorphName);
		FSkinWeightsVertexAttributesRef ProfileWeights = Attributes.GetVertexSkinWeights(ProfileName);
		for (const FVertexID VertexID : MeshDescription->Vertices().GetElementIDs())
		{
			MorphDeltas[VertexID] = FVector3f(3.0f, -2.0f, 5.0f);
			ProfileWeights.Set(VertexID, { UE::AnimationCore::FBoneWeight(0, 1.0f) });
		}

		USkeletalMesh::FCommitMeshDescriptionParams CommitParams;
		CommitParams.bUpdateBuildVersion = false;
		Mesh.CommitMeshDescription(0, CommitParams);

		// Bones are sorted parents first, so no other bone in use depends on the last one
		const int32 BoneToRemove = Mesh.GetImportedModel()->LODModels[0].ActiveBoneIndices.Last();
		Mesh.GetLODInfo(0)->BonesToRemove.Add(FBoneReference(Mesh.GetRefSkeleton().GetBoneName(BoneToRemove)));
		BuildUncached(Mesh);

		// The asset GUID is part of the built data, so it has to be the same in every editor
		UClothingAssetCommon* Clothing = NewObject<UClothingAssetCommon>(&Mesh);
		const FStructProperty* AssetGuidProperty = FindFProperty<FStructProperty>(UClothingAssetCommon::StaticClass(), TEXT("AssetGuid"));
		if (!Test.TestNotNull(TEXT("The clothing asset has a GUID"), AssetGuidProperty))
		{
			return false;
		}
		*AssetGuidProperty->ContainerPtrToValuePtr<FGuid>(Clothing) = FGuid(1, 2, 3, 4);
		Clothing->UsedBoneNames.Add(Mesh.GetRefSkeleton().GetBoneName(0));
		Clothing->UsedBoneIndices.Add(0);
		Clothing->ReferenceBoneIndex = 0;

		FClothPhysicalMeshData& SimMesh = Clothing->LodData.AddDefaulted_GetRef().PhysicalMeshData;
		SimMesh.Vertices = { FVector3f(0.0f, 0.0f, 0.0f), FVector3f(10.0f, 0.0f, 0.0f), FVector3f(0.0f, 10.0f, 0.0f) };
		SimMesh.Normals.Init(FVector3f(0.0f, 0.0f, 1.0f), 3);
		SimMesh.Indices = { 0, 1, 2 };
		SimMesh.MaxBoneWeights = 1;
		SimMesh.NumFixedVerts = 1;
		SimMesh.BoneData.SetNum(3);
		for (FClothVertBoneData& BoneData : SimMesh.BoneData)
		{
			BoneData.NumInfluences = 1;
			BoneData.BoneIndices[0] = 0;
			BoneData.BoneWeights[0] = 1.0f;
		}
		SimMesh.AddWeightMap(EWeightMapTargetCommon::MaxDistance).Values = { 0.0f, 10.0f, 10.0f };

		bool bIsBound = false;
		{
			FScopedSkeletalMeshPostEditChange ScopedPostEditChange(&Mesh);
			Mesh.GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets().Add(Clothing);
			bIsBound = Clothing->BindToSkeletalMesh(&Mesh, 0, 0, 0);

			// A build takes the clothing of a section from its user data
			FSkeletalMeshLODModel& LODModel = Mesh.GetImportedModel()->LODModels[0];
			const FSkelMeshSection& Section = LODModel.Sections[0];
			FSkelMeshSourceSectionUserData& SectionUserData = LODModel.UserSectionsData.FindOrAdd(Section.OriginalDataSectionIndex);
			SectionUserData.CorrespondClothAssetIndex = Section.CorrespondClothAssetIndex;
			SectionUserData.ClothingData = Section.ClothingData;
		}
		FinishMeshCompilation(Mesh);
		return Test.TestTrue(TEXT("The clothing binds to section 0"), bIsBound);
	}

	/** Checks that the build kept what AddCharacterFeatures added. */
	static void TestCharacterFeatures(FAutomationTestBase& Test, const FString& What, const USkeletalMesh& Mesh, const FName MorphName, const FName ProfileName)
	{
		const FSkeletalMeshLODModel& LODModel = Mesh.GetImportedModel()->LODModels[0];
		const int32 RemovedBone = Mesh.GetRefSkeleton().FindBoneIndex(Mesh.GetLODInfo(0)->BonesToRemove[0].BoneName);
		Test.TestTrue(What + TEXT(": has the morph target"), LODModel.MorphTargets.Contains(MorphName));
		Test.TestTrue(What + TEXT(": has the skin weight profile"), LODModel.SkinWeightProfiles.Contains(ProfileName));
		Test.TestFalse(What + TEXT(": has the removed bone"), LODModel.ActiveBoneIndices.Contains(FBoneIndexType(RemovedBone)));
		Test.TestTrue(What + TEXT(": has the clothing"), LODModel.Sections.ContainsByPredicate([](const FSkelMeshSection& Section) { return Section.HasClothingData(); }));
	}

	static void AddAssemblyPart(FNaniteAssemblyData& AssemblyData, const USkeletalMesh& PartMesh)
	{
		const int32 PartIndex = AssemblyData.Parts.AddDefaulted();
		AssemblyData.Parts[PartIndex].MeshObjectPath = FSoftObjectPath(&PartMesh);

		for (int32 NodeIndex = 0; NodeIndex < 2; ++NodeIndex)
		{
			FNaniteAssemblyNode& Node = AssemblyData.Nodes.AddDefaulted_GetRef();
			Node.PartIndex = PartIndex;
			Node.Transform.SetTranslation(FVector3f(200.0f * PartIndex, 200.0f * NodeIndex, 0.0f));
			FNaniteAssemblyBoneInfluence& Influence = Node.BoneInfluences.AddDefaulted_GetRef();
			Influence.BoneIndex = NodeIndex;
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildPathDataTest, "System.SkeletalMeshReduction.BuildPaths.BuiltData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshBuildPathDataTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests;

	USkeletalMesh* SourceMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP"));
	if (!TestNotNull(TEXT("The source mesh loads"), SourceMesh))
	{
		return false;
	}
	FinishMeshCompilation(*SourceMesh);

	constexpr EMeshBuildPath Paths[] = { EMeshBuildPath::ImportData, EMeshBuildPath::Direct };

	// Meshes on their own: as imported, with LODs reduced from LOD 0, and with Nanite data and a fallback mesh
	TArray<TStrongObjectPtr<USkeletalMesh>> PartMeshes;
	for (const EMeshBuildPath Path : Paths)
	{
		const FString PathName = LexToString(Path);

		TStrongObjectPtr<USkeletalMesh> Mesh(CopyMesh(*SourceMesh, Path, PathName + TEXT("Mesh")));
		TestBuiltData(*this, PathName + TEXT(" mesh"), *Mesh, Path);
		PartMeshes.Add(Mesh);

		TStrongObjectPtr<USkeletalMesh> ReducedMesh(CopyMesh(*SourceMesh, Path, PathName + TEXT("Reduced")));
		constexpr int32 NumLODs = 3;
		FLODUtilities::RegenerateLOD(ReducedMesh.Get(), GetTargetPlatformManagerRef().GetRunningTargetPlatform(), NumLODs, /*bRegenerateEvenIfImported*/ true, /*bGenerateBaseLOD*/ false);
		FinishMeshCompilation(*ReducedMesh);
		if (TestEqual(TEXT("LOD count"), ReducedMesh->GetLODNum(), NumLODs))
		{
			for (int32 LODIndex = 1; LODIndex < NumLODs; ++LODIndex)
			{
				FSkeletalMeshOptimizationSettings& Reduction = ReducedMesh->GetLODInfo(LODIndex)->ReductionSettings;
				Reduction.TerminationCriterion = SMTC_NumOfTriangles;
				Reduction.NumOfTrianglesPercentage = 0.5f / LODIndex;
				Reduction.BaseLOD = 0;
			}
			TestBuiltData(*this, PathName + TEXT(" mesh with reduced LODs"), *ReducedMesh, Path);
		}

		TStrongObjectPtr<USkeletalMesh> NaniteMesh(CopyMesh(*SourceMesh, Path, PathName + TEXT("Nanite")));
		EnableNanite(*NaniteMesh);
		TestBuiltData(*this, PathName + TEXT(" Nanite mesh"), *NaniteMesh, Path);

		// A Nanite mesh with morph targets also gets the UVs of the Nanite deformation atlas
		TStrongObjectPtr<USkeletalMesh> CharacterMesh(CopyMesh(*SourceMesh, Path, PathName + TEXT("Character")));
		EnableNanite(*CharacterMesh);
		const FName MorphName("BuildPathMorph");
		const FName ProfileName("BuildPathProfile");
		if (AddCharacterFeatures(*this, *CharacterMesh, MorphName, ProfileName))
		{
			TestBuiltData(*this, PathName + TEXT(" character mesh"), *CharacterMesh, Path);
			TestCharacterFeatures(*this, PathName + TEXT(" character mesh"), *CharacterMesh, MorphName, ProfileName);
		}
	}

	// Assemblies: the build of the assembly and the builds of its parts are chosen per mesh, so every mix has to work
	if (!NaniteAssembliesSupported())
	{
		AddInfo(TEXT("Nanite assemblies are not enabled for this project, so they are not tested."));
		return true;
	}

	for (const EMeshBuildPath Path : Paths)
	{
		for (int32 PartMask = 1; PartMask < 4; ++PartMask)
		{
			FNaniteAssemblyData AssemblyData;
			FString Name = FString::Printf(TEXT("%sAssemblyOf"), LexToString(Path));
			for (int32 PartIndex = 0; PartIndex < PartMeshes.Num(); ++PartIndex)
			{
				if (PartMask & (1 << PartIndex))
				{
					AddAssemblyPart(AssemblyData, *PartMeshes[PartIndex]);
					Name += LexToString(Paths[PartIndex]);
				}
			}

			TStrongObjectPtr<USkeletalMesh> Assembly(CopyMesh(*SourceMesh, Path, Name));
			EnableNanite(*Assembly, AssemblyData);
			TestTrue(Name + TEXT(": is an assembly"), Assembly->IsNaniteAssembly());
			TestBuiltData(*this, Name, *Assembly, Path);
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
