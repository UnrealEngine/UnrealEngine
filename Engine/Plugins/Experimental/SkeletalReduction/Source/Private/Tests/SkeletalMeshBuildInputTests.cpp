// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/AnimSequence.h"
#include "BoneContainer.h"
#include "CoreTypes.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/NaniteAssemblyData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Hash/xxhash.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "LODUtilities.h"
#include "Memory/SharedBuffer.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "Rendering/NaniteResourceData.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshReductionSourceData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderUtils.h"
#include "SkeletalMeshBuildData.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshReductionSettings.h"
#include "SkinnedAssetCompiler.h"
#include "SkinnedMeshComponentScopes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

// What a build takes from other assets, and what it writes back to the mesh besides its LOD models
namespace SkeletalSimplifier::Tests::BuildInput
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	static void Rebuild(USkeletalMesh& Mesh)
	{
		{
			FScopedSkeletalMeshPostEditChange ScopedPostEditChange(&Mesh);
			// A new key, so that the result can't come from the cache
			Mesh.InvalidateDeriveDataCacheGUID();
		}
		USkinnedAsset* SkinnedAssets[] = { &Mesh };
		FSkinnedAssetCompilingManager::Get().FinishCompilation(SkinnedAssets);
	}

	/** Copies the test mesh into a package of its own. It is built directly from its mesh descriptions, or LOD by LOD from its import data. */
	static TStrongObjectPtr<USkeletalMesh> MakeMesh(FAutomationTestBase& Test, const bool bDirect, const FString& Name)
	{
		USkeletalMesh* SourceMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP"));
		const FEnumProperty* BuildVersionProperty = FindFProperty<FEnumProperty>(USkeletalMesh::StaticClass(), TEXT("BuildVersion"));
		if (!Test.TestNotNull(TEXT("The source mesh loads"), SourceMesh)
			|| !Test.TestNotNull(TEXT("The mesh has a build version"), BuildVersionProperty))
		{
			return nullptr;
		}
		USkinnedAsset* SourceAssets[] = { SourceMesh };
		FSkinnedAssetCompilingManager::Get().FinishCompilation(SourceAssets);

		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/SkeletalMeshBuildInputTests/%s"), *Name));
		Package->MarkAsFullyLoaded();
		TStrongObjectPtr<USkeletalMesh> Mesh(DuplicateObject<USkeletalMesh>(SourceMesh, Package, *Name));
		USkinnedAsset* SkinnedAssets[] = { Mesh.Get() };
		FSkinnedAssetCompilingManager::Get().FinishCompilation(SkinnedAssets);
		// The copy has the flags of the source asset, and the editor never collects standalone objects
		Mesh->ClearFlags(RF_Standalone);

		// The build version chooses the build. Assets only ever move to a newer one, so there is no function to set it.
		*BuildVersionProperty->ContainerPtrToValuePtr<ESkeletalMeshBuildVersion>(Mesh.Get()) = bDirect ? ESkeletalMeshBuildVersion::Latest : ESkeletalMeshBuildVersion::Initial;
		Rebuild(*Mesh);

		// A console variable can override the choice
		if (!Test.TestEqual(Name + TEXT(": converts mesh descriptions directly"), Mesh->ShouldUseDirectConversion(), bDirect))
		{
			return nullptr;
		}
		return Mesh;
	}

	static int32 CountTriangles(const USkeletalMesh& Mesh, const int32 LODIndex)
	{
		int32 NumTriangles = 0;
		for (const FSkelMeshSection& Section : Mesh.GetImportedModel()->LODModels[LODIndex].Sections)
		{
			NumTriangles += Section.NumTriangles;
		}
		return NumTriangles;
	}

	/** The reducer stops as soon as it is at or below its target, so it lands on the target give or take a few triangles. */
	static bool IsNear(const int32 NumTriangles, const double Target)
	{
		return FMath::Abs(NumTriangles - Target) <= FMath::Max(8.0, 0.05 * Target);
	}

	static TSet<FVector3f> GetPositions(const USkeletalMesh& Mesh)
	{
		TSet<FVector3f> Positions;
		for (const FSkelMeshSection& Section : Mesh.GetImportedModel()->LODModels[0].Sections)
		{
			for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
			{
				Positions.Add(Vertex.Position);
			}
		}
		return Positions;
	}

	/** Positions of the vertices that follow the bone or one of its children. */
	static TSet<FVector3f> GetPositionsOfBone(const USkeletalMesh& Mesh, const int32 BoneIndex)
	{
		const FReferenceSkeleton& Skeleton = Mesh.GetRefSkeleton();
		TSet<FVector3f> Positions;
		for (const FSkelMeshSection& Section : Mesh.GetImportedModel()->LODModels[0].Sections)
		{
			for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
			{
				for (int32 InfluenceIndex = 0; InfluenceIndex < MAX_TOTAL_INFLUENCES; ++InfluenceIndex)
				{
					if (Vertex.InfluenceWeights[InfluenceIndex] == 0)
					{
						continue;
					}
					const int32 InfluenceBone = Section.BoneMap[Vertex.InfluenceBones[InfluenceIndex]];
					if (InfluenceBone == BoneIndex || Skeleton.BoneIsChildOf(InfluenceBone, BoneIndex))
					{
						Positions.Add(Vertex.Position);
						break;
					}
				}
			}
		}
		return Positions;
	}

	static bool HaveSamePositions(const TSet<FVector3f>& A, const TSet<FVector3f>& B)
	{
		return A.Num() == B.Num() && A.Includes(B);
	}

	/** Whether every position of A has one in B that is at most Tolerance away. */
	static bool AreAllNear(const TSet<FVector3f>& A, const TSet<FVector3f>& B, const float Tolerance)
	{
		for (const FVector3f& PositionA : A)
		{
			bool bFound = false;
			for (const FVector3f& PositionB : B)
			{
				if (PositionA.Equals(PositionB, Tolerance))
				{
					bFound = true;
					break;
				}
			}
			if (!bFound)
			{
				return false;
			}
		}
		return true;
	}

	/** Hashes everything the last build of the mesh stored. Zero if nothing was stored. */
	static uint64 HashBuiltData(const USkeletalMesh& Mesh)
	{
		using namespace UE::DerivedData;

		const FSkeletalMeshRenderData* RenderData = Mesh.GetResourceForRendering();
		if (!RenderData)
		{
			return 0;
		}

		uint64 Hash = 0;
		GetCache().WaitForIdle();
		FRequestOwner Owner(EPriority::Blocking);
		GetCache().GetValue({{UE::FSharedString(Mesh.GetPathName()), ConvertLegacyCacheKey(RenderData->DerivedDataKey)}}, Owner,
			[&Hash](FCacheGetValueResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					Hash = FXxHash64::HashBuffer(Response.Value.GetData().Decompress().GetView()).Hash;
				}
			});
		Owner.Wait();
		return Hash;
	}

	static uint64 RebuildAndHash(USkeletalMesh& Mesh)
	{
		Rebuild(Mesh);
		return HashBuiltData(Mesh);
	}

	static const TCHAR* GetPathName(const bool bDirect)
	{
		return bDirect ? TEXT("Direct") : TEXT("ImportData");
	}
}

