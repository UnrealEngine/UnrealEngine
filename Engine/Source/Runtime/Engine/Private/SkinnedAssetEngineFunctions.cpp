// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinnedAssetEngineFunctions.h"

#include "Animation/AnimStats.h"
#include "AutoRTFM.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/World.h"
#include "LocalVertexFactory.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationTranslationMatrix.h"
#include "PSOPrecache.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalRenderGPUSkin.h"

#if WITH_EDITOR
#include "Engine/SkinnedAssetExtension.h"
#include "GPUSkinVertexFactory.h"
#include "Interfaces/ITargetPlatform.h"
#include "Rendering/SkinDuplicatedVerticesSettings.h"
#include "SkeletalMeshProjectSettings.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkinnedAssetEngineFunctions)

#if INTEL_ISPC
#include "SkinnedAssetEngineFunctions.ispc.generated.h"
static_assert(sizeof(ispc::FTransform) == sizeof(FTransform), "sizeof(ispc::FTransform) != sizeof(FTransform)");
#endif

#if !defined(ANIM_SKINNED_ASSET_ISPC_ENABLED_DEFAULT)
#define ANIM_SKINNED_ASSET_ISPC_ENABLED_DEFAULT 1
#endif

// Support run-time toggling on supported platforms in non-shipping configurations
#if !INTEL_ISPC || UE_BUILD_SHIPPING
static constexpr bool bAnim_SkinnedAsset_ISPC_Enabled = INTEL_ISPC && ANIM_SKINNED_ASSET_ISPC_ENABLED_DEFAULT;
#else
static bool bAnim_SkinnedAsset_ISPC_Enabled = ANIM_SKINNED_ASSET_ISPC_ENABLED_DEFAULT;
static FAutoConsoleVariableRef CVarAnimSkinnedAssetISPCEnabled(TEXT("a.SkinnedAsset.ISPC"), bAnim_SkinnedAsset_ISPC_Enabled, TEXT("Whether to use ISPC optimizations on skinned assets"));
#endif

extern bool bAnim_SkeletalMesh_ISPC_Enabled;

namespace UE::Private::SkinnedAssetEngineFunctions
{
	static bool IsISPCEnabled()
	{
		// By default when ANIM_SKELETAL_MESH_ISPC_ENABLED_DEFAULT and CVarAnimSkeletalMeshISPCEnabled are not set, bAnim_SkeletalMesh_ISPC_Enabled should be true,
		// so when it is false it means one of the two settings are changed. To be backwards compatible, its overridden value takes priority.
		if (!bAnim_SkeletalMesh_ISPC_Enabled)
		{
#if INTEL_ISPC
			static bool bWarningLogged = false;
			if (!bWarningLogged)
			{
				UE_LOGF(
					LogSkinnedAsset,
					Warning,
					"ANIM_SKELETAL_MESH_ISPC_ENABLED_DEFAULT and CVar 'a.SkeletalMesh.ISPC' are deprecated and will be removed in future releases."
						"Please switch to ANIM_SKINNED_ASSET_ISPC_ENABLED_DEFAULT and 'a.SkinnedAsset.ISPC'"
				);
				bWarningLogged = true;
			}
#endif
			return false;
		}

		// No old values detected, use the new setting
		return bAnim_SkinnedAsset_ISPC_Enabled;
	}
}

FSkinnedAssetEngineFunctions::~FSkinnedAssetEngineFunctions() = default;

USkeleton* FSkinnedAssetEngineFunctions::GetSkeleton()
{
	return nullptr;
}

const USkeleton* FSkinnedAssetEngineFunctions::GetSkeleton() const
{
	return nullptr;
}

void FSkinnedAssetEngineFunctions::SetSkeleton(USkeleton* InSkeleton)
{
}

UPhysicsAsset* FSkinnedAssetEngineFunctions::GetPhysicsAsset() const
{
	return nullptr;
}

UPhysicsAsset* FSkinnedAssetEngineFunctions::GetShadowPhysicsAsset() const
{
	return nullptr;
}

TArray<USkeletalMeshSocket*> FSkinnedAssetEngineFunctions::GetActiveSocketList() const
{
	return {};
}

USkeletalMeshSocket* FSkinnedAssetEngineFunctions::FindSocket(FName InSocketName) const
{
	return nullptr;
}

USkeletalMeshSocket* FSkinnedAssetEngineFunctions::FindSocketInfo(FName InSocketName, FTransform& OutTransform, int32& OutBoneIndex, int32& OutIndex) const
{
	OutTransform = FTransform::Identity;
	OutBoneIndex = INDEX_NONE;
	OutIndex = INDEX_NONE;
	return nullptr;
}

