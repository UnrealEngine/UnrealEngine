// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/AnimBankMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Elements/SMInstance/SMInstanceElementData.h" // For SMInstanceElementDataUtil::SMInstanceElementsEnabled
#include "Elements/SMInstance/SMInstanceElementId.h"
#include "Engine/StaticMesh.h"
#include "HitProxies.h"
#include "NaniteSceneProxy.h"
#include "PrimitiveSceneInfo.h"
#include "Rendering/RenderCommandPipes.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SceneInterface.h"
#include "SkeletalRenderPublic.h"
#include "SkinningDefinitions.h"
#include "SkinnedMeshSceneProxyDesc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimBankMeshComponent)

static TAutoConsoleVariable<int32> CVarAnimBankForceRefPose(
	TEXT("r.AnimBank.ForceRefPose"),
	0,
	TEXT("Whether to force ref pose for instanced skinned meshes"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarAnimBankSampledBounds(
	TEXT("r.AnimBank.SampledBounds"),
	1,
	TEXT("Whether to use sampled bounds for anim bank meshes"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}),
	ECVF_RenderThreadSafe
);

class FAnimBankMeshSceneProxy : public Nanite::FSkinnedSceneProxy
{
public:
	using Super = Nanite::FSkinnedSceneProxy;

	FAnimBankMeshSceneProxy(const Nanite::FMaterialAudit& MaterialAudit, UAnimBankMeshComponent* InComponent, FSkeletalMeshRenderData* InRenderData)
	: Super(MaterialAudit, InComponent, InRenderData, false /* bAllowScale */)
	, AnimationMinScreenSize(InComponent->AnimationMinScreenSize)
	{
	#if WITH_EDITOR
		const bool bSupportInstancePicking = HasPerInstanceHitProxies() && SMInstanceElementDataUtil::SMInstanceElementsEnabled();
		HitProxyMode = bSupportInstancePicking ? EHitProxyMode::PerInstance : EHitProxyMode::MaterialSection;

		if (HitProxyMode == EHitProxyMode::PerInstance)
		{
			bHasSelectedInstances = InComponent->SelectedInstances.Find(true) != INDEX_NONE;
			if (bHasSelectedInstances)
			{
				// If we have selected indices, mark scene proxy as selected.
				SetSelection_GameThread(true);
			}
		}
	#endif

		MeshBounds = InComponent->GetSkinnedAsset()->GetBounds();

		FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
		FInstanceSceneDataBuffers::FWriteView ProxyData = InstanceSceneDataBuffersImpl.BeginWriteAccess(AccessTag);

		const bool bForceRefPose = CVarAnimBankForceRefPose.GetValueOnAnyThread() != 0;
		const bool bUseAnimBank = !bForceRefPose && InComponent->AnimBankItems.Num() > 0;

		ProxyData.Flags.bHasPerInstanceHierarchyOffset = false;
		ProxyData.Flags.bHasPerInstanceLocalBounds = bUseAnimBank && InComponent->AnimBankItems.Num() > 1;
		ProxyData.Flags.bHasPerInstanceDynamicData = false;
		ProxyData.Flags.bHasPerInstanceSkinningData = true;
	#if WITH_EDITOR
		ProxyData.Flags.bHasPerInstanceEditorData = false;// GIsEditor != 0 && HasPerInstanceHitProxies();
	#endif

		const int32 InstanceCount = InComponent->GetInstanceCount();

		InstanceTransforms.Reset(InstanceCount);
		if (ProxyData.Flags.bHasPerInstanceLocalBounds)
		{
			InstanceBounds.Reset(InstanceCount);
		}
		else if (bUseAnimBank && InComponent->AnimBankItems.Num() == 1)
		{
			// No use wasting memory/perf with per-instance local bounds if they all point to the same anim bank sequence
			const FAnimBankItem& BankItem = InComponent->AnimBankItems[0];
			if (BankItem.BankAsset != nullptr && CVarAnimBankSampledBounds.GetValueOnAnyThread() != 0)
			{
				const FAnimBankData& BankData = BankItem.BankAsset->GetData();
				if (BankItem.SequenceIndex < BankData.Entries.Num())
				{
					MeshBounds = BankData.Entries[BankItem.SequenceIndex].SampledBounds;
				}
			}
		}

		ProxyData.InstanceSkinningData.SetNumUninitialized(InstanceCount);

		for (int32 InstanceIndex = 0; InstanceIndex < InstanceCount; ++InstanceIndex)
		{
			const FAnimBankMeshInstanceData& Instance = InComponent->InstanceData[InstanceIndex];

			if (ProxyData.Flags.bHasPerInstanceLocalBounds)
			{
				FRenderBounds& SampledBounds = InstanceBounds.Emplace_GetRef(MeshBounds);

				if (Instance.BankIndex < uint32(InComponent->AnimBankItems.Num()))
				{
					const FAnimBankItem& BankItem = InComponent->AnimBankItems[Instance.BankIndex];
					if (BankItem.BankAsset != nullptr)
					{
						const FAnimBankData& BankData = BankItem.BankAsset->GetData();
						if (BankItem.SequenceIndex < BankData.Entries.Num())
						{
							SampledBounds = BankData.Entries[BankItem.SequenceIndex].SampledBounds;
						}
					}
				}
			}

			InstanceTransforms.Emplace(FRenderTransform(Instance.Transform));
			ProxyData.InstanceSkinningData[InstanceIndex] = Instance.BankIndex * MaxBoneTransformCount * 2u /* Current and Previous */;
		}

		InstanceSceneDataBuffersImpl.EndWriteAccess(AccessTag);

		// Nanite supports the GPUScene instance data buffer.
		SetupInstanceSceneDataBuffers(&InstanceSceneDataBuffersImpl);

		// Note: ideally this would be picked up from the Flags.bHasPerInstanceDynamicData above, but that path is not great at the moment.
		bAlwaysHasVelocity = true;

		if (bUseAnimBank)
		{
			static FGuid AnimBankGPUProviderId(ANIM_BANK_GPU_TRANSFORM_PROVIDER_GUID);
			static FGuid AnimBankCPUProviderId(ANIM_BANK_CPU_TRANSFORM_PROVIDER_GUID);

			static const auto AnimBankGPUVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.AnimBank.GPU"));
			if (AnimBankGPUVar && AnimBankGPUVar->GetValueOnAnyThread() == 1)
			{
				TransformProviderId = AnimBankGPUProviderId;
			}
			else
			{
				TransformProviderId = AnimBankCPUProviderId;
			}

			AnimBankItems = InComponent->AnimBankItems;
			AnimBankIds.Reset(AnimBankItems.Num());
			AnimBankHandles.Reset(AnimBankItems.Num());
			UniqueAnimationCount = AnimBankItems.Num();
		}
		else
		{
			UniqueAnimationCount = 1; // Ref Pose
			static FGuid RefPoseProviderId(REF_POSE_TRANSFORM_PROVIDER_GUID);
			TransformProviderId = RefPoseProviderId;
		}
	}

	virtual ~FAnimBankMeshSceneProxy()
	{
	}

	virtual void OnTransformChanged(FRHICommandListBase& RHICmdList) override
	{
		Super::OnTransformChanged(RHICmdList);

		FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
		FInstanceSceneDataBuffers::FWriteView ProxyData = InstanceSceneDataBuffersImpl.BeginWriteAccess(AccessTag);

		InstanceSceneDataBuffersImpl.SetPrimitiveLocalToWorld(GetLocalToWorld(), AccessTag);

		const FRenderTransform& PrimitiveToRelativeWorld = InstanceSceneDataBuffersImpl.GetPrimitiveToRelativeWorld(AccessTag);

		const int32 InstanceCount = InstanceTransforms.Num();
		ProxyData.InstanceToPrimitiveRelative.Reset(InstanceCount);
		if (ProxyData.Flags.bHasPerInstanceLocalBounds)
		{
			ProxyData.InstanceLocalBounds.Reset(InstanceCount);
		}

		for (int32 InstanceIndex = 0; InstanceIndex < InstanceCount; ++InstanceIndex)
		{
			FRenderTransform InstanceToPrimitiveRelativeWorld = InstanceTransforms[InstanceIndex] * PrimitiveToRelativeWorld;
			
			// Remove shear
			InstanceToPrimitiveRelativeWorld.Orthogonalize();

			//FRenderTransform& PrevInstanceToPrimitiveRelative = ProxyData.PrevInstanceToPrimitiveRelative.Emplace_GetRef();
			//PrevInstanceToPrimitiveRelative = InstanceToPrimitiveRelative;

			ProxyData.InstanceToPrimitiveRelative.Emplace(InstanceToPrimitiveRelativeWorld);

			if (ProxyData.Flags.bHasPerInstanceLocalBounds)
			{
				ProxyData.InstanceLocalBounds.Emplace(InstanceBounds[InstanceIndex]);
			}
		}

		if (!ProxyData.Flags.bHasPerInstanceLocalBounds)
		{
			if (InstanceCount > 0)
			{
				ProxyData.InstanceLocalBounds.SetNum(1);
				ProxyData.InstanceLocalBounds[0] = MeshBounds;
			}
			else
			{
				ProxyData.InstanceLocalBounds.SetNum(0);
			}
		}

		InstanceSceneDataBuffersImpl.EndWriteAccess(AccessTag);
	}

	virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override
	{
		Super::CreateRenderThreadResources(RHICmdList);

		TArray<FAnimBankDesc> Descs;
		Descs.Reserve(AnimBankItems.Num());

		for (const FAnimBankItem& Item : AnimBankItems)
		{
			if (Item.BankAsset == nullptr || SkinnedAsset == nullptr)
			{
				Descs.Emplace(FAnimBankDesc());
				continue;
			}

			const FAnimBankData& BankData = Item.BankAsset->GetData();

			if (Item.SequenceIndex >= BankData.Entries.Num())
			{
				Descs.Emplace(FAnimBankDesc());
				continue;
			}

			const FAnimBankEntry& BankEntry = BankData.Entries[Item.SequenceIndex];

			FAnimBankDesc& Desc = Descs.Emplace_GetRef();

			Desc.BankAsset		= MakeWeakObjectPtr(Item.BankAsset);
			Desc.SequenceIndex	= Item.SequenceIndex;
			Desc.Asset			= MakeWeakObjectPtr(SkinnedAsset);
			Desc.Position		= BankEntry.Position;
			Desc.PlayRate		= BankEntry.PlayRate;
			Desc.bLooping		= BankEntry.IsLooping()   ? 1 : 0;
			Desc.bAutoStart		= BankEntry.IsAutoStart() ? 1 : 0;
		}

		AnimBankHandles = GetScene().RegisterAnimBank(Descs);
		AnimBankIds.Reset(AnimBankHandles.Num());
		for (const FAnimBankRecordHandle& Handle : AnimBankHandles)
		{
			AnimBankIds.Emplace((uint64)Handle.Id);
		}
	}

	virtual void DestroyRenderThreadResources() override
	{
		GetScene().UnregisterAnimBank(AnimBankHandles);
		AnimBankHandles.Reset();
		AnimBankIds.Reset();
		Super::DestroyRenderThreadResources();
	}

	virtual const TConstArrayView<uint64> GetAnimationProviderData(bool& bOutValid) const override
	{
		bOutValid = (AnimBankIds.Num() == UniqueAnimationCount);
		return AnimBankIds;
	}

	// FSkinnedSceneProxy interface
	virtual float GetAnimationMinScreenSize() const  override { return AnimationMinScreenSize; }

public:
	// FPrimitiveSceneProxy interface.
	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

private:
	FInstanceSceneDataBuffers InstanceSceneDataBuffersImpl;

	TArray<FRenderTransform> InstanceTransforms;
	TArray<FRenderBounds> InstanceBounds;
	FRenderBounds MeshBounds;

	TArray<uint64> AnimBankIds;
	TArray<FAnimBankRecordHandle> AnimBankHandles;
	TArray<FAnimBankItem> AnimBankItems;
	uint64 BankRegistration = 0;
	float AnimationMinScreenSize = 0.0f;
};

/** 
* Stores the updated matrices needed to skin the verts.
* Created by the game thread and sent to the rendering thread as an update 
*/
class FAnimBankMeshData
{
public:
	FAnimBankMeshData(
		const USkinnedAsset* InSkinnedAsset,
		TConstArrayView<FAnimBankItem> AnimBankItems,
		int32 InLODIndex,
		EPreviousBoneTransformUpdateMode InPreviousBoneTransformUpdateMode
	);

	virtual ~FAnimBankMeshData();

	// Current reference pose to local space transforms
	TArray<FMatrix44f> ReferenceToLocal;

	// Previous reference pose to local space transforms
	TArray<FMatrix44f> PrevReferenceToLocal;

	TArray<FMatrix3x4> CurrentBoneTransforms;
	TArray<FMatrix3x4> PreviousBoneTransforms;

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST) 
	// Component space bone transforms
	TArray<FTransform> ComponentSpaceTransforms;
#endif

	// Current LOD for bones being updated
	int32 LODIndex;

	// Returns the size of memory allocated by render data
	void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize);