// A LOD that removes bones is built in its bake pose, which moves the vertices of the bones that it removes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildInputBakePoseTest, "System.SkeletalMeshReduction.BuildInput.BakePose", SkeletalSimplifier::Tests::BuildInput::TestFlags)
bool FSkeletalMeshBuildInputBakePoseTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests::BuildInput;

	UAnimSequence* BakePose = LoadObject<UAnimSequence>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle"));
	if (!TestNotNull(TEXT("The bake pose loads"), BakePose))
	{
		return false;
	}

	TSet<FVector3f> MovedPositions[2];
	for (const bool bDirect : { false, true })
	{
		const FString What = GetPathName(bDirect);
		TStrongObjectPtr<USkeletalMesh> Mesh = MakeMesh(*this, bDirect, What + TEXT("BakePose"));
		if (!Mesh)
		{
			return false;
		}
		const FName RemovedBone("lowerarm_l");
		const int32 RemovedBoneIndex = Mesh->GetRefSkeleton().FindBoneIndex(RemovedBone);
		if (!TestTrue(What + TEXT(": the mesh has the bone to remove"), RemovedBoneIndex != INDEX_NONE))
		{
			return false;
		}
		const TSet<FVector3f> SourcePositions = GetPositions(*Mesh);
		const TSet<FVector3f> SourcePositionsOfBone = GetPositionsOfBone(*Mesh, RemovedBoneIndex);

		FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(0);
		LODInfo->BakePose = BakePose;
		TestTrue(What + TEXT(": the mesh can use the bake pose"), Mesh->GetBakePose(0) == BakePose);
		Rebuild(*Mesh);
		TestTrue(What + TEXT(": the pose moves nothing when no bones are removed"), HaveSamePositions(GetPositions(*Mesh), SourcePositions));

		LODInfo->BonesToRemove.Add(FBoneReference(RemovedBone));
		Rebuild(*Mesh);
		const TSet<FVector3f> PosedPositions = GetPositions(*Mesh);
		MovedPositions[bDirect] = PosedPositions.Difference(SourcePositions);
		TestTrue(What + TEXT(": the pose moves the vertices of the removed bones"), MovedPositions[bDirect].Num() > 0);
		TestTrue(What + TEXT(": the pose leaves the vertices of the other bones"), SourcePositionsOfBone.Includes(SourcePositions.Difference(PosedPositions)));
		TestTrue(What + TEXT(": most vertices follow other bones"), SourcePositionsOfBone.Num() < SourcePositions.Num() / 2);

		LODInfo->BakePose = nullptr;
		Rebuild(*Mesh);
		TestTrue(What + TEXT(": nothing moves without the pose"), HaveSamePositions(GetPositions(*Mesh), SourcePositions));
	}

	constexpr float Tolerance = 0.1f;
	TestTrue(TEXT("Both builds move the vertices to the same place"),
		AreAllNear(MovedPositions[0], MovedPositions[1], Tolerance) && AreAllNear(MovedPositions[1], MovedPositions[0], Tolerance));
	return true;
}

