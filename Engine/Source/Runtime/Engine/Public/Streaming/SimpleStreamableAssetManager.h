// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "Misc/SpinLock.h"
#include "Engine/StreamableRenderAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TextureDefines.h"
#include "Containers/ConsumeAllMpmcQueue.h"

class FPrimitiveSceneProxy;
class IPrimitiveComponent;

struct FStreamingRenderAssetPrimitiveInfo;
struct FBoundsViewInfo;
struct FStreamingViewInfo;
struct FStreamingViewInfoExtra;
struct FRenderAssetStreamingSettings;
struct FBounds4;

#define SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER !(UE_BUILD_SHIPPING)

template<typename T>
class TLocklessGrowingStorage
{
public:
	
	void Push(T&& In)
	{
		Queue.ProduceItem(MoveTemp(In));
	}

	void ExtractAll(TArray<T>& Out)
	{
		Queue.ConsumeAllFifo([&Out](T Item)
		{
			Out.Add(MoveTemp(Item));
		});
	}

private:
	UE::TConsumeAllMpmcQueue<T> Queue;
};

class FSimpleStreamableAssetManager
{
public:
	struct FScopedLock
	{
		FScopedLock(FCriticalSection* InCriticalSection, bool bInShouldLock)
			: CriticalSection(InCriticalSection)
			, bShouldLock(bInShouldLock)
		{
			if (bShouldLock)
			{
				CriticalSection->Lock();
			}
		}
		~FScopedLock()
		{
			if (bShouldLock)
			{
				CriticalSection->Unlock();
			}
		}
	private:
		FCriticalSection* CriticalSection = nullptr;
		bool bShouldLock = false;
	};
	
	struct FUnregister
	{
		TSharedPtr<int32, ESPMode::ThreadSafe> ObjectRegistrationIndex{};
		
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
		union
		{
			UPTRINT ObjectKey = 0;
			const FPrimitiveSceneProxy* SceneProxy_ForDebug;
		};
#endif
		
		FUnregister() = default;
		FUnregister(const FUnregister&) = default;
		FUnregister& operator=(const FUnregister&) = default;
		FUnregister(FUnregister&&) = default;
		FUnregister& operator=(FUnregister&&) = default;

		template<typename TObject>
		FUnregister(const TObject* Object)
			: ObjectRegistrationIndex(Object->SimpleStreamableAssetManagerIndex)
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
			, ObjectKey(reinterpret_cast<UPTRINT>(Object))
#endif
		{}
	};

	struct FUpdateLastRenderTime
	{
		TSharedPtr<int32, ESPMode::ThreadSafe> ObjectRegistrationIndex{};
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
		union
		{
			UPTRINT ObjectKey = 0;
			const FPrimitiveSceneProxy* SceneProxy_ForDebug;
		};
#endif
		float LastRenderedTime = -1000.0f;
		FUpdateLastRenderTime() = default;
		FUpdateLastRenderTime(const FUpdateLastRenderTime&) = default;
		FUpdateLastRenderTime& operator=(const FUpdateLastRenderTime&) = default;
		FUpdateLastRenderTime(FUpdateLastRenderTime&&) = default;
		FUpdateLastRenderTime& operator=(FUpdateLastRenderTime&&) = default;

		FUpdateLastRenderTime(
			const void* InObject,
			const TSharedPtr<int32, ESPMode::ThreadSafe>& InObjectRegistrationIndex,
			const float InLastRenderedTime)
				: ObjectRegistrationIndex(InObjectRegistrationIndex)
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
				, ObjectKey(reinterpret_cast<UPTRINT>(InObject))
#endif
				, LastRenderedTime(InLastRenderedTime)
		{}
	};

	struct FUpdate
	{
		TSharedPtr<int32, ESPMode::ThreadSafe> ObjectRegistrationIndex{};
		FBoxSphereBounds ObjectBounds{};
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
		union
		{
			UPTRINT ObjectKey = 0;
			const FPrimitiveSceneProxy* SceneProxy_ForDebug;
		};
#endif
		float StreamingScaleFactor = 1.f;
		float MinDistance = 0.0f;
		float MaxDistance = FLT_MAX;
		float LastRenderedTime = -1000.0f;
		uint8 bForceMipStreaming : 1 = false;

		FUpdate() = default;
		FUpdate(const FUpdate&) = default;
		FUpdate& operator=(const FUpdate&) = default;
		FUpdate(FUpdate&&) = default;
		FUpdate& operator=(FUpdate&&) = default;