private:

	enum class ETransformsToUpdate
	{
		Current,
		Previous,
	};
};

FAnimBankMeshData::FAnimBankMeshData(
	const USkinnedAsset* InSkinnedAsset,
	TConstArrayView<FAnimBankItem> AnimBankItems,
	int32 InLODIndex,
	EPreviousBoneTransformUpdateMode InPreviousBoneTransformUpdateMode
)
:	LODIndex(InLODIndex)
{
	int32 BoneCount = InSkinnedAsset->GetSkeleton()->GetReferenceSkeleton().GetRawBoneNum();
	ReferenceToLocal.SetNumUninitialized(BoneCount);
	for (int32 TransformIndex = 0; TransformIndex < BoneCount; ++TransformIndex)
	{
		ReferenceToLocal[TransformIndex].SetIdentity();
	}

	const int64 ReferenceToLocalCount = int64(ReferenceToLocal.Num());
	const FMatrix44f* ReferenceToLocalPtr = ReferenceToLocal.GetData();

	const int32 UniqueAnimationCount = FMath::Max(AnimBankItems.Num(), 1 /* Ref Pose */);

	CurrentBoneTransforms.SetNumUninitialized(BoneCount * UniqueAnimationCount);
	FMatrix3x4* CurrentBoneTransformsPtr = CurrentBoneTransforms.GetData();
	TransposeTransforms(CurrentBoneTransformsPtr, ReferenceToLocalPtr, ReferenceToLocalCount);

	// TODO: Temp, optimize out
	for (int32 AnimationIndex = 1; AnimationIndex < UniqueAnimationCount; ++AnimationIndex)
	{
		FMemory::Memcpy(CurrentBoneTransformsPtr + (BoneCount * AnimationIndex), CurrentBoneTransformsPtr, sizeof(FMatrix3x4) * BoneCount);
	}

	PrevReferenceToLocal = ReferenceToLocal;
	PreviousBoneTransforms = CurrentBoneTransforms;

#if 0
	UpdateRefToLocalMatrices(ReferenceToLocal, InComponent, InRenderData, LODIndex);
	UpdateBonesRemovedByLOD(ReferenceToLocal, InComponent, ETransformsToUpdate::Current);

	switch (InPreviousBoneTransformUpdateMode)
	{
	case EPreviousBoneTransformUpdateMode::None:
		// Use previously uploaded buffer
		// TODO: Nanite-Skinning, optimize scene extension upload to keep cached GPU representation using PreviousBoneTransformRevisionNumber
		// For now we'll just redundantly update and upload previous transforms
		UpdatePreviousRefToLocalMatrices(PrevReferenceToLocal, InComponent, InRenderData, LODIndex);
		UpdateBonesRemovedByLOD(PrevReferenceToLocal, InComponent, ETransformsToUpdate::Previous);
		break;

	case EPreviousBoneTransformUpdateMode::UpdatePrevious:
		UpdatePreviousRefToLocalMatrices(PrevReferenceToLocal, InComponent, InRenderData, LODIndex);
		UpdateBonesRemovedByLOD(PrevReferenceToLocal, InComponent, ETransformsToUpdate::Previous);
		break;

	case EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious:
		// TODO: Nanite-Skinning likely possible we can just return ReferenceToLocal here rather than cloning it into previous
		// Need to make sure it's safe when next update mode = None
		PrevReferenceToLocal = ReferenceToLocal;
		break;
	}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	ComponentSpaceTransforms = InComponent->GetComponentSpaceTransforms();
#endif
#endif
}

