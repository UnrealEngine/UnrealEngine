// Copyright Epic Games, Inc. All Rights Reserved.

#include "Streaming/SimpleStreamableAssetManager.h"

#include "Engine/StreamableRenderAsset.h"
#include "Engine/TextureStreamingTypes.h"
#include "Engine/Texture.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "PrimitiveSceneProxy.h"

#include "ProfilingDebugging/CountersTrace.h"

#include "Streaming/TextureInstanceView.h"
#include "Streaming/TextureInstanceView.inl"

TRACE_DECLARE_INT_COUNTER(RegisteredObjects, TEXT("StreamableAssets/SimpleStreamableAssetManager/RegisteredObjects"));
TRACE_DECLARE_INT_COUNTER(RegisteredAssets, TEXT("StreamableAssets/SimpleStreamableAssetManager/RegisteredAssets"));

TRACE_DECLARE_INT_COUNTER(AddedObjects, TEXT("StreamableAssets/SimpleStreamableAssetManager/AddedObjects"));
TRACE_DECLARE_INT_COUNTER(RemovedObjects, TEXT("StreamableAssets/SimpleStreamableAssetManager/RemovedObjects"));
TRACE_DECLARE_INT_COUNTER(UpdatedObjects, TEXT("StreamableAssets/SimpleStreamableAssetManager/UpdateObjects"));



FSimpleStreamableAssetManager* FSimpleStreamableAssetManager::Instance = nullptr;
int32 FSimpleStreamableAssetManager::GUseSimpleStreamableAssetManager = 0;
int32 FSimpleStreamableAssetManager::GSimpleStreamableAssetManagerSparseArrayGrowSize = 64;
int32 FSimpleStreamableAssetManager::GSimpleStreamableAssetManagerEnsureAssetUniqueOnRegistration = 1;
int32 FSimpleStreamableAssetManager::GSimpleStreamableAssetManagerConsiderVisibility = 0;

FAutoConsoleVariableRef FSimpleStreamableAssetManager::CVarUseSimpleStreamableAssetManager(
TEXT("s.StreamableAssets.UseSimpleStreamableAssetManager"),
FSimpleStreamableAssetManager::GUseSimpleStreamableAssetManager,
TEXT("Whether to use FSimpleStreamableAssetManager.\n")
TEXT("If 0 (current default), StreamingAsset works with LevelStreamingManager by collecting UPrimitiveComponents mostly operating on GT.\n")
TEXT("If 1, The FSimpleStreamableAssetManager is Enabled and works by integrating with SceneProxy that is responsible for feeding the system."),
ECVF_SetByGameSetting | ECVF_ReadOnly
);

FAutoConsoleVariableRef FSimpleStreamableAssetManager::CVarUseSimpleStreamableAssetManagerSparseArrayGrowSize(
TEXT("s.StreamableAssets.SimpleStreamableAssetManager.SparseArrayGrowSize"),
FSimpleStreamableAssetManager::GSimpleStreamableAssetManagerSparseArrayGrowSize,
TEXT("The growth size of SparseArray used for tracking objects pointing specific assets"),
ECVF_SetByGameSetting
);

FAutoConsoleVariableRef FSimpleStreamableAssetManager::CVarUseSimpleStreamableAssetManagerEnsureAssetUniqueOnRegistration(
TEXT("s.StreamableAssets.SimpleStreamableAssetManager.SortAssetsOnRegistration"),
FSimpleStreamableAssetManager::GSimpleStreamableAssetManagerEnsureAssetUniqueOnRegistration,
TEXT("If true when object will be added, referenced assets will be sorted \n")
     TEXT("we will make sure we register asset only once with highest Texel Factor \n")
     TEXT("It will be beneficial only if multiple materials use same texture"),
ECVF_SetByGameSetting
);

FAutoConsoleVariableRef FSimpleStreamableAssetManager::CVarSimpleStreamableAssetManagerConsiderVisibility(
TEXT("s.StreamableAssets.SimpleStreamableAssetManager.ConsiderVisibility"),
FSimpleStreamableAssetManager::GSimpleStreamableAssetManagerConsiderVisibility,
TEXT("Whether the SimpleStreamableAssetManager should consider the asset visibility when computing the biggest bounds normalized size (ScreenSize / Distance)"),
ECVF_SetByGameSetting
);