		FUpdate(
			const void* InObject,
			const TSharedPtr<int32, ESPMode::ThreadSafe>& InObjectRegistrationIndex,
			const FBoxSphereBounds& InBounds,
			float InStreamingScaleFactor,
			const float InMinDistance, const float InMaxDistance, const float InLastRenderedTime, bool InForceMipStreaming)
				: ObjectRegistrationIndex(InObjectRegistrationIndex)
				, ObjectBounds(InBounds)
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
				, ObjectKey(reinterpret_cast<UPTRINT>(InObject))
#endif
				, StreamingScaleFactor(InStreamingScaleFactor)
				, MinDistance(InMinDistance)
				, MaxDistance(InMaxDistance)
				, LastRenderedTime(InLastRenderedTime)
				, bForceMipStreaming(InForceMipStreaming)
		{}
	};

	struct FRegisteredAsset
	{
		TSharedPtr<int32, ESPMode::ThreadSafe> SimpleStreamableAssetManagerIndex = nullptr;
		FStreamingRenderAssetPrimitiveInfo AssetPrimitiveInfo;
	};

	struct FRegister : public FUpdate
	{
		TArray<FRegisteredAsset> RegisteredAssets{};

		FRegister() = default;
		FRegister(const FRegister&) = default;
		FRegister& operator=(const FRegister&) = default;
		FRegister(FRegister&&) = default;
		FRegister& operator=(FRegister&&) = default;
		
		template<typename TObject, typename TPrimitive>
		FRegister(const TObject* InObject, const TPrimitive* InPrimitive);
	};

	struct FAssetBoundElement
	{
		int32 ObjectRegistrationIndex = INDEX_NONE;
		float TexelFactor = 0.0f;
		uint32 bForceLOD : 1 = 0;
	};

	struct FAssetRecord
	{
		int32 AssetRegistrationIndex = INDEX_NONE;
		int32 AssetElementIndex = INDEX_NONE; 
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
		const UStreamableRenderAsset* StreamableRenderAsset_ForDebug = nullptr;
#endif
		friend bool operator==(const FAssetRecord& A, const FAssetRecord& B) { return A.AssetRegistrationIndex == B.AssetRegistrationIndex; }
	};

	struct FRemovedAssetRecord
	{
		TSharedPtr<int32, ESPMode::ThreadSafe> SimpleStreamableAssetManagerIndex  = nullptr;
		int32 AssetElementIndex = INDEX_NONE; 
#if SIMPLE_STREAMABLE_ASSET_MANAGER_ALLOW_DEBUG_POINTER
		const UStreamableRenderAsset* StreamableRenderAsset_ForDebug = nullptr;
#endif
		friend bool operator==(const FRemovedAssetRecord& A, const FRemovedAssetRecord& B) { return A.SimpleStreamableAssetManagerIndex == B.SimpleStreamableAssetManagerIndex; }
	};

	struct FObjectBoundsRecord
	{
		int32 BoundsIndex = INDEX_NONE;
	};
private:
	template <typename T>
	struct TSimpleSparseArray
	{
		int32 Add(T&& InElement)
		{
			if (UsedElementsCount == UsedElements.Num())
			{
				UsedElements.Add(false, GSimpleStreamableAssetManagerSparseArrayGrowSize);
				Elements.AddDefaulted(GSimpleStreamableAssetManagerSparseArrayGrowSize);
			}
			const int32 Index = UsedElements.FindAndSetFirstZeroBit(FreeElementIndexHint);
			check(Index != INDEX_NONE);
			FreeElementIndexHint = Index + 1;
			++UsedElementsCount;
			Elements[Index] = MoveTemp(InElement);
			return Index;
		}
		
		void Reset(int32 Index)
		{
			if (UsedElements.Num() > Index && UsedElements[Index])
			{
				UsedElements[Index] = false;
				FreeElementIndexHint = FMath::Min(FreeElementIndexHint, Index);
				Elements[Index] = T{};
				--UsedElementsCount;
			}
		}
		
		void Empty()
		{
			FreeElementIndexHint = 0;
			UsedElementsCount = 0;
			UsedElements.Empty();
			Elements.Empty();
		}

		int32 Num() const { return UsedElementsCount; }

		SIZE_T GetAllocatedSize(void) const
		{
			return sizeof(TSimpleSparseArray)
				+ UsedElements.GetAllocatedSize()
				+ Elements.GetAllocatedSize();
		}

		TConstArrayView<T> GetSparseView() const
		{
			const int32 Max = UsedElements.FindLast(true);
			return TConstArrayView<T>{ Elements.GetData(), Max + 1};
		}
		private:
		int32 FreeElementIndexHint = 0;
		int32 UsedElementsCount = 0;
		TBitArray<> UsedElements;
		TArray<T> Elements;
	};