FAnimBankMeshData::~FAnimBankMeshData() = default;

void FAnimBankMeshData::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(*this));
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(ReferenceToLocal.GetAllocatedSize());
}

class FAnimBankMeshObject : public FSkeletalMeshObject
{
public:
	FAnimBankMeshObject(const FSkinnedMeshSceneProxyDesc& InMeshDesc, TConstArrayView<FAnimBankItem> InAnimBankItems, FSkeletalMeshRenderData* InRenderData, ERHIFeatureLevel::Type InFeatureLevel)
		: FSkeletalMeshObject(InMeshDesc, InRenderData, InFeatureLevel)
		, AnimBankItems(InAnimBankItems)
	{
		for (int32 LODIndex = 0; LODIndex < InRenderData->LODRenderData.Num(); ++LODIndex)
		{
			new(LODs) FAnimBankMeshObjectLOD(InFeatureLevel, InRenderData, LODIndex);
		}

		InitResources(InMeshDesc);
	}

	FAnimBankMeshObject(USkinnedMeshComponent* InComponent, FSkeletalMeshRenderData* InRenderData, ERHIFeatureLevel::Type InFeatureLevel)
	: FAnimBankMeshObject(FSkinnedMeshSceneProxyDesc(InComponent), CastChecked<UAnimBankMeshComponent>(InComponent)->AnimBankItems, InRenderData, InFeatureLevel)
	{
	}

	virtual ~FAnimBankMeshObject()
	{
		delete DynamicData;
	}

	virtual void InitResources(const FSkinnedMeshSceneProxyDesc& InMeshDesc) override
	{
		for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
		{
			FAnimBankMeshObjectLOD& LOD = LODs[LODIndex];

			// Skip LODs that have their render data stripped
			if (LOD.RenderData->LODRenderData[LODIndex].GetNumVertices() > 0)
			{
				const FSkelMeshComponentLODInfo* InitLODInfo = nullptr;
				if (InMeshDesc.LODInfo.IsValidIndex(LODIndex))
				{
					InitLODInfo = &InMeshDesc.LODInfo[LODIndex];
				}

				LOD.InitResources(InitLODInfo);
			}
		}
	}

	virtual void ReleaseResources() override
	{
		for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
		{
			FAnimBankMeshObjectLOD& LOD = LODs[LODIndex];
			LOD.ReleaseResources();
		}
	}
	
	virtual void Update(
		int32 LODIndex,
		const FSkinnedMeshSceneProxyDynamicData& InDynamicData,
		const FPrimitiveSceneProxy* InSceneProxy,
		const USkinnedAsset* InSkinnedAsset,
		const FMorphTargetWeightMap& InActiveMorphTargets,
		const TArray<float>& MorphTargetWeights,
		EPreviousBoneTransformUpdateMode PreviousBoneTransformUpdateMode,
		const FExternalMorphWeightData& InExternalMorphWeightData) override
	{
		// Create the new dynamic data for use by the rendering thread
		// this data is only deleted when another update is sent
		FAnimBankMeshData* NewDynamicData = new FAnimBankMeshData(InSkinnedAsset, AnimBankItems, LODIndex, PreviousBoneTransformUpdateMode);

		uint64 FrameNumberToPrepare = GFrameCounter;
		uint32 RevisionNumber = 0;

		if (InSceneProxy)
		{
			RevisionNumber = InDynamicData.GetBoneTransformRevisionNumber();
		}

		// Queue a call to update this data
		{
			FAnimBankMeshObject* MeshObject = this;
			ENQUEUE_RENDER_COMMAND(SkelMeshObjectUpdateDataCommand)(UE::RenderCommandPipe::SkeletalMesh,
				[MeshObject, FrameNumberToPrepare, RevisionNumber, NewDynamicData](FRHICommandList& RHICmdList)
				{
					FScopeCycleCounter Context(MeshObject->GetStatId());
					MeshObject->UpdateDynamicData_RenderThread(RHICmdList, NewDynamicData, FrameNumberToPrepare, RevisionNumber);
				}
			);
		}
	}

	void UpdateDynamicData_RenderThread(
		FRHICommandList& RHICmdList,
		FAnimBankMeshData* InDynamicData,
		uint64 FrameNumberToPrepare,
		uint32 RevisionNumber
	)
	{
		// We should be done with the old data at this point
		delete DynamicData;

		// Update with new data
		DynamicData = InDynamicData;
		check(DynamicData);

		check(IsInParallelRenderingThread());
	}