void FSimpleStreamableAssetManager::Init()
{
	check(Instance == nullptr);
	Instance = new FSimpleStreamableAssetManager();
}

void FSimpleStreamableAssetManager::Shutdown()
{
	check(Instance != nullptr);
	delete Instance;
	Instance = nullptr;
}

void FSimpleStreamableAssetManager::Process()
{
	if (IsEnabled())
	{
		check(Instance != nullptr);
		FScopedLock ScopedLock(GetCriticalSection(), IsEnabled());
		Instance->UpdateTask_Async();
	}
}

void FSimpleStreamableAssetManager::UnregisterAsset(UStreamableRenderAsset* InAsset)
{
	if (IsEnabled())
	{
		check(Instance != nullptr);
		// Lock here since TSharedPtr SimpleStreamableAssetManagerIndex is modified while it could be accessed by other threads
		FScopedLock ScopedLock(GetCriticalSection(), IsEnabled());
		Instance->RemovedAssetsRecords.Push(FRemovedAssetRecord{
			.SimpleStreamableAssetManagerIndex = MoveTemp(InAsset->SimpleStreamableAssetManagerIndex)
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
			, .StreamableRenderAsset_ForDebug = InAsset
#endif
		});
		InAsset->SimpleStreamableAssetManagerIndex = MakeShared<int32, ESPMode::ThreadSafe>(INDEX_NONE);
	}
}

uint32 FSimpleStreamableAssetManager::GetAllocatedSize()
{
	constexpr uint32 StaticSize = sizeof(Instance) + sizeof(GUseSimpleStreamableAssetManager) + sizeof(CVarUseSimpleStreamableAssetManager); //-V568
	if (IsEnabled())
	{
		check(Instance != nullptr);
		FScopedLock SimpleScopedLock(GetCriticalSection(), IsEnabled());
		return StaticSize + Instance->GetAllocatedSize_Impl();
	}
	return StaticSize;
}

void FSimpleStreamableAssetManager::GetAssetReferenceBounds(const UStreamableRenderAsset* Asset, TArray<FBox>& AssetBoxes)
{
	check(Instance != nullptr);
	Instance->GetAssetReferenceBounds_Impl(Asset, AssetBoxes);
}

void FSimpleStreamableAssetManager::UpdateBoundSizes(
	const TArray<FStreamingViewInfo>& ViewInfos,
	const TArray<FStreamingViewInfoExtra, TInlineAllocator<4>>& ViewInfoExtras,
	float LastUpdateTime,
	const FRenderAssetStreamingSettings& Settings)
{
	check(Instance != nullptr);
	Instance->UpdateBoundSizes_Impl(ViewInfos, ViewInfoExtras, LastUpdateTime, Settings);
}

void FSimpleStreamableAssetManager::GetRenderAssetScreenSize(
		EStreamableRenderAssetType AssetType,
		const int32 InAssetIndex,
		float& MaxSize,
		float& MaxSize_VisibleOnly,
		int32& MaxNumForcedLODs,
		const float MaxAssetSize,
		const int32 MaxAllowedMip,
		const TCHAR* LogPrefix)
{
	check(Instance != nullptr);
	Instance->GetRenderAssetScreenSize_Impl(AssetType, InAssetIndex, MaxSize, MaxSize_VisibleOnly, MaxNumForcedLODs, MaxAssetSize, MaxAllowedMip, LogPrefix);
}

void FSimpleStreamableAssetManager::GetDistanceAndRange(const FUpdate& Record, float& MinDistanceSq, float& MinRangeSq, float& MaxRangeSq)
{
	// RenderAssetInstanceBounds is Object Bounds since there is no parent support
	MinDistanceSq = FMath::Max<float>(0.0f, Record.MinDistance - Record.ObjectBounds.SphereRadius);
	MinDistanceSq *= MinDistanceSq;
	MinRangeSq = FMath::Max<float>(0, Record.MinDistance);
	MinRangeSq *= MinRangeSq;
	MaxRangeSq = FMath::Max<float>(0, Record.MaxDistance);
	MaxRangeSq *= MaxRangeSq;
}

