// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "Engine/SkinnedAssetCommon.h"
#include "SkinnedAssetCompiler.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshRenderDataBuild.h"
#if WITH_EDITORONLY_DATA
#include "Streaming/TextureStreamingLimits.h"
#include "Streaming/UVChannelDensity.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkinnedAsset)

DEFINE_LOG_CATEGORY(LogSkinnedAsset)

static TAutoConsoleVariable<int32> CVarMemoryForSkinnedAssetCompile (
	TEXT("Memory.MemoryForSkinnedAssetCompile"),
	4608,		//	4.5 GiB
	TEXT("Memory in MiB set aside for a SkinnedAsset compile job\n"),
	ECVF_Default);

#if WITH_EDITORONLY_DATA
static void AccumulateUVDensities(float* OutWeightedUVDensities, float* OutWeights, const FSkeletalMeshLODRenderData& LODData, const FSkelMeshRenderSection& Section)
{
	const int32 NumTotalTriangles = LODData.GetTotalFaces();
	const int32 NumCoordinateIndex = FMath::Min<int32>(LODData.GetNumTexCoords(), TEXSTREAM_MAX_NUM_UVCHANNELS);

	FUVDensityAccumulator UVDensityAccs[TEXSTREAM_MAX_NUM_UVCHANNELS];
	for (int32 CoordinateIndex = 0; CoordinateIndex < NumCoordinateIndex; ++CoordinateIndex)
	{
		UVDensityAccs[CoordinateIndex].Reserve(NumTotalTriangles);
	}

	TArray<uint32> Indices;
	LODData.MultiSizeIndexContainer.GetIndexBuffer(Indices);
	if (!Indices.Num()) return;

	const uint32* SrcIndices = Indices.GetData() + Section.BaseIndex;
	uint32 NumTriangles = Section.NumTriangles;

	// Figure out Unreal unit per texel ratios.
	for (uint32 TriangleIndex = 0; TriangleIndex < NumTriangles; TriangleIndex++)
	{
		//retrieve indices
		uint32 Index0 = SrcIndices[TriangleIndex * 3];
		uint32 Index1 = SrcIndices[TriangleIndex * 3 + 1];
		uint32 Index2 = SrcIndices[TriangleIndex * 3 + 2];

		const float Area = FUVDensityAccumulator::GetTriangleArea(
			LODData.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Index0),
			LODData.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Index1),
			LODData.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Index2));

		if (Area > UE_SMALL_NUMBER)
		{
			for (int32 CoordinateIndex = 0; CoordinateIndex < NumCoordinateIndex; ++CoordinateIndex)
			{
				const float UVArea = FUVDensityAccumulator::GetUVChannelArea(
					LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index0, CoordinateIndex),
					LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index1, CoordinateIndex),
					LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetVertexUV(Index2, CoordinateIndex));

				UVDensityAccs[CoordinateIndex].PushTriangle(Area, UVArea);
			}
		}
	}

	for (int32 CoordinateIndex = 0; CoordinateIndex < NumCoordinateIndex; ++CoordinateIndex)
	{
		UVDensityAccs[CoordinateIndex].AccumulateDensity(OutWeightedUVDensities[CoordinateIndex], OutWeights[CoordinateIndex]);
	}
}
#endif

USkinnedAsset::USkinnedAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{}

USkinnedAsset::~USkinnedAsset() 
{
#if WITH_EDITOR
	if (AsyncTask)
	{
		// Allow AsyncTask to finish if it hasn't yet, otherwise CheckIdle() could fail on deletion
		AsyncTask->EnsureCompletion();
	}
#endif
}

bool USkinnedAsset::IsValidMaterialIndex(int32 Index) const
{
	return GetMaterials().IsValidIndex(Index);
}

int32 USkinnedAsset::GetNumMaterials() const
{
	return GetMaterials().Num();
}

void USkinnedAsset::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	FSkinnedAssetAsyncBuildScope AsyncBuildScope(this);
#endif

	FSkinnedAssetPostLoadContext Context;
	BeginPostLoadInternal(Context);

#if WITH_EDITOR
	if (FSkinnedAssetCompilingManager::Get().IsAsyncCompilationAllowed(this))
	{
		PrepareForAsyncCompilation();

		FQueuedThreadPool* ThreadPool = FSkinnedAssetCompilingManager::Get().GetThreadPool();
		EQueuedWorkPriority BasePriority = FSkinnedAssetCompilingManager::Get().GetBasePriority(this);

		AsyncTask = MakeUnique<FSkinnedAssetAsyncBuildTask>(this, MoveTemp(Context));
		if (!HasAnyDependenciesCompiling())
		{
			AsyncTask->StartBackgroundTask(ThreadPool, BasePriority, EQueuedWorkFlags::DoNotRunInsideBusyWait, GetRequiredMemoryForCompile(), TEXT("SkinnedAsset"));
		}
		
		if (HasCompileDependencies())
		{
			FSkinnedAssetCompilingManager::Get().AddSkinnedAssetsWithDependencies({ this });
		}
		else
		{
			FSkinnedAssetCompilingManager::Get().AddSkinnedAssets({ this });
		}
	}
	else