	virtual const FVertexFactory* GetSkinVertexFactory(const FSceneView* View, int32 LODIndex, int32 ChunkIdx, ESkinVertexFactoryMode VFMode = ESkinVertexFactoryMode::Default) const override
	{
		check(LODs.IsValidIndex(LODIndex));
		return nullptr;
		//return &LODs[LODIndex].VertexFactory;
	}

	virtual const FVertexFactory* GetStaticSkinVertexFactory(int32 LODIndex, int32 ChunkIdx, ESkinVertexFactoryMode VFMode = ESkinVertexFactoryMode::Default) const override
	{
		check(LODs.IsValidIndex(LODIndex));
		return nullptr;
		//return &LODs[LODIndex].VertexFactory;
	}

	virtual TArray<FTransform>* GetComponentSpaceTransforms() const override
	{
	#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		if (DynamicData)
		{
			return &(DynamicData->ComponentSpaceTransforms);
		}
		else
	#endif
		{
			return nullptr;
		}
	}

	virtual const TArray<FMatrix44f>& GetReferenceToLocalMatrices() const override
	{
		return DynamicData->ReferenceToLocal;
	}

	virtual const TArray<FMatrix44f>& GetPrevReferenceToLocalMatrices() const override
	{
		return DynamicData->PrevReferenceToLocal;
	}

	const TArray<FMatrix3x4>* GetCurrentBoneTransforms() const override
	{
		return &DynamicData->CurrentBoneTransforms;
	}

	const TArray<FMatrix3x4>* GetPreviousBoneTransforms() const override
	{
		return &DynamicData->PreviousBoneTransforms;
	}

	virtual int32 GetLOD() const override
	{
		// WorkingMinDesiredLODLevel can be a LOD that's not loaded, so need to clamp it to the first loaded LOD
		return 0;
		//return FMath::Max<int32>(WorkingMinDesiredLODLevel, SkeletalMeshRenderData->CurrentFirstLODIdx);
		/*if (DynamicData)
		{
			return DynamicData->LODIndex;
		}
		else
		{
			return 0;
		}*/
	}

	virtual bool HaveValidDynamicData() const override
	{
		return (DynamicData != nullptr);
	}

	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(*this));

		if (DynamicData)
		{
			DynamicData->GetResourceSizeEx(CumulativeResourceSize);
		}

		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(LODs.GetAllocatedSize());

		for (int32 Index = 0; Index < LODs.Num(); ++Index)
		{
			LODs[Index].GetResourceSizeEx(CumulativeResourceSize);
		}
	}

	virtual void UpdateSkinWeightBuffer(const TArrayView<const FSkelMeshComponentLODInfo> InLODInfo) override
	{
		for (int32 LODIndex = 0; LODIndex < LODs.Num(); ++LODIndex)
		{
			FAnimBankMeshObjectLOD& LOD = LODs[LODIndex];

			// Skip LODs that have their render data stripped
			if (LOD.RenderData->LODRenderData[LODIndex].GetNumVertices() > 0)
			{
				const FSkelMeshComponentLODInfo* UpdateLODInfo = nullptr;
				if (InLODInfo.IsValidIndex(LODIndex))
				{
					UpdateLODInfo = &InLODInfo[LODIndex];
				}

				LOD.UpdateSkinWeights(UpdateLODInfo);
			}
		}
	}

	virtual bool IsNaniteMesh() const override { return true; }

private:
	FAnimBankMeshData* DynamicData = nullptr;

	struct FAnimBankMeshObjectLOD
	{
		const FSkeletalMeshRenderData* RenderData;
		int32 LODIndex;
		bool bInitialized;

		FAnimBankMeshObjectLOD(ERHIFeatureLevel::Type InFeatureLevel, const FSkeletalMeshRenderData* InRenderData, int32 InLOD)
		: RenderData(InRenderData)
		, LODIndex(InLOD)
		, bInitialized(false)
		{
		}

		void InitResources(const FSkelMeshComponentLODInfo* InLODInfo)
		{
			check(RenderData);
			check(RenderData->LODRenderData.IsValidIndex(LODIndex));

			const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
			(void)LODData;

		#if RHI_RAYTRACING
			if (IsRayTracingEnabled() && RenderData->bSupportRayTracing)
			{
			}
		#endif

			bInitialized = true;
		}

		void ReleaseResources()
		{
			bInitialized = false;
		}

		void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
		{
		}

		void UpdateSkinWeights(const FSkelMeshComponentLODInfo* InLODInfo)
		{
			check(RenderData);
			check(RenderData->LODRenderData.IsValidIndex(LODIndex));

			//FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
			//MeshObjectWeightBuffer = FSkeletalMeshObject::GetSkinWeightVertexBuffer(LODData, InLODInfo);
		}
	};

	TConstArrayView<FAnimBankItem> AnimBankItems;
	TArray<FAnimBankMeshObjectLOD> LODs;

	mutable int32 CachedLOD;
};

static FSkeletalMeshObject* CreateAnimBankMeshObjectFn(void* UserData, USkinnedMeshComponent* InComponent, FSkeletalMeshRenderData* InRenderData, ERHIFeatureLevel::Type InFeatureLevel)
{
	if (InComponent->ShouldNaniteSkin())
	{
		return ::new FAnimBankMeshObject(InComponent, InRenderData, InFeatureLevel);
	}

	return nullptr;
}

UAnimBankMeshComponent::UAnimBankMeshComponent(FVTableHelper& Helper)
: Super(Helper)
, NumCustomDataFloats(0)
, bInheritPerInstanceData(false)
{
}

UAnimBankMeshComponent::~UAnimBankMeshComponent()
{

}

void UAnimBankMeshComponent::Serialize(FArchive& Ar)
{
	LLM_SCOPE(ELLMTag::SkeletalMesh);
	Super::Serialize(Ar);

	bool bCooked = Ar.IsCooking();
	Ar << bCooked;

	// Inherit properties when bEditableWhenInherited == false || bInheritPerInstanceData == true (when the component isn't a template and we are persisting data)
	const UAnimBankMeshComponent* Archetype = Cast<UAnimBankMeshComponent>(GetArchetype());
	const bool bInheritSkipSerializationProperties = ShouldInheritPerInstanceData(Archetype) && Ar.IsPersistent();
	
	// Check if we need have SkipSerialization property data to load/save
	bool bHasSkipSerializationPropertiesData = !bInheritSkipSerializationProperties;
	Ar << bHasSkipSerializationPropertiesData;

	if (Ar.IsLoading())
	{
		// Read existing data if it was serialized
		TArray<FAnimBankMeshInstanceData> TempInstanceData;
		TArray<float> TempInstanceCustomData;
		if (bHasSkipSerializationPropertiesData)
		{
			TempInstanceData.BulkSerialize(Ar, false /* force per element serialization */);
			TempInstanceCustomData.BulkSerialize(Ar);
		}

		// If we should inherit use Archetype Data
		if (bInheritSkipSerializationProperties)
		{
			ApplyInheritedPerInstanceData(Archetype);
		} 
		// It is possible for a component to lose its BP archetype between a save / load so in this case we have no per instance data (usually this component gets deleted through construction script)
		else if (bHasSkipSerializationPropertiesData)
		{
			InstanceData = MoveTemp(TempInstanceData);
			InstanceCustomData = MoveTemp(TempInstanceCustomData);
		}
	}
	else if (bHasSkipSerializationPropertiesData)
	{
		InstanceData.BulkSerialize(Ar, false /* force per element serialization */);
		InstanceCustomData.BulkSerialize(Ar);
	}

#if WITH_EDITOR
	if (Ar.IsTransacting())
	{
		Ar << SelectedInstances;
	}
#endif
}