void FSimpleStreamableAssetManager::Register(FRegister&& Record)
{
	check(Instance != nullptr);
	Instance->RegisterRecords.Push(MoveTemp(Record));
}

void FSimpleStreamableAssetManager::Unregister(FUnregister&& Record)
{
	check(Instance != nullptr);
	Instance->UnregisterRecords.Push(MoveTemp(Record));
}

void FSimpleStreamableAssetManager::Update(FUpdate&& Record)
{
	check(Instance != nullptr);
	Instance->UpdateRecords.Push(MoveTemp(Record));
}

void FSimpleStreamableAssetManager::Update(FUpdateLastRenderTime&& Record)
{
	check(Instance != nullptr);
	Instance->UpdateLastRenderTimeRecords.Push(MoveTemp(Record));
}

void FSimpleStreamableAssetManager::GetAssetReferenceBounds_Impl(const UStreamableRenderAsset* Asset, TArray<FBox>& AssetBoxes) const
{
	check(Asset->SimpleStreamableAssetManagerIndex.IsValid());
	const int32 AssetIndex = *Asset->SimpleStreamableAssetManagerIndex;

	if (AssetIndex != INDEX_NONE)
	{
		const TSimpleSparseArray<FAssetBoundElement>& AssetElements = AssetIndexToBounds4Index[AssetIndex];

		AssetBoxes.Reserve(AssetElements.Num());
		
		for (const FAssetBoundElement& Element : AssetElements.GetSparseView())
		{
			const int32 ObjectRegistrationIndex = Element.ObjectRegistrationIndex;
			if (ObjectRegistrationIndex != INDEX_NONE)
			{
				const FBoxSphereBounds Bounds = GetBounds(ObjectRegistrationIndex);
				AssetBoxes.Add(Bounds.GetBox());
			}
		}
	}
}

uint32 FSimpleStreamableAssetManager::GetAllocatedSize_Impl() const
{
	uint32 AllocatedSize = sizeof(FSimpleStreamableAssetManager);

	AllocatedSize += ObjectUsedIndices.GetAllocatedSize();
	for (const TArray<FAssetRecord>& Assets : ObjectRegistrationIndexToAssetProperty)
	{
		AllocatedSize += Assets.GetAllocatedSize();
	}
	
	AllocatedSize += ObjectBounds4.GetAllocatedSize();

	AllocatedSize += AssetUsedIndices.GetAllocatedSize();

	for (const TSimpleSparseArray<FAssetBoundElement>& AssetBoundElements : AssetIndexToBounds4Index)
	{
		AllocatedSize += AssetBoundElements.GetAllocatedSize();
	}
	AllocatedSize += AssetIndexToSharedIndex.GetAllocatedSize();

	AllocatedSize += BoundsViewInfos.GetAllocatedSize();

	return AllocatedSize;
}