// The reduction settings of a LOD settings asset replace those of the mesh, for as many LODs as the asset has.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildInputLODSettingsTest, "System.SkeletalMeshReduction.BuildInput.LODSettingsAsset", SkeletalSimplifier::Tests::BuildInput::TestFlags)
bool FSkeletalMeshBuildInputLODSettingsTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests::BuildInput;

	const FArrayProperty* LODGroupsProperty = FindFProperty<FArrayProperty>(USkeletalMeshLODSettings::StaticClass(), TEXT("LODGroups"));
	if (!TestNotNull(TEXT("The LOD settings have groups"), LODGroupsProperty))
	{
		return false;
	}

	constexpr int32 NumLODs = 3;
	constexpr float MeshPercentages[NumLODs] = { 1.0f, 0.8f, 0.6f };
	constexpr float AssetPercentages[] = { 1.0f, 0.4f };

	for (const bool bDirect : { false, true })
	{
		const FString What = GetPathName(bDirect);
		TStrongObjectPtr<USkeletalMesh> Mesh = MakeMesh(*this, bDirect, What + TEXT("LODSettings"));
		if (!Mesh)
		{
			return false;
		}

		FLODUtilities::RegenerateLOD(Mesh.Get(), GetTargetPlatformManagerRef().GetRunningTargetPlatform(), NumLODs, /*bRegenerateEvenIfImported*/ true, /*bGenerateBaseLOD*/ false);
		Rebuild(*Mesh);
		if (!TestEqual(What + TEXT(": LOD count"), Mesh->GetLODNum(), NumLODs))
		{
			return false;
		}
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			FSkeletalMeshOptimizationSettings& Reduction = Mesh->GetLODInfo(LODIndex)->ReductionSettings;
			Reduction.TerminationCriterion = SMTC_NumOfTriangles;
			Reduction.NumOfTrianglesPercentage = MeshPercentages[LODIndex];
			Reduction.BaseLOD = 0;
		}
		Rebuild(*Mesh);
		const int32 NumSourceTriangles = CountTriangles(*Mesh, 0);
		TestTrue(What + TEXT(": LOD 1 is reduced as the mesh says"), IsNear(CountTriangles(*Mesh, 1), MeshPercentages[1] * NumSourceTriangles));

		USkeletalMeshLODSettings* LODSettings = NewObject<USkeletalMeshLODSettings>(Mesh.Get());
		TArray<FSkeletalMeshLODGroupSettings>& LODGroups = *LODGroupsProperty->ContainerPtrToValuePtr<TArray<FSkeletalMeshLODGroupSettings>>(LODSettings);
		LODGroups.Reset();
		for (const float Percentage : AssetPercentages)
		{
			FSkeletalMeshOptimizationSettings& Reduction = LODGroups.AddDefaulted_GetRef().ReductionSettings;
			Reduction.TerminationCriterion = SMTC_NumOfTriangles;
			Reduction.NumOfTrianglesPercentage = Percentage;
			Reduction.BaseLOD = 0;
		}
		Mesh->SetLODSettings(LODSettings);
		if (bDirect)
		{
			// SetLODSettings copied the settings to the mesh. The direct build reads the asset, so it must not need the copy.
			Mesh->GetLODInfo(1)->ReductionSettings.NumOfTrianglesPercentage = MeshPercentages[1];
		}
		Rebuild(*Mesh);

		TestEqual(What + TEXT(": LOD 0 isn't reduced"), CountTriangles(*Mesh, 0), NumSourceTriangles);
		TestTrue(What + TEXT(": LOD 1 is reduced as the asset says"), IsNear(CountTriangles(*Mesh, 1), AssetPercentages[1] * NumSourceTriangles));
		TestTrue(What + TEXT(": LOD 2 isn't in the asset and is reduced as the mesh says"), IsNear(CountTriangles(*Mesh, 2), MeshPercentages[2] * NumSourceTriangles));
	}
	return true;
}

