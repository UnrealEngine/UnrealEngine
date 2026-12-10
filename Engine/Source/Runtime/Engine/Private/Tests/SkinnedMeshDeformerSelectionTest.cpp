// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/MeshDeformer.h"
#include "Animation/SkinnedMeshDeformerSelection.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "GPUSkinVertexFactory.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshDeformer::Private::SelectionTest
{
	/**
	 * UMeshDeformer is abstract and its implementations live in plugins, so use whichever concrete class is loaded.
	 * Hidden classes are test doubles (e.g. UMeshDeformerTestLegacyDeformer) that create no instance.
	 */
	UMeshDeformer* NewTransientDeformer()
	{
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (It->IsChildOf(UMeshDeformer::StaticClass())
				&& !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_HideDropDown))
			{
				return NewObject<UMeshDeformer>(GetTransientPackage(), *It, NAME_None, RF_Transient);
			}
		}
		return nullptr;
	}

	bool UsesUnlimitedBoneInfluences(const FSkeletalMeshRenderData& InRenderData, int32 InLODIndex)
	{
		return InRenderData.LODRenderData[InLODIndex].SkinWeightVertexBuffer.GetBoneInfluenceType() == UnlimitedBoneInfluence;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedMeshDeformerSelectionRulesTest, "System.Engine.MeshDeformer.Selection.PerLODRules", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinnedMeshDeformerSelectionRulesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshDeformer;
	using namespace UE::MeshDeformer::Private::SelectionTest;

	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	const FSkeletalMeshRenderData* RenderData = Mesh ? Mesh->GetResourceForRendering() : nullptr;
	if (!TestNotNull(TEXT("The skeletal cube loads with render data"), RenderData) || RenderData->LODRenderData.Num() == 0)
	{
		return false;
	}
	UMeshDeformer* Deformer = NewTransientDeformer();
	if (!TestNotNull(TEXT("A concrete mesh deformer class is loaded"), Deformer))
	{
		return false;
	}
	const bool bIsDeformerRequiredForUBI = FGPUBaseSkinVertexFactory::GetAlwaysUseDeformerForUnlimitedBoneInfluences(GShaderPlatformForFeatureLevel[GMaxRHIFeatureLevel]);
	const int32 NumRenderLODs = RenderData->LODRenderData.Num();

	FSkinnedMeshDeformerSelectionParams Params;
	Params.SkinnedAsset = Mesh;
	Params.RenderData = RenderData;
	Params.HostDeformer = Deformer;
	Params.bUseHostDeformer = true;
	Params.MaxLOD = NumRenderLODs - 1;

	{
		const FMeshDeformerSet Set = SelectSkinnedMeshDeformers(Params);
		TestTrue(TEXT("The host deformer is the only deformer"), Set.Deformers.Num() == 1 && Set.Deformers[0] == Deformer);
		TestEqual(TEXT("One entry per render LOD"), Set.DeformerIndexForLOD.Num(), NumRenderLODs);
		for (int32 LODIndex = 0; LODIndex < Set.DeformerIndexForLOD.Num(); ++LODIndex)
		{
			const bool bAllowedByLODInfo = LODIndex >= Mesh->GetLODNum() || Mesh->GetLODInfo(LODIndex)->bAllowMeshDeformer;
			TestEqual(FString::Printf(TEXT("LOD %d uses the requested deformer"), LODIndex), int32(Set.DeformerIndexForLOD[LODIndex]), bAllowedByLODInfo ? 0 : int32(INDEX_NONE));
		}
	}

	// A max LOD below every LOD disables requested deformers; only LODs that require one for unlimited bone influences keep it.
	{
		FSkinnedMeshDeformerSelectionParams NoLODParams = Params;
		NoLODParams.MaxLOD = INDEX_NONE;
		const FMeshDeformerSet Set = SelectSkinnedMeshDeformers(NoLODParams);
		for (int32 LODIndex = 0; LODIndex < Set.DeformerIndexForLOD.Num(); ++LODIndex)
		{
			const bool bRequired = bIsDeformerRequiredForUBI && UsesUnlimitedBoneInfluences(*RenderData, LODIndex);
			TestEqual(FString::Printf(TEXT("LOD %d above the max LOD has no requested deformer"), LODIndex), int32(Set.DeformerIndexForLOD[LODIndex]), bRequired ? 0 : int32(INDEX_NONE));
		}
	}

	// No deformer is selected without a mesh, without render data, or on Nanite skin.
	{
		FSkinnedMeshDeformerSelectionParams Invalid = Params;
		Invalid.SkinnedAsset = nullptr;
		TestEqual(TEXT("No deformer without a mesh"), SelectSkinnedMeshDeformers(Invalid).Deformers.Num(), 0);
		Invalid = Params;
		Invalid.RenderData = nullptr;
		TestEqual(TEXT("No deformer without render data"), SelectSkinnedMeshDeformers(Invalid).Deformers.Num(), 0);
		Invalid = Params;
		Invalid.bNaniteSkinned = true;
		TestEqual(TEXT("No deformer on Nanite skin"), SelectSkinnedMeshDeformers(Invalid).Deformers.Num(), 0);
	}

	// The component must select exactly what the shared rules select, for the r.MeshDeformerMaxLOD and LOD info variations.
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetSkeletalMeshAsset(Mesh);

	IConsoleVariable* MaxLODCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MeshDeformerMaxLOD"));
	if (!TestNotNull(TEXT("r.MeshDeformerMaxLOD exists"), MaxLODCVar))
	{
		return false;
	}
	const int32 SavedMaxLOD = MaxLODCVar->GetInt();
	FSkeletalMeshLODInfo* LOD0Info = Mesh->GetLODInfo(0);
	const bool bSavedAllowMeshDeformer = LOD0Info ? LOD0Info->bAllowMeshDeformer : true;

	struct FVariation
	{
		const TCHAR* Name;
		int32 MaxLODCVarValue;
		bool bAllowMeshDeformerOnLOD0;
	};
	const FVariation Variations[] =
	{
		{ TEXT("default"), -1, true },
		{ TEXT("max LOD 0"), 0, true },
		{ TEXT("LOD 0 disallows deformers"), -1, false },
	};
	for (const FVariation& Variation : Variations)
	{
		MaxLODCVar->Set(Variation.MaxLODCVarValue, ECVF_SetByCode);
		if (LOD0Info)
		{
			LOD0Info->bAllowMeshDeformer = Variation.bAllowMeshDeformerOnLOD0;
		}

		Component->SetMeshDeformer(Deformer);
		const FMeshDeformerInstanceSet& Instances = Component->GetMeshDeformerInstances();

		FSkinnedMeshDeformerSelectionParams SharedParams = Params;
		SharedParams.MaxLOD.Reset();
		const FMeshDeformerSet Set = SelectSkinnedMeshDeformers(SharedParams);

		if (TestEqual(FString::Printf(TEXT("%s: the component creates one instance"), Variation.Name), Instances.DeformerInstances.Num(), 1))
		{
			TestEqual(FString::Printf(TEXT("%s: same number of LODs"), Variation.Name), Instances.InstanceIndexForLOD.Num(), Set.DeformerIndexForLOD.Num());
			for (int32 LODIndex = 0; LODIndex < FMath::Min(Instances.InstanceIndexForLOD.Num(), Set.DeformerIndexForLOD.Num()); ++LODIndex)
			{
				TestEqual(FString::Printf(TEXT("%s: LOD %d index matches the component"), Variation.Name, LODIndex), int32(Instances.InstanceIndexForLOD[LODIndex]), int32(Set.DeformerIndexForLOD[LODIndex]));
			}
		}
		if (!Variation.bAllowMeshDeformerOnLOD0 && Set.DeformerIndexForLOD.Num() > 0)
		{
			const bool bRequired = bIsDeformerRequiredForUBI && UsesUnlimitedBoneInfluences(*RenderData, 0);
			TestEqual(FString::Printf(TEXT("%s: LOD 0 has no requested deformer"), Variation.Name), int32(Set.DeformerIndexForLOD[0]), bRequired ? 0 : int32(INDEX_NONE));
		}
	}

	MaxLODCVar->Set(SavedMaxLOD, ECVF_SetByCode);
	if (LOD0Info)
	{
		LOD0Info->bAllowMeshDeformer = bSavedAllowMeshDeformer;
	}
	Component->UnsetMeshDeformer();

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