void FSimpleStreamableAssetManager::UpdateTask_Async()
{
	SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_UpdateTask_Async, FColor::Silver);
		
	const int32 LastRegisteredObjectCount = RegisteredObjectCount;
	const int32 LastRegisteredAssetsCount = UsedAssetIndices;

	check(Pending_UpdateRecords.IsEmpty());
	check(Pending_UpdateLastRenderTimeRecords.IsEmpty());
	check(Pending_RegisterRecords.IsEmpty());
	check(Pending_UnregisterRecords.IsEmpty());
	check(Pending_RemovedAssetRecords.IsEmpty());
	
	{
		// Here, the order of extraction of the records is important.
		// This consumer is non-blocking; producers may push from other threads.
		SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_MoveData, FColor::Silver);
		UpdateRecords.ExtractAll(Pending_UpdateRecords);
		UpdateLastRenderTimeRecords.ExtractAll(Pending_UpdateLastRenderTimeRecords);
		RegisterRecords.ExtractAll(Pending_RegisterRecords);
		UnregisterRecords.ExtractAll(Pending_UnregisterRecords);
		RemovedAssetsRecords.ExtractAll(Pending_RemovedAssetRecords);
	}
	
	/** Assign a indice to each proxy **/
	{
		SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_AssignObjectIndex, FColor::Silver);
		
		const int32 NeedToReserve = RegisteredObjectCount + Pending_RegisterRecords.Num() - MaxObjects;
		if (NeedToReserve > 0)
		{
			SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_Resize, FColor::Silver);
			ObjectUsedIndices.Add(false, NeedToReserve);
			ObjectRegistrationIndexToAssetProperty.AddZeroed(NeedToReserve);
			MaxObjects += NeedToReserve;

			// We store 4 Object bounds in one entry
			const int32 MaxObject4BoundsNeeded = MaxObjects / 4 + int32(MaxObjects % 4 != 0);
			const int32 Object4BoundsNeedToReserve = MaxObject4BoundsNeeded - ObjectBounds4.Num();
			if (Object4BoundsNeedToReserve > 0)
			{
				ObjectBounds4.AddDefaulted(Object4BoundsNeedToReserve);
			}
		}

		for (const FRegister& Record : Pending_RegisterRecords)
		{
			// Lets Skip reserving indices if no streamable assets
			if (Record.RegisteredAssets.Num() > 0)
			{
				// Cheap index assignment for proxy
				const int32 ObjectIndex = ObjectUsedIndices.FindAndSetFirstZeroBit(FreeObjectIndexHint);
				check(ObjectIndex != INDEX_NONE);
				FreeObjectIndexHint = ObjectIndex + 1;
				++RegisteredObjectCount;
				*Record.ObjectRegistrationIndex = ObjectIndex;
			}
		}
	}
	
	{
		SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_Process, FColor::Silver);

		{
			SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_Unregister, FColor::Silver);
			for (FUnregister& Record : Pending_UnregisterRecords)
			{
				UnregisterRecord(Record);
			}
		}
		
		{
			SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_Register, FColor::Silver);
			for (FRegister& Record : Pending_RegisterRecords)
			{
				RegisterRecord(Record);
			}
		}

		{
			SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_Update, FColor::Silver);
			for (FUpdate& Record : Pending_UpdateRecords)
			{
				UpdateRecord(Record);
			}
		}

		{
			SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_UpdateLastRenderTime, FColor::Silver);
			for (FUpdateLastRenderTime& Record : Pending_UpdateLastRenderTimeRecords)
			{
				UpdateRecord(Record);
			}
		}

		{
			SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_RemoveAssets, FColor::Silver);
			for (FRemovedAssetRecord& Record : Pending_RemovedAssetRecords)
			{
				const int32 AssetIndex = *Record.SimpleStreamableAssetManagerIndex;
				if (AssetIndex != INDEX_NONE)
				{
					AssetUsedIndices[AssetIndex] = false;
					--UsedAssetIndices;
					FreeAssetIndexHint = FMath::Min(FreeAssetIndexHint, AssetIndex);
					AssetIndexToBounds4Index[AssetIndex].Empty();
					AssetIndexToSharedIndex[AssetIndex].Reset();
					*Record.SimpleStreamableAssetManagerIndex = INDEX_NONE;
				}
			}
		}
	}
	
	if (LastRegisteredObjectCount != RegisteredObjectCount)
	{
		TRACE_COUNTER_SET(RegisteredObjects, RegisteredObjectCount);
	}

	if (LastRegisteredAssetsCount != UsedAssetIndices)
	{
		TRACE_COUNTER_SET(RegisteredAssets, UsedAssetIndices);
	}

#if COUNTERSTRACE_ENABLED
	const int32 Removed = Pending_UnregisterRecords.Num();
	TRACE_COUNTER_SET(RemovedObjects, Removed);

	const int32 Added = Pending_RegisterRecords.Num();
	TRACE_COUNTER_SET(AddedObjects, Added);

	const int32 Updates = Pending_UpdateRecords.Num();
	TRACE_COUNTER_SET(UpdatedObjects, Updates);