UMeshDeformer* FSkinnedAssetEngineFunctions::GetDefaultMeshDeformer() const
{
	return nullptr;
}

UMeshDeformerCollection* FSkinnedAssetEngineFunctions::GetTargetMeshDeformers() const
{
	return nullptr;
}

void FSkinnedAssetEngineFunctions::PostLoad()
{
	USkinnedAsset& Asset = GetOwner();

	if (IsResourcePSOPrecachingEnabled() &&
		Asset.GetResourceForRendering() != nullptr)
	{
		// Assume GPU skinning when precaching PSOs
		bool bCPUSkin = false;
		ERHIFeatureLevel::Type FeatureLevel = Asset.GetWorld() ? Asset.GetWorld()->GetFeatureLevel() : GMaxRHIFeatureLevel;
		int32 MinLODIndex = Asset.GetMinLodIdx();

		FPSOPrecacheVertexFactoryDataPerMaterialIndexList VFsPerMaterials;
		GetVertexFactoryTypesPerMaterialIndex(VFsPerMaterials, nullptr, MinLODIndex, bCPUSkin, FeatureLevel);
		bool bAnySectionCastsShadows = Asset.GetResourceForRendering()->AnyRenderSectionCastsShadows(MinLODIndex);

		// Precache using default material & PSO precache params but mark movable
		const TArray<FSkeletalMaterial>& Materials = Asset.GetMaterials();
		FPSOPrecacheParams PrecachePSOParams;
		PrecachePSOParams.SetMovable(IsMovableForPSOPrecache(EComponentMobility::Movable));
		PrecachePSOParams.bCastShadow = bAnySectionCastsShadows;

		TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
		for (auto VFsPerMaterial : VFsPerMaterials)
		{
			UMaterialInterface* MaterialInterface = Materials[VFsPerMaterial.MaterialIndex].MaterialInterface;
			if (MaterialInterface)
			{
				MaterialInterface->PrecachePSOs(VFsPerMaterial.VertexFactoryDataList, PrecachePSOParams, EPSOPrecachePriority::Medium, MaterialPSOPrecacheRequestIDs);
			}
		}
	}
}

FMatrix FSkinnedAssetEngineFunctions::GetComposedRefPoseMatrix(FName InBoneName) const
{
	FMatrix LocalPose(FMatrix::Identity);

	if (InBoneName != NAME_None)
	{
		const USkinnedAsset& Asset = GetOwner();
		int32 BoneIndex = Asset.GetRefSkeleton().FindBoneIndex(InBoneName);
		if (BoneIndex != INDEX_NONE)
		{
			return Asset.GetComposedRefPoseMatrix(BoneIndex);
		}
		else
		{
			USkeletalMeshSocket const* Socket = FindSocket(InBoneName);

			if (Socket != nullptr)
			{
				BoneIndex = Asset.GetRefSkeleton().FindBoneIndex(Socket->BoneName);

				if (BoneIndex != INDEX_NONE)
				{
					const FRotationTranslationMatrix SocketMatrix(Socket->RelativeRotation, Socket->RelativeLocation);
					LocalPose = SocketMatrix * Asset.GetComposedRefPoseMatrix(BoneIndex);
				}
			}
		}
	}

	return LocalPose;
}