void UAnimBankMeshComponent::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	if (GIsEditor)
	{
		SetSkinnedAssetCallback();
	}
#endif
}

void UAnimBankMeshComponent::BeginDestroy()
{
	Super::BeginDestroy();
}

void UAnimBankMeshComponent::OnRegister()
{
	Super::OnRegister();
}

void UAnimBankMeshComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
}

bool UAnimBankMeshComponent::IsEnabled() const
{
	USkeletalMesh* SkeletalMeshPtr = Cast<USkeletalMesh>(GetSkinnedAsset());
	if (SkeletalMeshPtr && SkeletalMeshPtr->GetResourceForRendering())
	{
		return GetInstanceCount() > 0;
	}

	return false;
}

int32 UAnimBankMeshComponent::GetInstanceCount() const
{
	return InstanceData.Num();
}

void UAnimBankMeshComponent::ApplyInheritedPerInstanceData(const UAnimBankMeshComponent* InArchetype)
{
	check(InArchetype);
	InstanceData = InArchetype->InstanceData;
	InstanceCustomData = InArchetype->InstanceCustomData;
	NumCustomDataFloats = InArchetype->NumCustomDataFloats;
}

bool UAnimBankMeshComponent::ShouldInheritPerInstanceData() const
{
	return ShouldInheritPerInstanceData(Cast<UAnimBankMeshComponent>(GetArchetype()));
}

bool UAnimBankMeshComponent::ShouldInheritPerInstanceData(const UAnimBankMeshComponent* InArchetype) const
{
	return (bInheritPerInstanceData || !bEditableWhenInherited) && InArchetype && InArchetype->IsInBlueprint() && !IsTemplate();
}

void UAnimBankMeshComponent::SetupNewInstanceData(FAnimBankMeshInstanceData& InOutNewInstanceData, int32 InInstanceIndex, const FTransform& InInstanceTransform, int32 InBankIndex)
{
	InOutNewInstanceData.Transform = InInstanceTransform.ToMatrixWithScale();
	InOutNewInstanceData.BankIndex = InBankIndex;

	if (bPhysicsStateCreated)
	{
		// ..
	}
}

const Nanite::FResources* UAnimBankMeshComponent::GetNaniteResources() const
{
	return Super::GetNaniteResources();
}

void UAnimBankMeshComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
	MeshObjectFactory = &CreateAnimBankMeshObjectFn;
	Super::CreateRenderState_Concurrent(Context);
}

void UAnimBankMeshComponent::DestroyRenderState_Concurrent()
{
	Super::DestroyRenderState_Concurrent();
}

FPrimitiveSceneProxy* UAnimBankMeshComponent::CreateSceneProxy()
{
	LLM_SCOPE(ELLMTag::SkeletalMesh);

	ERHIFeatureLevel::Type SceneFeatureLevel = GetWorld()->GetFeatureLevel();
	FPrimitiveSceneProxy* Result = nullptr;
	FSkeletalMeshRenderData* SkelMeshRenderData = GetSkeletalMeshRenderData();

#if WITH_EDITOR
	if (!bIsInstanceDataApplyCompleted)
	{
		return nullptr;
	}
#endif

	const USkinnedAsset* SkinnedAssetPtr = GetSkinnedAsset();
	if (InstanceData.Num() == 0 || SkinnedAssetPtr == nullptr || SkinnedAssetPtr->IsCompiling())
	{
		return nullptr;
	}

	if (CheckPSOPrecachingAndBoostPriority() && GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::DelayUntilPSOPrecached)
	{
		UE_LOG(LogAnimBank, Verbose, TEXT("Skipping CreateSceneProxy for UAnimBankMeshComponent %s (UAnimBankMeshComponent PSOs are still compiling)"), *GetFullName());
		return nullptr;
	}

	// Only create a scene proxy for rendering if properly initialized
	if (SkelMeshRenderData &&
		SkelMeshRenderData->LODRenderData.IsValidIndex(GetPredictedLODLevel()) &&
		!bHideSkin &&
		MeshObject)
	{
		// Only create a scene proxy if the bone count being used is supported, or if we don't have a skeleton (this is the case with destructibles)
		int32 MinLODIndex = ComputeMinLOD();
		int32 MaxBonesPerChunk = SkelMeshRenderData->GetMaxBonesPerSection(MinLODIndex);
		int32 MaxSupportedNumBones = MeshObject->IsCPUSkinned() ? MAX_int32 : FGPUBaseSkinVertexFactory::GetMaxGPUSkinBones();
		if (MaxBonesPerChunk <= MaxSupportedNumBones)
		{
			if (ShouldNaniteSkin() && IsEnabled())
			{
				Nanite::FMaterialAudit NaniteMaterials{};
				AuditMaterials(this, NaniteMaterials, true /* Set material usage flags */);

				const bool bIsMaskingAllowed = Nanite::IsMaskingAllowed(GetWorld(), false /* force Nanite for masked */);
				if (NaniteMaterials.IsValid(bIsMaskingAllowed))
				{
					Result = ::new FAnimBankMeshSceneProxy(NaniteMaterials, this, SkelMeshRenderData);
				}
			}

			if (Result == nullptr)
			{
				Result = Super::CreateSceneProxy();
			}
		}
	}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	SendRenderDebugPhysics(Result);
#endif

	return Result;
}

#if WITH_EDITOR