// A LOD that is reduced from itself records on the mesh what it was before the reduction.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildInputReducedInPlaceTest, "System.SkeletalMeshReduction.BuildInput.ReducedInPlace", SkeletalSimplifier::Tests::BuildInput::TestFlags)
bool FSkeletalMeshBuildInputReducedInPlaceTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests::BuildInput;

	for (const bool bDirect : { false, true })
	{
		const FString What = GetPathName(bDirect);
		TStrongObjectPtr<USkeletalMesh> Mesh = MakeMesh(*this, bDirect, What + TEXT("InPlace"));
		if (!Mesh)
		{
			return false;
		}
		const int32 NumSourceTriangles = CountTriangles(*Mesh, 0);

		UAssetImportData* ImportData = NewObject<UAssetImportData>(Mesh.Get());
		ImportData->UpdateFilenameOnly(TEXT("BuildInputTest.fbx"));
		Mesh->GetPartial<FSkeletalMeshEngineData>().SetAssetImportData(ImportData);

		// Whether an absolute limit reduces the LOD depends on the triangle count before the reduction
		FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(0);
		LODInfo->ReductionSettings.TerminationCriterion = SMTC_AbsNumOfTriangles;
		LODInfo->ReductionSettings.MaxNumOfTriangles = NumSourceTriangles / 2;
		LODInfo->ReductionSettings.BaseLOD = 0;

		for (int32 BuildIndex = 0; BuildIndex < 2; ++BuildIndex)
		{
			// Clear what an earlier build recorded, so that only this build can have written what is checked below
			LODInfo->bHasBeenSimplified = false;
			LODInfo->SourceImportFilename.Empty();
			TArray<FInlineReductionCacheData>& CountsToClear = Mesh->GetImportedModel()->InlineReductionCacheDatas;
			if (CountsToClear.IsValidIndex(0))
			{
				CountsToClear[0].SetCacheGeometryInfo(MAX_uint32, MAX_uint32);
			}

			Rebuild(*Mesh);
			const FString Build = FString::Printf(TEXT("%s, build %d"), *What, BuildIndex);
			TestTrue(Build + TEXT(": the LOD is reduced"), IsNear(CountTriangles(*Mesh, 0), NumSourceTriangles / 2));
			TestTrue(Build + TEXT(": the LOD is marked as simplified"), LODInfo->bHasBeenSimplified);
			TestTrue(Build + TEXT(": the reduction stays active"), Mesh->GetPartial<FSkeletalMeshBuildData>().IsReductionActive(0));

			uint32 NumCachedVertices = 0;
			uint32 NumCachedTriangles = 0;
			const TArray<FInlineReductionCacheData>& CachedCounts = Mesh->GetImportedModel()->InlineReductionCacheDatas;
			if (TestTrue(Build + TEXT(": the counts are recorded"), CachedCounts.IsValidIndex(0)))
			{
				CachedCounts[0].GetCacheGeometryInfo(NumCachedVertices, NumCachedTriangles);
			}
			TestEqual(Build + TEXT(": recorded triangles"), int32(NumCachedTriangles), NumSourceTriangles);
			TestTrue(Build + TEXT(": vertices are recorded"), NumCachedVertices > 0 && NumCachedVertices != MAX_uint32);

			TestFalse(Build + TEXT(": the import file has a name"), ImportData->GetFirstFilename().IsEmpty());
			TestEqual(Build + TEXT(": import file name of the LOD"), LODInfo->SourceImportFilename, ImportData->GetFirstFilename());
		}

		LODInfo->ReductionSettings.MaxNumOfTriangles = NumSourceTriangles * 2;
		Rebuild(*Mesh);
		TestEqual(What + TEXT(": the LOD goes back to the source mesh when it is under the limit"), CountTriangles(*Mesh, 0), NumSourceTriangles);
	}
	return true;
}