void FSkinnedAssetEngineFunctions::FillComponentSpaceTransforms(const TArray<FTransform>& InBoneSpaceTransforms,
																const TArray<FBoneIndexType>& InFillComponentSpaceTransformsRequiredBones,
																TArray<FTransform>& OutComponentSpaceTransforms) const
{
	ANIM_MT_SCOPE_CYCLE_COUNTER(FillComponentSpaceTransforms, !IsInGameThread());

	const FReferenceSkeleton& RefSkeleton = GetOwner().GetRefSkeleton();

	// right now all this does is populate DestSpaceBases
	checkf(RefSkeleton.GetNum() == InBoneSpaceTransforms.Num(),
		TEXT("RefSkeleton bone count (%d) and input bone transforms array count (%d) mismatches. Skinned Asset: [%s]"), RefSkeleton.GetNum(), InBoneSpaceTransforms.Num(), *GetOwner().GetPathName());
	checkf(RefSkeleton.GetNum() == OutComponentSpaceTransforms.Num(),
		TEXT("RefSkeleton bone count (%d) and output bone transforms array count (%d) mismatches. Skinned Asset: [%s]"), RefSkeleton.GetNum(), OutComponentSpaceTransforms.Num(), *GetOwner().GetPathName());

	const int32 NumBones = InBoneSpaceTransforms.Num();

	if (!NumBones)
	{
		return;
	}

#if DO_GUARD_SLOW
	/** Keep track of which bones have been processed for fast look up */
	TArray<uint8, TInlineAllocator<256>> BoneProcessed;
	BoneProcessed.AddZeroed(NumBones);
#endif

	const FTransform* LocalTransformsData = InBoneSpaceTransforms.GetData();
	FTransform* ComponentSpaceData = OutComponentSpaceTransforms.GetData();

	// First bone (if we have one) is always root bone, and it doesn't have a parent.
	{
		check(InFillComponentSpaceTransformsRequiredBones.Num() == 0 || InFillComponentSpaceTransformsRequiredBones[0] == 0);
		OutComponentSpaceTransforms[0] = InBoneSpaceTransforms[0];

#if DO_GUARD_SLOW
		// Mark bone as processed
		BoneProcessed[0] = 1;
#endif
	}

	if (UE::Private::SkinnedAssetEngineFunctions::IsISPCEnabled())
	{
#if INTEL_ISPC
		// Disable validation as open writes can cause false-positives with
		// the AutoRTFM sanitizer.
		UE_AUTORTFM_OPEN_NO_SANITIZE
		{
			AutoRTFM::RecordOpenWrite(
				ComponentSpaceData,
				OutComponentSpaceTransforms.Num() * sizeof(FTransform));
			ispc::FillComponentSpaceTransforms(
				reinterpret_cast<ispc::FTransform*>(ComponentSpaceData),
				reinterpret_cast<const ispc::FTransform*>(LocalTransformsData),
				InFillComponentSpaceTransformsRequiredBones.GetData(),
				reinterpret_cast<const uint8*>(RefSkeleton.GetRefBoneInfo().GetData()),
				sizeof(FMeshBoneInfo),
				offsetof(FMeshBoneInfo, ParentIndex),
				InFillComponentSpaceTransformsRequiredBones.Num());
		};
#endif
	}
	else
	{
		for (int32 i = 1; i < InFillComponentSpaceTransformsRequiredBones.Num(); i++)
		{
			const int32 BoneIndex = InFillComponentSpaceTransformsRequiredBones[i];
			FTransform* SpaceBase = ComponentSpaceData + BoneIndex;

			FPlatformMisc::Prefetch(SpaceBase);

#if DO_GUARD_SLOW
			// Mark bone as processed
			BoneProcessed[BoneIndex] = 1;
#endif
			// For all bones below the root, final component-space transform is relative transform * component-space transform of parent.
			const int32 ParentIndex = RefSkeleton.GetParentIndex(BoneIndex);
			FTransform* ParentSpaceBase = ComponentSpaceData + ParentIndex;
			FPlatformMisc::Prefetch(ParentSpaceBase);

#if DO_GUARD_SLOW
			// Check the precondition that Parents occur before Children in the RequiredBones array.
			checkSlow(BoneProcessed[ParentIndex] == 1);
#endif
			FTransform::Multiply(SpaceBase, LocalTransformsData + BoneIndex, ParentSpaceBase);

			SpaceBase->NormalizeRotation();

			checkSlow(SpaceBase->IsRotationNormalized());
			checkSlow(!SpaceBase->ContainsNaN());
		}
	}
}