void UAnimBankMeshComponent::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.Property != nullptr)
	{
		if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UAnimBankMeshComponent, InstanceData))
		{
			if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd
				|| PropertyChangedEvent.ChangeType == EPropertyChangeType::Duplicate)
			{
				int32 AddedAtIndex = PropertyChangedEvent.GetArrayIndex(PropertyChangedEvent.Property->GetFName().ToString());
				check(AddedAtIndex != INDEX_NONE);

				AddInstanceInternal(
					AddedAtIndex,
					&InstanceData[AddedAtIndex],
					PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd ? FTransform::Identity : FTransform(InstanceData[AddedAtIndex].Transform),
					PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd ? 0 : InstanceData[AddedAtIndex].BankIndex,
					/*bWorldSpace*/false
				);

				// added via the property editor, so we will want to interactively work with instances
				//bHasPerInstanceHitProxies = true;
			}
			else if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayRemove)
			{
				int32 RemovedAtIndex = PropertyChangedEvent.GetArrayIndex(PropertyChangedEvent.Property->GetFName().ToString());
				check(RemovedAtIndex != INDEX_NONE);

				RemoveInstanceInternal(RemovedAtIndex, true);
			}
			else if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayClear)
			{
				ClearInstances();
			}
			else if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ValueSet)
			{
			}
			
			MarkRenderStateDirty();
		}
		else if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FAnimBankMeshInstanceData, Transform))
		{

		}
		else if (PropertyChangedEvent.Property->GetFName() == "NumCustomDataFloats")
		{
			// Can't just call SetNumCustomDataFloats because it doesn't do anything if the value is the same, and the editor has already modified the value...
			NumCustomDataFloats = FMath::Max(NumCustomDataFloats, 0);

			// Clear out and reinit to 0
			InstanceCustomData.Empty(InstanceData.Num() * NumCustomDataFloats);
			InstanceCustomData.SetNumZeroed(InstanceData.Num() * NumCustomDataFloats);
		}
		else if (PropertyChangedEvent.PropertyChain.GetActiveMemberNode()->GetValue()->GetFName() == "InstanceCustomData")
		{
			int32 ChangedCustomValueIndex = PropertyChangedEvent.GetArrayIndex(PropertyChangedEvent.Property->GetFName().ToString());
			if (ensure(NumCustomDataFloats > 0))
			{
				int32 InstanceIndex = ChangedCustomValueIndex / NumCustomDataFloats;
			}
		}
		else if (
			(PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UAnimBankMeshComponent, AnimBankItems)) ||
			(PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FAnimBankItem, BankAsset))
			)
		{
			for (FAnimBankItem& BankItem : AnimBankItems)
			{
				// TODO: BankItem.ValidatePosition();

				// Make sure the animation skeleton is valid
				bool bInvalid = true;
				if (BankItem.BankAsset && BankItem.BankAsset->Asset && BankItem.BankAsset->Asset->GetSkeleton())
				{
					USkeletalMesh* SkeletalMeshPtr = Cast<USkeletalMesh>(GetSkinnedAsset());
					if (SkeletalMeshPtr)
					{
						// Make sure the skeletons match!
						if (BankItem.BankAsset->Asset->GetSkeleton() == SkeletalMeshPtr->GetSkeleton())
						{
							bInvalid = false;
						}
					}
				}

				if (bInvalid)
				{
					UE_LOG(LogAnimation, Warning, TEXT("Invalid animation skeleton"));
					BankItem.BankAsset = nullptr;
				}
			}

			MarkRenderStateDirty();
		}
	}
	Super::PostEditChangeChainProperty(PropertyChangedEvent);
}

void UAnimBankMeshComponent::PostEditUndo()
{
	Super::PostEditUndo();
	MarkRenderStateDirty();
}

#endif

TStructOnScope<FActorComponentInstanceData> UAnimBankMeshComponent::GetComponentInstanceData() const
{
	TStructOnScope<FActorComponentInstanceData> ComponentInstanceData;
#if WITH_EDITOR
	ComponentInstanceData.InitializeAs<FAnimBankMeshComponentInstanceData>(this);
	FAnimBankMeshComponentInstanceData* SkinnedMeshInstanceData = ComponentInstanceData.Cast<FAnimBankMeshComponentInstanceData>();

	// Back up per-instance info (this is strictly for Comparison in UAnimBankMeshComponent::ApplyComponentInstanceData 
	// as this Property will get serialized by base class FActorComponentInstanceData through FComponentPropertyWriter which uses the PPF_ForceTaggedSerialization to backup all properties even the custom serialized ones
	SkinnedMeshInstanceData->InstanceData = InstanceData;

	// Back up instance selection
	SkinnedMeshInstanceData->SelectedInstances = SelectedInstances;

	// Back up per-instance hit proxies
	SkinnedMeshInstanceData->bHasPerInstanceHitProxies = bHasPerInstanceHitProxies;
#endif
	return ComponentInstanceData;
}

void UAnimBankMeshComponent::PreApplyComponentInstanceData(struct FAnimBankMeshComponentInstanceData* InstancedMeshData)
{
#if WITH_EDITOR
	// Prevent proxy recreate while traversing the ::ApplyToComponent stack
	bIsInstanceDataApplyCompleted = false;
#endif
}

void UAnimBankMeshComponent::ApplyComponentInstanceData(struct FAnimBankMeshComponentInstanceData* InstancedMeshData)
{
#if WITH_EDITOR
	check(InstancedMeshData);

	ON_SCOPE_EXIT
	{
		bIsInstanceDataApplyCompleted = true;
	};

	if (GetSkinnedAsset() != InstancedMeshData->SkinnedAsset)
	{
		return;
	}

	// If we should inherit from archetype do it here after data was applied and before comparing (RerunConstructionScript will serialize SkipSerialization properties and reapply them even if we want to inherit them)
	const UAnimBankMeshComponent* Archetype = Cast<UAnimBankMeshComponent>(GetArchetype());
	if (ShouldInheritPerInstanceData(Archetype))
	{
		ApplyInheritedPerInstanceData(Archetype);
	}

	SelectedInstances = InstancedMeshData->SelectedInstances;
	bHasPerInstanceHitProxies = InstancedMeshData->bHasPerInstanceHitProxies;
	bIsInstanceDataApplyCompleted = true;
#endif
}

FBoxSphereBounds UAnimBankMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	//SCOPE_CYCLE_COUNTER(STAT_CalcSkelMeshBounds);

	const USkinnedAsset* SkinnedAssetPtr = GetSkinnedAsset();
	if (SkinnedAssetPtr && InstanceData.Num() > 0)
	{
		const FMatrix BoundTransformMatrix = LocalToWorld.ToMatrixWithScale();

		FBoxSphereBounds::Builder BoundsBuilder;

		const bool bUseSampledBounds = CVarAnimBankSampledBounds.GetValueOnAnyThread() != 0;
		if (bUseSampledBounds && AnimBankItems.Num() > 0)
		{
			// Trade per sequence bounds (tigher fitting) for faster builds with high instance counts.
			const bool bFastBuild = false;
			if (bFastBuild)
			{
				FBox MergedBounds;

				for (const FAnimBankItem& BankItem : AnimBankItems)
				{
					if (BankItem.BankAsset != nullptr)
					{
						const FAnimBankData& BankData = BankItem.BankAsset->GetData();
						for (const FAnimBankEntry& BankEntry : BankData.Entries)
						{
							MergedBounds += BankEntry.SampledBounds.GetBox();
						}
					}
				}

				if (MergedBounds.IsValid)
				{
					for (int32 InstanceIndex = 0; InstanceIndex < InstanceData.Num(); InstanceIndex++)
					{
						const FAnimBankMeshInstanceData& Instance = InstanceData[InstanceIndex];
						BoundsBuilder += MergedBounds.TransformBy(Instance.Transform * BoundTransformMatrix);
					}
				}
			}
			else
			{
				for (int32 InstanceIndex = 0; InstanceIndex < InstanceData.Num(); InstanceIndex++)
				{
					const FAnimBankMeshInstanceData& Instance = InstanceData[InstanceIndex];
					if (Instance.BankIndex < uint32(AnimBankItems.Num()))
					{
						const FAnimBankItem& BankItem = AnimBankItems[Instance.BankIndex];
						if (BankItem.BankAsset != nullptr)
						{
							const FAnimBankData& BankData = BankItem.BankAsset->GetData();
							if (BankItem.SequenceIndex < BankData.Entries.Num())
							{
								const FBox BankBounds = BankData.Entries[BankItem.SequenceIndex].SampledBounds.GetBox();
								BoundsBuilder += BankBounds.TransformBy(Instance.Transform * BoundTransformMatrix);
							}
						}
					}
				}
			}

			return BoundsBuilder;
		}
		else
		{
			const FBox InstanceBounds = SkinnedAssetPtr->GetBounds().GetBox();
			if (InstanceBounds.IsValid)
			{
				for (int32 InstanceIndex = 0; InstanceIndex < InstanceData.Num(); InstanceIndex++)
				{
					BoundsBuilder += InstanceBounds.TransformBy(InstanceData[InstanceIndex].Transform * BoundTransformMatrix);
				}

				return BoundsBuilder;
			}
		}
	}

	return CalcMeshBound(FVector3f::ZeroVector, false, LocalToWorld);
}