// The build of an assembly builds its parts once more from their sources. A part that is reduced from itself must come out of that as it was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBuildInputAssemblyPartTest, "System.SkeletalMeshReduction.BuildInput.AssemblyPartReducedInPlace", SkeletalSimplifier::Tests::BuildInput::TestFlags)
bool FSkeletalMeshBuildInputAssemblyPartTest::RunTest(const FString& Parameters)
{
	using namespace SkeletalSimplifier::Tests::BuildInput;

	if (!DoesTargetPlatformSupportNanite(GetTargetPlatformManagerRef().GetRunningTargetPlatform()) || !NaniteAssembliesSupported())
	{
		AddInfo(TEXT("Nanite assemblies are not enabled for this project or platform, so they are not tested."));
		return true;
	}

	for (const bool bDirectPart : { false, true })
	{
		TStrongObjectPtr<USkeletalMesh> Part = MakeMesh(*this, bDirectPart, FString::Printf(TEXT("%sPart"), GetPathName(bDirectPart)));
		if (!Part)
		{
			return false;
		}
		const int32 NumSourceTriangles = CountTriangles(*Part, 0);
		FSkeletalMeshLODInfo* PartLODInfo = Part->GetLODInfo(0);
		PartLODInfo->ReductionSettings.TerminationCriterion = SMTC_AbsNumOfTriangles;
		PartLODInfo->ReductionSettings.MaxNumOfTriangles = NumSourceTriangles / 2;
		PartLODInfo->ReductionSettings.BaseLOD = 0;

		// The first build may still correct the section data that is part of the key
		Rebuild(*Part);
		const uint64 PartHash = RebuildAndHash(*Part);
		const int32 NumPartTriangles = CountTriangles(*Part, 0);
		TestNotEqual(TEXT("The part stores data"), PartHash, uint64(0));
		TestTrue(TEXT("The part is reduced"), IsNear(NumPartTriangles, NumSourceTriangles / 2));

		for (const bool bDirectAssembly : { false, true })
		{
			const FString What = FString::Printf(TEXT("%s assembly of a %s part"), GetPathName(bDirectAssembly), GetPathName(bDirectPart));
			TStrongObjectPtr<USkeletalMesh> Assembly = MakeMesh(*this, bDirectAssembly, FString::Printf(TEXT("%sAssemblyOf%s"), GetPathName(bDirectAssembly), GetPathName(bDirectPart)));
			if (!Assembly)
			{
				return false;
			}

			// Counted before Nanite replaces the LOD with its fallback mesh
			const int32 NumAssemblyTriangles = CountTriangles(*Assembly, 0);
			FMeshNaniteSettings Settings = Assembly->GetNaniteSettings();
			Settings.bEnabled = true;
			Settings.NaniteAssemblyData.Parts.AddDefaulted_GetRef().MeshObjectPath = FSoftObjectPath(Part.Get());
			FNaniteAssemblyNode& Node = Settings.NaniteAssemblyData.Nodes.AddDefaulted_GetRef();
			Node.PartIndex = 0;
			Node.BoneInfluences.AddDefaulted_GetRef().BoneIndex = 0;
			Assembly->SetNaniteSettings(Settings);
			TestTrue(What + TEXT(": is an assembly"), Assembly->IsNaniteAssembly());

			Rebuild(*Assembly);
			const uint64 AssemblyHash = RebuildAndHash(*Assembly);
			TestNotEqual(What + TEXT(": stores data"), AssemblyHash, uint64(0));
			const FSkeletalMeshRenderData* RenderData = Assembly->GetResourceForRendering();
			if (!RenderData || !RenderData->HasValidNaniteData())
			{
				AddError(What + TEXT(": has no Nanite data"));
				return false;
			}
			const int32 NumAddedTriangles = int32(RenderData->NaniteResourcesPtr->NumInputTriangles) - NumAssemblyTriangles;
			TestEqual(What + TEXT(": the Nanite data includes the part as it was before its reduction"), NumAddedTriangles, NumSourceTriangles);

			TestEqual(What + TEXT(": the part keeps its triangles"), CountTriangles(*Part, 0), NumPartTriangles);
			TestTrue(What + TEXT(": the part is still marked as simplified"), PartLODInfo->bHasBeenSimplified);
			TestTrue(What + TEXT(": the reduction of the part stays active"), Part->GetPartial<FSkeletalMeshBuildData>().IsReductionActive(0));
			TestEqual(What + TEXT(": the stored data of the part is unchanged"), HashBuiltData(*Part), PartHash);
			TestEqual(What + TEXT(": the part stores the same data when it is built after the assembly"), RebuildAndHash(*Part), PartHash);
			TestEqual(What + TEXT(": stores the same data when it is built after the part"), RebuildAndHash(*Assembly), AssemblyHash);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