void FSkinnedAssetEngineFunctions::GetVertexFactoryTypesPerMaterialIndex(FPSOPrecacheVertexFactoryDataPerMaterialIndexList& OutList,
	USkinnedMeshComponent* SkinnedMeshComponent, int32 MinLODIndex, bool bCPUSkin, ERHIFeatureLevel::Type FeatureLevel)
{
	USkinnedAsset& Asset = GetOwner();

	FSkeletalMeshRenderData* SkelMeshRenderData = Asset.GetResourceForRendering();
	for (int32 LODIndex = MinLODIndex; LODIndex < SkelMeshRenderData->LODRenderData.Num(); LODIndex++)
	{
		FSkeletalMeshLODRenderData& LODRenderData = SkelMeshRenderData->LODRenderData[LODIndex];
		const FSkeletalMeshLODInfo& Info = *(Asset.GetLODInfo(LODIndex));

		// Check all render sections for the used material indices
		for (int32 SectionIndex = 0; SectionIndex < LODRenderData.RenderSections.Num(); SectionIndex++)
		{
			FSkelMeshRenderSection& RenderSection = LODRenderData.RenderSections[SectionIndex];

			// By default use the material index of the render section
			uint16 MaterialIndex = RenderSection.MaterialIndex;

			// Can be remapped by the LODInfo
			if (SectionIndex < Info.LODMaterialMap.Num() && Asset.IsValidMaterialIndex(Info.LODMaterialMap[SectionIndex]))
			{
				MaterialIndex = Info.LODMaterialMap[SectionIndex];
				MaterialIndex = FMath::Clamp(MaterialIndex, 0, Asset.GetNumMaterials());
			}

			FPSOPrecacheVertexFactoryDataPerMaterialIndex* VFsPerMaterial = OutList.FindByPredicate(
				[MaterialIndex](const FPSOPrecacheVertexFactoryDataPerMaterialIndex& Other) { return Other.MaterialIndex == MaterialIndex; });
			if (VFsPerMaterial == nullptr)
			{
				VFsPerMaterial = &OutList.AddDefaulted_GetRef();
				VFsPerMaterial->MaterialIndex = MaterialIndex;
			}

			// Find all the possible used vertex factory types needed to render this render section
			if (bCPUSkin)
			{
				// Force static from GPU point of view
				const FVertexFactoryType* CPUSkinVFType = &FLocalVertexFactory::StaticType;
				bool bSupportsManualVertexFetch = CPUSkinVFType->SupportsManualVertexFetch(FeatureLevel);
				if (!bSupportsManualVertexFetch)
				{
					FVertexDeclarationElementList VertexElements;
					bool bOverrideColorVertexBuffer = false;
					FLocalVertexFactory::FDataType Data;
					LODRenderData.StaticVertexBuffers.InitComponentVF(nullptr /*VertexFactory*/, 0, bOverrideColorVertexBuffer, Data);
					FLocalVertexFactory::GetVertexElements(FeatureLevel, EVertexInputStreamType::Default, bSupportsManualVertexFetch, Data, VertexElements);
					VFsPerMaterial->VertexFactoryDataList.AddUnique(FPSOPrecacheVertexFactoryData(CPUSkinVFType, VertexElements));
				}
				else
				{
					VFsPerMaterial->VertexFactoryDataList.AddUnique(FPSOPrecacheVertexFactoryData(CPUSkinVFType));
				}
			}
			else
			{
				// Add all the vertex factories which can be used for gpu skinning
				FSkeletalMeshObjectGPUSkin::GetUsedVertexFactoryData(SkelMeshRenderData, LODIndex, SkinnedMeshComponent, RenderSection, FeatureLevel, VFsPerMaterial->VertexFactoryDataList);
			}
		}
	}
}

#if WITH_EDITOR

FSkinnedAssetBuildSettings FSkinnedAssetEngineFunctions::MakeBuildSettings(const ITargetPlatform& TargetPlatform)
{
	FSkinnedAssetBuildSettings Settings;
	const FName IniPlatformName(*TargetPlatform.IniPlatformName());
	Settings.MaxGPUSkinBones = FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(IniPlatformName);
	Settings.DefaultBoneInfluenceLimit = FSkeletalMeshProjectSettings::GetDefaultBoneInfluenceLimitForKey(IniPlatformName);
	Settings.bUnlimitedBoneInfluences = FGPUBaseSkinVertexFactory::GetUnlimitedBoneInfluences(&TargetPlatform);
	Settings.bStoreDuplicatedVertices = FSkinDuplicatedVerticesSettings::StoreForAllSections();
	return Settings;
}

#endif // WITH_EDITOR

USkeleton* FSkeletalMeshEngineFunctions::GetSkeleton()
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetSkeleton();
}

const USkeleton* FSkeletalMeshEngineFunctions::GetSkeleton() const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetSkeleton();
}

void FSkeletalMeshEngineFunctions::SetSkeleton(USkeleton* InSkeleton)
{
	GetOwner().GetPartial<FSkeletalMeshEngineData>().SetSkeleton(InSkeleton);
}

UPhysicsAsset* FSkeletalMeshEngineFunctions::GetPhysicsAsset() const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetPhysicsAsset();
}

UPhysicsAsset* FSkeletalMeshEngineFunctions::GetShadowPhysicsAsset() const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetShadowPhysicsAsset();
}

TArray<USkeletalMeshSocket*> FSkeletalMeshEngineFunctions::GetActiveSocketList() const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetActiveSocketList();
}

USkeletalMeshSocket* FSkeletalMeshEngineFunctions::FindSocket(FName InSocketName) const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().FindSocket(InSocketName);
}

USkeletalMeshSocket* FSkeletalMeshEngineFunctions::FindSocketInfo(FName InSocketName, FTransform& OutTransform, int32& OutBoneIndex, int32& OutIndex) const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().FindSocketInfo(InSocketName, OutTransform, OutBoneIndex, OutIndex);
}

UMeshDeformer* FSkeletalMeshEngineFunctions::GetDefaultMeshDeformer() const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetDefaultMeshDeformer();
}

UMeshDeformerCollection* FSkeletalMeshEngineFunctions::GetTargetMeshDeformers() const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetTargetMeshDeformers();
}