void UAnimBankMeshComponent::SetSkinnedAssetCallback()
{
	MarkRenderStateDirty();
}

void UAnimBankMeshComponent::RefreshBoneTransforms(FActorComponentTickFunction* TickFunction)
{
	//SCOPE_CYCLE_COUNTER(STAT_RefreshBoneTransforms);

	// Can't do anything without a SkinnedAsset
	if (!GetSkinnedAsset())
	{
		return;
	}

	// Do nothing more if no bones in skeleton.
	if (GetNumComponentSpaceTransforms() == 0)
	{
		return;
	}

	// We need the mesh space bone transforms now for renderer to get delta from ref pose:
	//FillComponentSpaceTransforms();
	//FinalizeBoneTransform();

	//UpdateChildTransforms();
	UpdateBounds();
	MarkRenderTransformDirty();
	MarkRenderDynamicDataDirty();

	//bNeedsRefreshTransform = false;
}

int32 UAnimBankMeshComponent::AddInstance(const FTransform& InstanceTransform, int32 BankIndex, bool bWorldSpace)
{
	return AddInstanceInternal(InstanceData.Num(), nullptr, InstanceTransform, BankIndex, bWorldSpace);
}

TArray<int32> UAnimBankMeshComponent::AddInstances(const TArray<FTransform>& InstanceTransforms, bool bShouldReturnIndices, bool bWorldSpace, bool bUpdateNavigation)
{
	return AddInstancesInternal(InstanceTransforms, bShouldReturnIndices, bWorldSpace, bUpdateNavigation);
}

bool UAnimBankMeshComponent::SetCustomDataValue(int32 InstanceIndex, int32 CustomDataIndex, float CustomDataValue, bool bMarkRenderStateDirty)
{
	if (!InstanceData.IsValidIndex(InstanceIndex) || CustomDataIndex < 0 || CustomDataIndex >= NumCustomDataFloats)
	{
		return false;
	}

	Modify();

	InstanceCustomData[InstanceIndex * NumCustomDataFloats + CustomDataIndex] = CustomDataValue;

	if (bMarkRenderStateDirty)
	{
		MarkRenderStateDirty();
	}

	return true;
}

void UAnimBankMeshComponent::SetNumCustomDataFloats(int32 InNumCustomDataFloats)
{
	if (FMath::Max(InNumCustomDataFloats, 0) != NumCustomDataFloats)
	{
		NumCustomDataFloats = FMath::Max(InNumCustomDataFloats, 0);

		// Clear out and reinit to 0
		InstanceCustomData.Empty(InstanceData.Num() * NumCustomDataFloats);
		InstanceCustomData.SetNumZeroed(InstanceData.Num() * NumCustomDataFloats);
	}
}

bool UAnimBankMeshComponent::SetCustomData(int32 InstanceIndex, TArrayView<const float> CustomDataFloats, bool bMarkRenderStateDirty)
{
	if (!InstanceData.IsValidIndex(InstanceIndex) || CustomDataFloats.Num() == 0)
	{
		return false;
	}

	if (bMarkRenderStateDirty)
	{
		Modify();
	}

	const int32 NumToCopy = FMath::Min(CustomDataFloats.Num(), NumCustomDataFloats);
	FMemory::Memcpy(&InstanceCustomData[InstanceIndex * NumCustomDataFloats], CustomDataFloats.GetData(), NumToCopy * CustomDataFloats.GetTypeSize());

	if (bMarkRenderStateDirty)
	{
		MarkRenderStateDirty();
	}

	return true;
}

void UAnimBankMeshComponent::PreAllocateInstancesMemory(int32 AddedInstanceCount)
{
	InstanceData.Reserve(InstanceData.Num() + AddedInstanceCount);
	InstanceCustomData.Reserve(InstanceCustomData.Num() + AddedInstanceCount * NumCustomDataFloats);
}

bool UAnimBankMeshComponent::GetInstanceTransform(int32 InstanceIndex, FTransform& OutInstanceTransform, bool bWorldSpace) const
{
	if (!InstanceData.IsValidIndex(InstanceIndex))
	{
		return false;
	}

	const FAnimBankMeshInstanceData& Instance = InstanceData[InstanceIndex];

	OutInstanceTransform = FTransform(Instance.Transform);
	if (bWorldSpace)
	{
		OutInstanceTransform = OutInstanceTransform * GetComponentTransform();
	}

	return true;
}

bool UAnimBankMeshComponent::RemoveInstance(int32 InstanceIndex)
{
	return RemoveInstanceInternal(InstanceIndex, false);
}

bool UAnimBankMeshComponent::RemoveInstances(const TArray<int32>& InstancesToRemove)
{
	return RemoveInstances(InstancesToRemove, false /*bInstanceArrayAlreadySortedInReverseOrder*/);
}

bool UAnimBankMeshComponent::RemoveInstances(const TArray<int32>& InstancesToRemove, bool bInstanceArrayAlreadySortedInReverseOrder)
{
	if (InstancesToRemove.IsEmpty())
	{
		return false;
	}
	
	auto RemoveInstancedWithSortedArray = [this](const TArray<int32>& SortedInstancesToRemove) -> bool
	{
		if (!InstanceData.IsValidIndex(SortedInstancesToRemove[0]) || !InstanceData.IsValidIndex(SortedInstancesToRemove.Last()))
		{
			return false;
		}

		for (const int32 InstanceIndex : SortedInstancesToRemove)
		{
			RemoveInstanceInternal(InstanceIndex, false);
		}

		return true;
	};

	bool bSuccess = false;
	if (bInstanceArrayAlreadySortedInReverseOrder)
	{
		bSuccess = RemoveInstancedWithSortedArray(InstancesToRemove);
	}
	else
	{
		// Sort so Remove doesn't alter the indices of items still to remove
		TArray<int32> SortedInstancesToRemove = InstancesToRemove;
		SortedInstancesToRemove.Sort(TGreater<int32>());
		bSuccess = RemoveInstancedWithSortedArray(SortedInstancesToRemove);
	}

	return bSuccess;
}