#endif

	Pending_UpdateRecords.Reset();
	Pending_UpdateLastRenderTimeRecords.Reset();
	Pending_RegisterRecords.Reset();
	Pending_UnregisterRecords.Reset();
	Pending_RemovedAssetRecords.Reset();
}

void FSimpleStreamableAssetManager::RegisterRecord(FRegister& Record)
{
	const int32 ObjectIndex = *Record.ObjectRegistrationIndex;

	// In case Add/Remove pair we do not have valid registration index
	if (ObjectIndex == INDEX_NONE)
	{
		return;
	}

	TArray<FRegisteredAsset>& RegisteredAssets = Record.RegisteredAssets;
	int32 AssetCount = RegisteredAssets.Num();

	if (GSimpleStreamableAssetManagerEnsureAssetUniqueOnRegistration && AssetCount > 0)
	{
		// Sort by Texture to merge duplicate texture entries.
		// Then sort by TexelFactor
		RegisteredAssets.Sort([](const FRegisteredAsset& Lhs, const FRegisteredAsset& Rhs)
		{
			const FStreamingRenderAssetPrimitiveInfo& LhsInfo = Lhs.AssetPrimitiveInfo;
			const FStreamingRenderAssetPrimitiveInfo& RhsInfo = Rhs.AssetPrimitiveInfo;

			if (LhsInfo.RenderAsset == RhsInfo.RenderAsset)
			{
				return LhsInfo.TexelFactor > RhsInfo.TexelFactor;
			}
			return LhsInfo.RenderAsset < RhsInfo.RenderAsset;
		});

		int32 ProcessedIndex = 0;
		int32 EmplaceIndex = 1;

		for (int32 Index = 1; Index < RegisteredAssets.Num(); Index++)
		{
			const FStreamingRenderAssetPrimitiveInfo& CurInfo = RegisteredAssets[Index].AssetPrimitiveInfo;
			FStreamingRenderAssetPrimitiveInfo& ProcessedInfo = RegisteredAssets[ProcessedIndex].AssetPrimitiveInfo;

			// We found new asset 
			if (ProcessedInfo.RenderAsset != CurInfo.RenderAsset)
			{
				if (EmplaceIndex != Index) // We need to fill the gap in array
				{
					RegisteredAssets[EmplaceIndex] = MoveTemp(RegisteredAssets[Index]);
				}
				++ProcessedIndex;
				++EmplaceIndex;
			}
			// For landscape entries negative TexelFactor values are used we need to ensure we get min while sorted max 
			else if (ProcessedInfo.TexelFactor < 0 && ProcessedInfo.RenderAsset == CurInfo.RenderAsset)
			{
				ProcessedInfo.TexelFactor = FMath::Min(ProcessedInfo.TexelFactor, CurInfo.TexelFactor);
			}
		}

		AssetCount = EmplaceIndex;
	}
		
	if (AssetCount > 0)
	{
		float MinDistanceSq = 0, MinRangeSq = 0, MaxRangeSq = FLT_MAX;
        GetDistanceAndRange(Record, MinDistanceSq, MinRangeSq, MaxRangeSq);
        SetBounds(ObjectIndex, Record.ObjectBounds, PackedRelativeBox_Identity, Record.StreamingScaleFactor, Record.LastRenderedTime, Record.ObjectBounds.Origin, MinDistanceSq, MinRangeSq, MaxRangeSq);

		const bool bForceLOD = Record.bForceMipStreaming;
		AddRenderAssetElements(TArrayView<FRegisteredAsset>(RegisteredAssets.GetData(), AssetCount), ObjectIndex, bForceLOD);
	}
}

void FSimpleStreamableAssetManager::UpdateRecord(FUpdate& Record)
{
	const int32 ObjectIndex = *Record.ObjectRegistrationIndex;
	if (ObjectIndex != INDEX_NONE) // Filter out updates for not registered proxies
	{
		float MinDistanceSq = 0, MinRangeSq = 0, MaxRangeSq = FLT_MAX;
		GetDistanceAndRange(Record, MinDistanceSq, MinRangeSq, MaxRangeSq);
		SetBounds(ObjectIndex, Record.ObjectBounds, PackedRelativeBox_Identity, Record.StreamingScaleFactor, Record.LastRenderedTime, Record.ObjectBounds.Origin, MinDistanceSq, MinRangeSq, MaxRangeSq);
	}
}