	static FAutoConsoleVariableRef CVarUseSimpleStreamableAssetManager;
	ENGINE_API static int32 GUseSimpleStreamableAssetManager;

	static FAutoConsoleVariableRef CVarUseSimpleStreamableAssetManagerSparseArrayGrowSize;
	ENGINE_API static int32 GSimpleStreamableAssetManagerSparseArrayGrowSize;

	static FAutoConsoleVariableRef CVarUseSimpleStreamableAssetManagerEnsureAssetUniqueOnRegistration;
	ENGINE_API static int32 GSimpleStreamableAssetManagerEnsureAssetUniqueOnRegistration;

	static FAutoConsoleVariableRef CVarSimpleStreamableAssetManagerConsiderVisibility;
	ENGINE_API static int32 GSimpleStreamableAssetManagerConsiderVisibility;
	
	static FSimpleStreamableAssetManager* Instance;
	FCriticalSection CriticalSection;

	TLocklessGrowingStorage<FRemovedAssetRecord> RemovedAssetsRecords;
	TLocklessGrowingStorage<FRegister> RegisterRecords;
	TLocklessGrowingStorage<FUnregister> UnregisterRecords;
	TLocklessGrowingStorage<FUpdate> UpdateRecords;
	TLocklessGrowingStorage<FUpdateLastRenderTime> UpdateLastRenderTimeRecords;

	TArray<FUpdate> Pending_UpdateRecords;
	TArray<FUpdateLastRenderTime> Pending_UpdateLastRenderTimeRecords;
	TArray<FRegister> Pending_RegisterRecords;
	TArray<FUnregister> Pending_UnregisterRecords;
	TArray<FRemovedAssetRecord> Pending_RemovedAssetRecords;

	// ** Variables to manage Object registration ** //
	int32 RegisteredObjectCount = 0;
	int32 MaxObjects = 0;

	int32 FreeObjectIndexHint = 0;
	TBitArray<> ObjectUsedIndices;
	TArray<TArray<FAssetRecord>> ObjectRegistrationIndexToAssetProperty;
	TArray<FBounds4> ObjectBounds4;

	void RegisterRecord(FRegister& Record);
	void UpdateRecord(FUpdate& Record);
	void UpdateRecord(FUpdateLastRenderTime& Record);
	void UnregisterRecord(FUnregister& Record);

	// ** Variables to manage Bounds registration ** //
	void SetBounds(int32 BoundsIndex, const FBoxSphereBounds& Bounds, uint32 PackedRelativeBox, float StreamingScaleFactor, float LastRenderTime, const FVector4& RangeOrigin, float MinDistanceSq, float MinRangeSq, float MaxRangeSq);
	FBoxSphereBounds GetBounds(int32 BoundsIndex) const;

	// ** Variables to manage Assets registration ** //
	int32 FreeAssetIndexHint = 0;
	int32 UsedAssetIndices = 0;
	TBitArray<> AssetUsedIndices;
	TArray<TSimpleSparseArray<FAssetBoundElement>> AssetIndexToBounds4Index;
	// Parallel to AssetIndexToBounds4Index. Stores the asset's shared index ptr
	// so SSAM can invalidate the asset registration when all objects are removed,
	// allowing the index slot to be reclaimed.
	TArray<TSharedPtr<int32, ESPMode::ThreadSafe>> AssetIndexToSharedIndex;
	void AddRenderAssetElements(const TArrayView<FRegisteredAsset>& RegisteredAssets, int32 ObjectRegistrationIndex, bool bForceMipStreaming);
	void RemoveRenderAssetElements(int32 ObjectRegistrationIndex);

	// Used to update last render time
	void TrySetLastRenderTime(int32 BoundsIndex, float LastRenderTime);

	// ** Background task data** //
	TArray<FBoundsViewInfo> BoundsViewInfos;
	
	void GetRenderAssetScreenSize_Impl(
		EStreamableRenderAssetType AssetType,
		const int32 InAssetIndex,
		float& MaxSize,
		float& MaxSize_VisibleOnly,
		int32& MaxNumForcedLODs,
		const float MaxAssetSize,
		const int32 MaxAllowedMip,
		const TCHAR* LogPrefix) const;

	void UpdateBoundSizes_Impl(
		const TArray<FStreamingViewInfo>& ViewInfos,
		const TArray<FStreamingViewInfoExtra, TInlineAllocator<4>>& ViewInfoExtras,
		float LastUpdateTime,
		const FRenderAssetStreamingSettings& Settings);

	static void GetDistanceAndRange(
		const FUpdate& Record,
		float& MinDistanceSq, float& MinRangeSq, float& MaxRangeSq);

	void UpdateTask_Async();
	