void UAnimBankMeshComponent::ClearInstances()
{
#if WITH_EDITOR
	DeletionState = EInstanceDeletionReason::Clearing;
#endif

	const int32 PrevNumInstances = GetInstanceCount();

	// Clear all the per-instance data
	InstanceData.Empty();
	InstanceCustomData.Empty();

	//ProxySize = 0;

#if WITH_EDITOR
	DeletionState = EInstanceDeletionReason::NotDeleting;
#endif
}

int32 UAnimBankMeshComponent::AddAnimBankItem(const FAnimBankItem& BankItem)
{
	int32 ItemIndex = AnimBankItems.Num();
	AnimBankItems.Emplace(BankItem);
	return ItemIndex;
}

struct HAnimBankMeshInstance : public HHitProxy
{
	TObjectPtr<UAnimBankMeshComponent> Component;
	int32 InstanceIndex;

	DECLARE_HIT_PROXY(ENGINE_API);
	HAnimBankMeshInstance(UAnimBankMeshComponent* InComponent, int32 InInstanceIndex) : HHitProxy(HPP_World), Component(InComponent), InstanceIndex(InInstanceIndex) {}

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Collector.AddReferencedObject(Component);
	}

	virtual FTypedElementHandle GetElementHandle() const override
	{
	#if WITH_EDITOR
		if (Component)
		{
		#if 0
			if (true)//if (CVarEnableViewportSMInstanceSelection.GetValueOnAnyThread() != 0)
			{
				// Prefer per-instance selection if available
				// This may fail to return a handle if the feature is disabled, or if per-instance editing is disabled for this component
				if (FTypedElementHandle ElementHandle = UEngineElementsLibrary::AcquireEditorSMInstanceElementHandle(Component, InstanceIndex))
				{
					return ElementHandle;
				}
			}
		#endif

			// If per-instance selection isn't possible, fallback to general per-component selection (which may choose to select the owner actor instead)
			return UEngineElementsLibrary::AcquireEditorComponentElementHandle(Component);
		}
	#endif	// WITH_EDITOR
		return FTypedElementHandle();
	}

	virtual EMouseCursor::Type GetMouseCursor() override
	{
		return EMouseCursor::Crosshairs;
	}
};

IMPLEMENT_HIT_PROXY(HAnimBankMeshInstance, HHitProxy);

void UAnimBankMeshComponent::CreateHitProxyData(TArray<TRefCountPtr<HHitProxy>>& HitProxies)
{
	if (GIsEditor && bHasPerInstanceHitProxies)
	{
		int32 NumProxies = InstanceData.Num();
		HitProxies.Empty(NumProxies);

		for (int32 InstanceIdx = 0; InstanceIdx < NumProxies; ++InstanceIdx)
		{
			HitProxies.Add(new HAnimBankMeshInstance(this, InstanceIdx));
		}
	}
	else
	{
		HitProxies.Empty();
	}
}

int32 UAnimBankMeshComponent::AddInstanceInternal(int32 InstanceIndex, FAnimBankMeshInstanceData* InNewInstanceData, const FTransform& InstanceTransform, int32 BankIndex, bool bWorldSpace)
{
	FAnimBankMeshInstanceData* NewInstanceData = InNewInstanceData;

	if (NewInstanceData == nullptr)
	{
		NewInstanceData = &InstanceData.AddDefaulted_GetRef();
	}

	const FTransform LocalTransform = bWorldSpace ? InstanceTransform.GetRelativeTransform(GetComponentTransform()) : InstanceTransform;
	SetupNewInstanceData(*NewInstanceData, InstanceIndex, LocalTransform, BankIndex);

	// Add custom data to instance
	InstanceCustomData.AddZeroed(NumCustomDataFloats);

#if WITH_EDITOR
	if (SelectedInstances.Num())
	{
		SelectedInstances.Add(false);
	}
#endif

	return InstanceIndex;
}

TArray<int32> UAnimBankMeshComponent::AddInstancesInternal(TConstArrayView<FTransform> InstanceTransforms, bool bShouldReturnIndices, bool bWorldSpace, bool bUpdateNavigation)
{
	const int32 Count = InstanceTransforms.Num();

	TArray<int32> NewInstanceIndices;

	if (bShouldReturnIndices)
	{
		NewInstanceIndices.Reserve(Count);
	}

	int32 InstanceIndex = InstanceData.Num();

	InstanceCustomData.AddZeroed(NumCustomDataFloats * Count);

#if WITH_EDITOR
	SelectedInstances.Add(false, Count);
#endif

	const int32 NumInstances = InstanceIndex + Count;
	InstanceData.Reserve(NumInstances);

	for (const FTransform& InstanceTransform : InstanceTransforms)
	{
		FAnimBankMeshInstanceData& NewInstanceData = InstanceData.AddDefaulted_GetRef();

		int32 BankIndex = 0; // TODO

		const FTransform LocalTransform = bWorldSpace ? InstanceTransform.GetRelativeTransform(GetComponentTransform()) : InstanceTransform;
		SetupNewInstanceData(NewInstanceData, InstanceIndex, LocalTransform, BankIndex);

		if (bShouldReturnIndices)
		{
			NewInstanceIndices.Add(InstanceIndex);
		}

		++InstanceIndex;
	}

	return NewInstanceIndices;
}

bool UAnimBankMeshComponent::RemoveInstanceInternal(int32 InstanceIndex, bool InstanceAlreadyRemoved, bool bForceRemoveAtSwap, bool bUpdateNavigation)
{
#if WITH_EDITOR
	DeletionState = InstanceAlreadyRemoved ? EInstanceDeletionReason::EntryAlreadyRemoved : EInstanceDeletionReason::EntryRemoval;
#endif

	const bool bUseRemoveAtSwap = true;

	// remove instance
	if (!InstanceAlreadyRemoved && InstanceData.IsValidIndex(InstanceIndex))
	{
		if (bUseRemoveAtSwap)
		{
			InstanceData.RemoveAtSwap(InstanceIndex, EAllowShrinking::No);
			InstanceCustomData.RemoveAtSwap(InstanceIndex * NumCustomDataFloats, NumCustomDataFloats, EAllowShrinking::No);
		}
		else
		{
			InstanceData.RemoveAt(InstanceIndex);
			InstanceCustomData.RemoveAt(InstanceIndex * NumCustomDataFloats, NumCustomDataFloats);
		}
	}

#if WITH_EDITOR
	// remove selection flag if array is filled in
	if (SelectedInstances.IsValidIndex(InstanceIndex))
	{
		if (bUseRemoveAtSwap)
		{
			SelectedInstances.RemoveAtSwap(InstanceIndex);
		}
		else
		{
			SelectedInstances.RemoveAt(InstanceIndex);
		}
	}
#endif

	const int32 LastInstanceIndex = InstanceData.Num();

#if WITH_EDITOR
	DeletionState = EInstanceDeletionReason::NotDeleting;
#endif
	return true;
}