void FSimpleStreamableAssetManager::UpdateRecord(FUpdateLastRenderTime& Record)
{
	const int32 ObjectIndex = *Record.ObjectRegistrationIndex;
	if (ObjectIndex != INDEX_NONE) // Filter out updates for not registered proxies
	{
		TrySetLastRenderTime(ObjectIndex, Record.LastRenderedTime);
	}
}

void FSimpleStreamableAssetManager::UnregisterRecord(FUnregister& Record)
{
	const int32 ObjectIndex = *Record.ObjectRegistrationIndex;
	if (ObjectIndex != INDEX_NONE)
	{
		RemoveRenderAssetElements(ObjectIndex);
		*Record.ObjectRegistrationIndex = INDEX_NONE;
	}
}

void FSimpleStreamableAssetManager::TrySetLastRenderTime(int32 BoundsIndex, float LastRenderedTime)
{
	const int32 ObjectBounds4Index = BoundsIndex / 4;
	if (ObjectBounds4.IsValidIndex(ObjectBounds4Index))
	{
		ObjectBounds4[ObjectBounds4Index].UpdateLastRenderTime(BoundsIndex % 4, LastRenderedTime);
	}
}

void FSimpleStreamableAssetManager::SetBounds(int32 BoundsIndex, const FBoxSphereBounds& Bounds, uint32 PackedRelativeBox, float StreamingScaleFactor, float LastRenderTime, const FVector4& RangeOrigin, float MinDistanceSq, float MinRangeSq, float MaxRangeSq)
{
	const int32 ObjectBounds4Index = BoundsIndex / 4;

	if (ObjectBounds4Index >= ObjectBounds4.Num())
	{
		check(ObjectBounds4Index == ObjectBounds4.Num());
		ObjectBounds4.Add(FBounds4{});
	}
	// We store 4 Objects in one entry
	ObjectBounds4[ObjectBounds4Index].Set(BoundsIndex % 4, Bounds, PackedRelativeBox, StreamingScaleFactor, LastRenderTime, RangeOrigin, MinDistanceSq, MinRangeSq, MaxRangeSq);
}

FBoxSphereBounds FSimpleStreamableAssetManager::GetBounds(int32 BoundsIndex) const
{
	FBoxSphereBounds Bounds(ForceInitToZero);
	const int32 ObjectBounds4Index = BoundsIndex / 4;
	const int32 ObjectBounds4Offset = BoundsIndex % 4;

	check(BoundsIndex >= 0 && ObjectBounds4Index < ObjectBounds4.Num());

	const FBounds4& TheBounds4 = ObjectBounds4[ObjectBounds4Index];

	Bounds.Origin.X = TheBounds4.OriginX[ObjectBounds4Offset];
	Bounds.Origin.Y = TheBounds4.OriginY[ObjectBounds4Offset];
	Bounds.Origin.Z = TheBounds4.OriginZ[ObjectBounds4Offset];

	Bounds.BoxExtent.X = TheBounds4.ExtentX[ObjectBounds4Offset];
	Bounds.BoxExtent.Y = TheBounds4.ExtentY[ObjectBounds4Offset];
	Bounds.BoxExtent.Z = TheBounds4.ExtentZ[ObjectBounds4Offset];

	Bounds.SphereRadius = Bounds.BoxExtent.Length();

	return Bounds;
}