	void GetAssetReferenceBounds_Impl(const UStreamableRenderAsset* Asset, TArray<FBox>& AssetBoxes) const;
	uint32 GetAllocatedSize_Impl() const;
public:
	static FCriticalSection* GetCriticalSection() { return Instance ? &Instance->CriticalSection : nullptr; }

	ENGINE_API static void Register(FRegister&& Record);
	ENGINE_API static void Unregister(FUnregister&& Record);
	ENGINE_API static void Update(FUpdate&& Record);
	ENGINE_API static void Update(FUpdateLastRenderTime&& Record);
	
	static bool IsEnabled() { return GUseSimpleStreamableAssetManager != 0; }
	static bool ShouldConsiderVisibility() { return GSimpleStreamableAssetManagerConsiderVisibility != 0; }
	static void Init();
	static void Shutdown();
	static void Process();

	static void UnregisterAsset(UStreamableRenderAsset* InAsset);

	static uint32 GetAllocatedSize();

	static void UpdateBoundSizes(
		const TArray<FStreamingViewInfo>& ViewInfos,
		const TArray<FStreamingViewInfoExtra, TInlineAllocator<4>>& ViewInfoExtras,
		float LastUpdateTime,
		const FRenderAssetStreamingSettings& Settings);

	static void GetRenderAssetScreenSize(
		EStreamableRenderAssetType AssetType,
		const int32 InAssetIndex,
		float& MaxSize,
		float& MaxSize_VisibleOnly,
		int32& MaxNumForcedLODs,
		const float MaxAssetSize,
		const int32 MaxAllowedMip,
		const TCHAR* LogPrefix);

	static void GetAssetReferenceBounds(const UStreamableRenderAsset* Asset, TArray<FBox>& AssetBoxes);

	template<typename TObject>
	static float GetStreamingScaleFactor(const TObject* Object, const FMatrix& LocalToWorld);
};

template<typename TObject>
float FSimpleStreamableAssetManager::GetStreamingScaleFactor(const TObject* Object, const FMatrix& LocalToWorld)
{
	return Object->CanApplyStreamableRenderAssetScaleFactor() ? LocalToWorld.GetMaximumAxisScale() : 1.f;
}

template<typename TObject, typename TPrimitive>
FSimpleStreamableAssetManager::FRegister::FRegister(const TObject* InObject, const TPrimitive* InPrimitive)
	: FUpdate(
		InObject,
		InObject->SimpleStreamableAssetManagerIndex,
		InPrimitive->Bounds,
		FSimpleStreamableAssetManager::GetStreamingScaleFactor(InObject, InPrimitive->GetRenderMatrix()),
		InObject->GetMinDrawDistance(),
		InObject->GetMaxDrawDistance(),
		InObject->GetPrimitiveSceneInfo()->LastRenderTime,
		InObject->IsForceMipStreaming())
{
	TArray<FStreamingRenderAssetPrimitiveInfo> Assets;
	if (InObject->IsSupportingStreamableRenderAssetsGathering())
	{
		InObject->GetStreamableRenderAssetInfo(InPrimitive->Bounds, Assets);
	}
	else if (const IPrimitiveComponent* Interface = InPrimitive->GetPrimitiveComponentInterface())
	{
		Interface->GetStreamableRenderAssetInfo(Assets);
	}
	else
	{
		// Primitive has to support at least one of the two ways of providing assets
		checkNoEntry(); 
	}

	// Ignore not needed assets
	RegisteredAssets.Reserve(Assets.Num());
	for (FStreamingRenderAssetPrimitiveInfo& Info : Assets)
	{
		if (Info.RenderAsset && Info.RenderAsset->IsStreamable())
		{
#if DO_CHECK
			ensure(Info.TexelFactor >= 0.f
				|| Info.RenderAsset->IsA<UStaticMesh>()
				|| Info.RenderAsset->IsA<USkeletalMesh>()
				|| (Info.RenderAsset->IsA<UTexture>() && Info.RenderAsset->GetLODGroupForStreaming() == TEXTUREGROUP_Terrain_Heightmap));
#endif
			// Otherwise check that everything is setup right. If the component is not yet registered, then the bound data is irrelevant.
			if (bForceMipStreaming || Info.CanBeStreamedByDistance(true) || Info.TexelFactor < 0.f)
			{
				RegisteredAssets.Add(FRegisteredAsset{
					.SimpleStreamableAssetManagerIndex = Info.RenderAsset->SimpleStreamableAssetManagerIndex,
					.AssetPrimitiveInfo = MoveTemp(Info)});
			}
		}
	}
}

inline int32 GetTypeHash(const FSimpleStreamableAssetManager::FAssetRecord& Object) { return Object.AssetRegistrationIndex; }