#endif
	{
		ExecutePostLoadInternal(Context);
		FinishPostLoadInternal(Context);
	}
}

#if WITH_EDITOR
bool USkinnedAsset::IsCompiling() const
{
	return AsyncTask != nullptr || AccessedProperties.load(std::memory_order_relaxed) != 0;
}

int64 USkinnedAsset::GetRequiredMemoryForCompile() const
{
	return 1024ull * 1024ull * CVarMemoryForSkinnedAssetCompile.GetValueOnAnyThread();
}

#endif // WITH_EDITOR

void USkinnedAsset::UpdateUVChannelData(bool bRebuildAll)
{
#if WITH_EDITORONLY_DATA
	// Once cooked, the data requires to compute the scales will not be CPU accessible.
	FSkeletalMeshRenderData* Resource = GetResourceForRendering();
	if (FPlatformProperties::HasEditorOnlyData() && Resource)
	{
		TArray<FSkeletalMaterial>& MeshMaterials = GetMaterials();
		for (int32 MaterialIndex = 0; MaterialIndex < MeshMaterials.Num(); ++MaterialIndex)
		{
			FMeshUVChannelInfo& UVChannelData = MeshMaterials[MaterialIndex].UVChannelData;

			// Skip it if we want to keep it.
			if (UVChannelData.IsInitialized() && (!bRebuildAll || UVChannelData.bOverrideDensities))
				continue;

			UpdateMaterialUVChannelData(UVChannelData, MaterialIndex);
		}

		TArray<FMeshUVChannelInfo> UVChannelDataPerMaterial;
		UVChannelDataPerMaterial.Reserve(MeshMaterials.Num());
		for (const FSkeletalMaterial& Material : MeshMaterials)
		{
			UVChannelDataPerMaterial.Add(Material.UVChannelData);
		}
		Resource->SyncUVChannelData(MoveTemp(UVChannelDataPerMaterial));
	}
#endif
}

#if WITH_EDITORONLY_DATA

void USkinnedAsset::UpdateMaterialUVChannelData(FMeshUVChannelInfo& UVChannelData, int32 MaterialIndex)
{
	float WeightedUVDensities[TEXSTREAM_MAX_NUM_UVCHANNELS] = { 0, 0, 0, 0 };
	float Weights[TEXSTREAM_MAX_NUM_UVCHANNELS] = { 0, 0, 0, 0 };

	FSkeletalMeshRenderData* Resource = GetResourceForRendering();
	TArray<FSkeletalMaterial>& MeshMaterials = GetMaterials();
	for (int32 LODIndex = 0; LODIndex < Resource->LODRenderData.Num(); ++LODIndex)
	{
		const FSkeletalMeshLODRenderData& LODData = Resource->LODRenderData[LODIndex];
		const TArray<int32>& RemappedMaterialIndices = GetLODInfo(LODIndex)->LODMaterialMap;

		for (int32 SectionIndex = 0; SectionIndex < LODData.RenderSections.Num(); ++SectionIndex)
		{
			const FSkelMeshRenderSection& SectionInfo = LODData.RenderSections[SectionIndex];
			const int32 UsedMaterialIndex =
				SectionIndex < RemappedMaterialIndices.Num() && MeshMaterials.IsValidIndex(RemappedMaterialIndices[SectionIndex]) ?
				RemappedMaterialIndices[SectionIndex] :
				SectionInfo.MaterialIndex;

			if (UsedMaterialIndex != MaterialIndex)
				continue;

			AccumulateUVDensities(WeightedUVDensities, Weights, LODData, SectionInfo);
		}
	}

	UVChannelData.bInitialized = true;
	UVChannelData.bOverrideDensities = false;
	for (int32 CoordinateIndex = 0; CoordinateIndex < TEXSTREAM_MAX_NUM_UVCHANNELS; ++CoordinateIndex)
	{
		UVChannelData.LocalUVDensities[CoordinateIndex] = (Weights[CoordinateIndex] > UE_KINDA_SMALL_NUMBER) ? (WeightedUVDensities[CoordinateIndex] / Weights[CoordinateIndex]) : 0;
	}
}

#endif

void USkinnedAsset::AcquireAsyncProperty(uint64 AsyncProperties, ESkinnedAssetAsyncPropertyLockType LockType)
{
#if WITH_EDITOR
	if ((LockType & ESkinnedAssetAsyncPropertyLockType::ReadOnly) == ESkinnedAssetAsyncPropertyLockType::ReadOnly)
	{
		AccessedProperties |= AsyncProperties;
	}

	if ((LockType & ESkinnedAssetAsyncPropertyLockType::WriteOnly) == ESkinnedAssetAsyncPropertyLockType::WriteOnly)
	{
		ModifiedProperties |= AsyncProperties;
	}
#endif
}