void FSimpleStreamableAssetManager::AddRenderAssetElements(const TArrayView<FRegisteredAsset>& RegisteredAssets, int32 ObjectRegistrationIndex, bool bForceMipStreaming)
{
	TSet<FAssetRecord> ObjectAssets;
	ObjectAssets.Reserve(RegisteredAssets.Num());
	for (const FRegisteredAsset& RegisteredAsset : RegisteredAssets)
	{
		UStreamableRenderAsset* RenderAsset = RegisteredAsset.AssetPrimitiveInfo.RenderAsset;
		if (RenderAsset == nullptr)
		{
			continue;
		}
		
		const int32 AssetIndex = [&]
		{
			int32& SimpleStreamableAssetManagerIndex = *RegisteredAsset.SimpleStreamableAssetManagerIndex;
			if (SimpleStreamableAssetManagerIndex != INDEX_NONE)
			{
				return SimpleStreamableAssetManagerIndex;
			}
			else
			{
				if (UsedAssetIndices == AssetUsedIndices.Num())
				{
					AssetUsedIndices.Add(false, 32);
				}
					
				const int32 NewAssetIndex = AssetUsedIndices.FindAndSetFirstZeroBit(FreeAssetIndexHint);
				check(NewAssetIndex != INDEX_NONE);
				FreeAssetIndexHint = NewAssetIndex + 1;
				++UsedAssetIndices;
				SimpleStreamableAssetManagerIndex = NewAssetIndex;
				
				return NewAssetIndex;
			}
		}();

		check(AssetIndex != INDEX_NONE);

		if (AssetIndex >= AssetIndexToBounds4Index.Num())
		{
			check(AssetIndex == AssetIndexToBounds4Index.Num());
			AssetIndexToBounds4Index.Add({});
			AssetIndexToSharedIndex.Add(RegisteredAsset.SimpleStreamableAssetManagerIndex);
		}
		else if (!AssetIndexToSharedIndex[AssetIndex])
		{
			// Re-populate after a previous slot reclamation freed this index
			AssetIndexToSharedIndex[AssetIndex] = RegisteredAsset.SimpleStreamableAssetManagerIndex;
		}
		
		const int32 AssetElementIndex = AssetIndexToBounds4Index[AssetIndex].Add(FAssetBoundElement{
						.ObjectRegistrationIndex = ObjectRegistrationIndex,
						.TexelFactor = RegisteredAsset.AssetPrimitiveInfo.TexelFactor,
						.bForceLOD = bForceMipStreaming });

		ObjectAssets.Add(FAssetRecord{ .AssetRegistrationIndex = AssetIndex, .AssetElementIndex = AssetElementIndex
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
			, .StreamableRenderAsset_ForDebug = RenderAsset
#endif
			});			
	}

	ObjectRegistrationIndexToAssetProperty[ObjectRegistrationIndex] = ObjectAssets.Array();
}

void FSimpleStreamableAssetManager::RemoveRenderAssetElements(int32 ObjectRegistrationIndex)
{
	check(ObjectRegistrationIndex != INDEX_NONE)
	--RegisteredObjectCount;
	ObjectUsedIndices[ObjectRegistrationIndex] = false;			
	FreeObjectIndexHint = FMath::Min(FreeObjectIndexHint, ObjectRegistrationIndex);
	
	TArray<FAssetRecord>& ObjectAssets = ObjectRegistrationIndexToAssetProperty[ObjectRegistrationIndex];
	
	for (const FAssetRecord& Asset : ObjectAssets)
	{
		const int32& AssetIndex = Asset.AssetRegistrationIndex;
		const int32& AssetElementIndex = Asset.AssetElementIndex;
		check(AssetIndex != INDEX_NONE);
		check(AssetElementIndex != INDEX_NONE);

		AssetIndexToBounds4Index[AssetIndex].Reset(AssetElementIndex);

		// When all objects referencing an asset are removed, fully
		// reclaim the asset slot to prevent unbounded memory growth when
		// assets outlive the objects that reference them.
		// The AssetUsedIndices guard is required: if an asset was already
		// removed via Pending_RemovedAssetRecords in an earlier batch, the
		// sparse array is already Empty (Num()==0) and the slot freed. A
		// stale FAssetRecord from a later object unregister would otherwise
		// double-decrement UsedAssetIndices.
		if (AssetIndexToBounds4Index[AssetIndex].Num() == 0 && AssetUsedIndices[AssetIndex])
		{
			AssetIndexToBounds4Index[AssetIndex].Empty();
			AssetUsedIndices[AssetIndex] = false;
			--UsedAssetIndices;
			FreeAssetIndexHint = FMath::Min(FreeAssetIndexHint, AssetIndex);
			if (AssetIndexToSharedIndex[AssetIndex])
			{
				*AssetIndexToSharedIndex[AssetIndex] = INDEX_NONE;
				AssetIndexToSharedIndex[AssetIndex].Reset();
			}
		}
	}
	ObjectAssets.Reset();
#if DO_CHECK
	// We store 4 Objects in one Bounds entry, there is no real need for clearing the entry
	// we will clean it only for ease of debugging if checks enabled 
	ObjectBounds4[ObjectRegistrationIndex / 4].Clear(ObjectRegistrationIndex % 4);
#endif
}

void FSimpleStreamableAssetManager::GetRenderAssetScreenSize_Impl(
		EStreamableRenderAssetType AssetType,
		const int32 InAssetIndex,
		float& MaxSize,
		float& MaxSize_VisibleOnly,
		int32& MaxNumForcedLODs,
		const float MaxAssetSize,
		const int32 MaxAllowedMip,
		const TCHAR* LogPrefix) const
{
	if (AssetType != EStreamableRenderAssetType::Texture || MaxSize_VisibleOnly < MaxAssetSize || LogPrefix)
	{
		// Asset might be registered, but it might not be yet used by any proxy
		if (InAssetIndex != INDEX_NONE)
		{
			const TSimpleSparseArray<FAssetBoundElement>& AssetBoundElements = AssetIndexToBounds4Index[InAssetIndex];
						
			for (const FAssetBoundElement& AssetBoundElement : AssetBoundElements.GetSparseView())	
			{
				const int32 ObjectRegistrationIndex =  AssetBoundElement.ObjectRegistrationIndex; 

				if (ObjectRegistrationIndex != INDEX_NONE)
				{
					const FBoundsViewInfo& BoundsViewInfo = BoundsViewInfos[ObjectRegistrationIndex];
			
					const float TexelFactor = (AssetType != EStreamableRenderAssetType::Texture) ? AssetBoundElement.TexelFactor : AssetBoundElement.TexelFactor * BoundsViewInfo.ComponentScale;
					const bool bForcedLODs = AssetBoundElement.bForceLOD;
					FRenderAssetInstanceAsyncView::ProcessElement(AssetType, BoundsViewInfo, TexelFactor, bForcedLODs, MaxSize, MaxSize_VisibleOnly, MaxNumForcedLODs);

					if (LogPrefix)
					{
						FBoxSphereBounds Bounds = GetBounds(ObjectRegistrationIndex);
						FRenderAssetInstanceView::OutputToLog(Bounds, ObjectRegistrationIndex, ObjectBounds4, TexelFactor, bForcedLODs, BoundsViewInfo.MaxNormalizedSize, BoundsViewInfo.MaxNormalizedSize_VisibleOnly, LogPrefix);
					}
					else if (MaxSize_VisibleOnly >= MaxAssetSize || MaxNumForcedLODs >= MaxAllowedMip)
					{
						return;
					}
				}
			}
		}
	}
}

void FSimpleStreamableAssetManager::UpdateBoundSizes_Impl(
	const TArray<FStreamingViewInfo>& ViewInfos,
	const TArray<FStreamingViewInfoExtra, TInlineAllocator<4>>& ViewInfoExtras,
	float LastUpdateTime,
	const FRenderAssetStreamingSettings& Settings)
{
	SCOPED_NAMED_EVENT(FSimpleStreamableAssetManager_UpdateBounds, FColor::Silver);
	
	constexpr float MaxTexelFactor = 1.0f; 
	float MaxLevelRenderAssetScreenSize = 0.0f;
	FRenderAssetInstanceAsyncView::UpdateBoundSizes(
		ViewInfos,
		ViewInfoExtras,
		LastUpdateTime,
		MaxTexelFactor,
		Settings,
		ObjectBounds4,
		BoundsViewInfos,
		MaxLevelRenderAssetScreenSize
	);
}