void USkinnedAsset::ReleaseAsyncProperty(uint64 AsyncProperties, ESkinnedAssetAsyncPropertyLockType LockType)
{
#if WITH_EDITOR
	if ((LockType & ESkinnedAssetAsyncPropertyLockType::ReadOnly) == ESkinnedAssetAsyncPropertyLockType::ReadOnly)
	{
		AccessedProperties &= ~AsyncProperties;
	}

	if ((LockType & ESkinnedAssetAsyncPropertyLockType::WriteOnly) == ESkinnedAssetAsyncPropertyLockType::WriteOnly)
	{
		ModifiedProperties &= ~AsyncProperties;
	}
#endif
}

void USkinnedAsset::WaitUntilAsyncPropertyReleasedInternal(uint64 AsyncProperties, ESkinnedAssetAsyncPropertyLockType LockType) const
{
#if WITH_EDITOR
	// We need to protect internal skinned asset data from race conditions during async build
	if (IsCompiling())
	{
		if (FSkinnedAssetAsyncBuildScope::ShouldWaitOnLockedProperties(this))
		{
			bool bIsLocked = true;
			// We can remove the lock if we're accessing in read-only and there is no write-lock
			if ((LockType & ESkinnedAssetAsyncPropertyLockType::ReadOnly) == ESkinnedAssetAsyncPropertyLockType::ReadOnly)
			{
				// Maintain the lock if the write-lock bit is non-zero
				bIsLocked &= (ModifiedProperties & AsyncProperties) != 0;
			}

			if (bIsLocked)
			{
				FString PropertyName = GetAsyncPropertyName(AsyncProperties);
				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("SkinnedAssetCompilationStall %s"), *PropertyName));

				if (IsInGameThread())
				{
					UE_LOGF(
						LogSkinnedAsset,
						Verbose,
						"Accessing property %ls of the SkinnedAsset while it is still being built asynchronously will force it to be compiled before continuing. "
							"For better performance, consider making the caller async aware so it can wait until the static mesh is ready to access this property."
							"To better understand where those calls are coming from, you can use Editor.AsyncAssetDumpStallStacks on the console.",
						*PropertyName
					);

					FSkinnedAssetCompilingManager::Get().FinishCompilation({ const_cast<USkinnedAsset*>(this) });
				}
				else
				{
					// Trying to access a property from another thread that cannot force finish the compilation is invalid
					ensureMsgf(
						false,
						TEXT("Accessing property %s of SkinnedAsset '%s' while it is still being built asynchronously is only supported on the game-thread. "
							"To avoid any race-condition, consider finishing the compilation before pushing tasks to other threads or making higher-level game-thread code async aware so it "
							"schedules the task only when the static mesh's compilation is finished. If this is a blocker, you can disable async static mesh from the editor experimental settings."),
						*PropertyName,
						*GetPathName()
					);
				}
			}
		}
		// If we're accessing this property from the async build thread, make sure the property is still protected from access from other threads.
		else
		{
			bool bIsLocked = true;
			if ((LockType & ESkinnedAssetAsyncPropertyLockType::ReadOnly) == ESkinnedAssetAsyncPropertyLockType::ReadOnly)
			{
				bIsLocked &= (AccessedProperties & AsyncProperties) != 0;
			}

			if ((LockType & ESkinnedAssetAsyncPropertyLockType::WriteOnly) == ESkinnedAssetAsyncPropertyLockType::WriteOnly)
			{
				bIsLocked &= (ModifiedProperties & AsyncProperties) != 0;
			}
			ensureMsgf(bIsLocked, TEXT("Property %s has not been locked properly for use by async build"), *GetAsyncPropertyName(AsyncProperties));
		}
	}
#endif
}

ESkeletalMeshVertexFlags USkinnedAsset::GetVertexBufferFlags() const
{
	return GetHasVertexColors() ? ESkeletalMeshVertexFlags::HasVertexColors : ESkeletalMeshVertexFlags::None;
}

TArray<FSkeletalMeshLODInfo>& USkinnedAsset::GetMeshLodInfoDummyArray()
{
	static TArray<FSkeletalMeshLODInfo> Dummy;
	return Dummy;
}

TArray<FSkeletalMaterial>& USkinnedAsset::GetSkeletalMaterialDummyArray()
{
	static TArray<FSkeletalMaterial> Dummy;
	return Dummy;
}

#if WITH_EDITOR
bool USkinnedAsset::TryCancelAsyncTasks()
{
	if (AsyncTask)
	{
		if (AsyncTask->IsDone() || AsyncTask->Cancel())
		{
			AsyncTask.Reset();
		}
	}

	return AsyncTask == nullptr;
}
#endif //WITH_EDITOR

FString USkinnedAsset::GetLODPathName(const USkinnedAsset* Mesh, int32 LODIndex)
{
#if RHI_ENABLE_RESOURCE_INFO
	return FString::Printf(TEXT("%s [LOD%d]"), Mesh ? *Mesh->GetPathName() : TEXT("UnknownSkinnedAsset"), LODIndex);
#else
	return TEXT("");
#endif
}

