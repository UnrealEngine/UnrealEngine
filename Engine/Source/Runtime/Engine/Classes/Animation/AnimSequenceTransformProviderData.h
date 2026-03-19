// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/TransformProviderData.h"
#include "Experimental/Containers/RobinHoodHashTable.h"
#include "RenderCommandFence.h"
#include "SkinningDefinitions.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AnimTrackPool.h"

#if WITH_EDITOR
#include "IO/IoHash.h"
#endif

#include "AnimSequenceTransformProviderData.generated.h"

class ITargetPlatform;
class USkinnedAsset;
class UAnimBankData;
class UAnimSequence;
class FAnimSequenceTransformProviderBuildAsyncCacheTask;
class UAnimSequenceTransformProviderData;
class FAnimSequenceTransformProviderProxy;
class IAnimSequenceTransformProvider;
class FDataValidationContext;

UENUM(BlueprintType)
enum class EAnimSequenceTrackLoopMode : uint8
{
	// Looping is forced for the current track.
	Loop,

	// Clamp is forced for the current track.
	Clamp
};

USTRUCT(BlueprintType)
struct FAnimSequenceTrackAutoPlayData
{
	GENERATED_USTRUCT_BODY()

	// The sequence index to play.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	int32 SequenceIndex = 0;

	// The starting time position to begin play.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float Position = 0.0f;

	// The rate multiplier to play the animation.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float PlayRate = 1.0f;

	// The duration of the blend transition in seconds. Use 0 for an instance switch.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation, meta = (ClampMin = "0.0"))
	float BlendTime = 0.0f;

	// The mode to control looping behavior.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	EAnimSequenceTrackLoopMode LoopMode = EAnimSequenceTrackLoopMode::Loop;
};

USTRUCT(BlueprintType)
struct FAnimSequenceTrackManualData
{
	GENERATED_USTRUCT_BODY()

	// The sequence index to play.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	int32 SequenceIndex = 0;

	// The time position so sample in the sequence.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float Position = 0.0f;

	// Whether to apply the previous position when updating the animation. When false, the previous position is derived from the last frame.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	uint32 bHasPreviousPosition : 1 = 0;

	// A time position to update previous frame transforms.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation, meta = (EditCondition = "bHasPreviousPosition", EditConditionHides))
	float PreviousPosition = 0.0f;

	// The mode to control looping behavior for when the position is not within the sequence bounds.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	EAnimSequenceTrackLoopMode LoopMode = EAnimSequenceTrackLoopMode::Loop;
};

USTRUCT(BlueprintType)
struct FAnimSequenceTransformProviderSequence
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	TObjectPtr<class UAnimSequence> Sequence;

	// The default rate multiplier to play the animation.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float PlayRate = 1.0f;

	// The default position to start playing the animation.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Animation)
	float Position = 0.0f;
};

class FAnimSequenceTransformProviderProxy;
class UAnimSequenceTransformProviderDataInstance;

enum class EAnimSequenceTrackPatchFlags : uint8
{
	None         = 0,
	PlayRate     = 1 << 0,
	LoopMode     = 1 << 1,
	All          = 0xFF
};
ENUM_CLASS_FLAGS(EAnimSequenceTrackPatchFlags);

class FAnimSequenceTrackPackedData
{
public:
	/////////////////////////////////////////////////////////////////////////////////////////////////
	// AutoPlay

	static FAnimSequenceTrackPackedData Pack(FAnimSequenceTrackAutoPlayData AutoPlayData, double WorldTime)
	{
		FAnimSequenceTrackPackedData Data;
		Data.SequenceIndex = AutoPlayData.SequenceIndex;
		Data.bAutoPlay = 1;
		Data.LoopMode = static_cast<uint32>(AutoPlayData.LoopMode);
		Data.PatchFlags = static_cast<uint32>(EAnimSequenceTrackPatchFlags::All);
		Data.bHasPreviousPosition = false;
		Data.Auto.ReferenceTimestamp = GetTimestamp(WorldTime, AutoPlayData.Position, AutoPlayData.PlayRate);
		Data.Auto.Position = AutoPlayData.Position;
		Data.Auto.PreviousPosition = AutoPlayData.Position;
		Data.Auto.PlayRate = AutoPlayData.PlayRate;
		Data.Auto.BlendTime = AutoPlayData.BlendTime;
		return Data;
	}

	bool IsAutoPlay() const
	{
		return bAutoPlay;
	}

	/////////////////////////////////////////////////////////////////////////////////////////////////
	// Manual

	static FAnimSequenceTrackPackedData Pack(FAnimSequenceTrackManualData ManualData, float SequenceLength)
	{
		FAnimSequenceTrackPackedData Data;
		Data.SequenceIndex = ManualData.SequenceIndex;
		Data.bAutoPlay = 0;
		Data.LoopMode = static_cast<uint32>(ManualData.LoopMode);
		Data.PatchFlags = static_cast<uint32>(EAnimSequenceTrackPatchFlags::All);
		Data.bHasPreviousPosition = ManualData.bHasPreviousPosition;
		Data.Manual.Position = GetPosition(ManualData.LoopMode, ManualData.Position, SequenceLength);
		Data.Manual.PreviousPosition = ManualData.bHasPreviousPosition ? GetPosition(ManualData.LoopMode, ManualData.PreviousPosition, SequenceLength) : Data.Manual.Position;
		return Data;
	}

	bool IsManual() const
	{
		return !bAutoPlay;
	}

	/////////////////////////////////////////////////////////////////////////////////////////////////

	int32 GetSequenceIndex() const
	{
		return SequenceIndex;
	}

	float GetPosition(double WorldTime, double SequenceLength) const
	{
		if (bAutoPlay)
		{
			const double Position = (WorldTime - Auto.ReferenceTimestamp) * Auto.PlayRate;
			return GetPosition(GetLoopMode(), static_cast<float>(Position), static_cast<float>(SequenceLength));
		}
		return Manual.Position;
	}

	float GetPreviousPosition() const
	{
		return bAutoPlay ? Auto.PreviousPosition : Manual.PreviousPosition;
	}

	bool HasPreviousPosition() const
	{
		return bHasPreviousPosition;
	}

	void SetLoopMode(EAnimSequenceTrackLoopMode NewLoopMode)
	{
		LoopMode = static_cast<uint32>(NewLoopMode);
		PatchFlags |= (uint32)EAnimSequenceTrackPatchFlags::LoopMode;
	}

	EAnimSequenceTrackLoopMode GetLoopMode() const
	{
		return static_cast<EAnimSequenceTrackLoopMode>(LoopMode);
	}

	float GetBlendTime() const
	{
		return IsAutoPlay() ? Auto.BlendTime : 0.0f;
	}

	void ResetPatchFlags()
	{
		PatchFlags = 0;
	}

	EAnimSequenceTrackPatchFlags GetPatchFlags() const
	{
		return static_cast<EAnimSequenceTrackPatchFlags>(PatchFlags);
	}

	void SetPlayRate(float NewPlayRate, double WorldTime)
	{
		check(IsAutoPlay());
		const double Position = (WorldTime - Auto.ReferenceTimestamp) * Auto.PlayRate;
		Auto.ReferenceTimestamp = GetTimestamp(WorldTime, static_cast<float>(Position), NewPlayRate);
		Auto.PlayRate = NewPlayRate;
		PatchFlags |= (uint32)EAnimSequenceTrackPatchFlags::PlayRate;
	}

	float GetPlayRate() const
	{
		return IsAutoPlay() ? Auto.PlayRate : 0.0f;
	}

	ENGINE_API void Serialize(FArchive& Ar);

	void PostLoad(double WorldTime)
	{
		if (IsAutoPlay())
		{
			Auto.ReferenceTimestamp = GetTimestamp(WorldTime, Auto.Position, Auto.PlayRate);
		}
	}

	void Tick(float Position)
	{
		if (IsAutoPlay())
		{
			Auto.PreviousPosition = Position;
			bHasPreviousPosition = true;
		}
	}

private:
	static float GetPosition(EAnimSequenceTrackLoopMode LoopMode, float Position, float SequenceLength)
	{
		if (LoopMode == EAnimSequenceTrackLoopMode::Loop)
		{
			if (SequenceLength >= 0.0f)
			{
				Position = SequenceLength == 0.0f ? 0.0f : FMath::Fmod(Position, SequenceLength);

				// Returns a negative range if input is negative.
				if (Position < 0.0f)
				{
					Position += SequenceLength;
				}
			}
		}
		else
		{
			Position = FMath::Clamp(Position, 0.0f, SequenceLength);
		}
		return Position;
	}

	static double GetTimestamp(double WorldTime, float Position, float PlayRate)
	{
		if (FMath::Abs(PlayRate) > UE_SMALL_NUMBER)
		{
			return WorldTime - static_cast<double>(Position / PlayRate);
		}
		return WorldTime;
	}

	uint32 SequenceIndex : 20;
	uint32 LoopMode : 1;
	uint32 bAutoPlay : 1;
	uint32 bHasPreviousPosition : 1;
	uint32 PatchFlags : 8;

	union
	{
		struct
		{
			double ReferenceTimestamp;
			float Position;
			float PreviousPosition;
			float PlayRate;
			float BlendTime;
		} Auto;

		struct
		{
			float Position;
			float PreviousPosition;
		} Manual;
	};

	friend class FAnimSequenceTransformProvider;
};

inline FArchive& operator <<(FArchive& Ar, FAnimSequenceTrackPackedData& Data)
{
	Data.Serialize(Ar);
	return Ar;
}

using FAnimSequenceTrackPool = TAnimTrackPool<FAnimSequenceTrackPackedData>;

class FAnimSequenceTrackRenderData
{
public:
	FAnimSequenceTrackRenderData() = default;
	FAnimSequenceTrackRenderData(const FAnimSequenceTrackRenderData&) = default;
	FAnimSequenceTrackRenderData& operator=(const FAnimSequenceTrackRenderData&) = default;

	FAnimSequenceTrackRenderData(const FAnimSequenceTrackPackedData& Data)
	{
		*this = Data;
	}

	FAnimSequenceTrackRenderData& operator=(const FAnimSequenceTrackPackedData& PackedData)
	{
		Source = PackedData;
		Target = PackedData;
		BlendWeight = 0.0f;
		return *this;
	}

	bool IsBlending() const
	{
		// The check for BlendWeight > 0 is for blending two positions of the same sequence.
		return Source.GetSequenceIndex() != Target.GetSequenceIndex() || BlendWeight > 0.0f;
	}

	float GetBlendWeight() const { return BlendWeight; }

	const FAnimSequenceTrackPackedData& GetSource() const { return Source; }
	const FAnimSequenceTrackPackedData& GetTarget() const { return Target; }

	ENGINE_API void Patch(const FAnimSequenceTrackPackedData& Request, double WorldTime, bool bWasActive);

	ENGINE_API void Tick(float DeltaTime, float SourcePosition, float TargetPosition);

private:
	FAnimSequenceTrackPackedData Source;
	FAnimSequenceTrackPackedData Target;
	float BlendWeight = 0.0f;
};

using FAnimSequenceTrackRenderPool = TAnimTrackPool<FAnimSequenceTrackRenderData>;

class FAnimSequenceTransformProviderRenderData
{
public:
	ENGINE_API ~FAnimSequenceTransformProviderRenderData();

private:
	void Patch(FAnimSequenceTrackPool::FPatch&& Patch, double WorldTime);
	void InsertProxy(FInstancedSkinningSceneExtensionProxy* Proxy);
	void RemoveProxy(FInstancedSkinningSceneExtensionProxy* Proxy);

	FAnimSequenceTrackRenderPool Tracks;
	Experimental::TRobinHoodHashSet<FInstancedSkinningSceneExtensionProxy*> Proxies;

	friend FAnimSequenceTransformProviderProxy;
	friend UAnimSequenceTransformProviderDataInstance;
};

class FAnimSequenceTransformProviderProxy : public FTransformProviderRenderProxy
{
	friend class UAnimSequenceTransformProviderDataInstance;
	friend class UAnimSequenceTransformProviderData;

	ENGINE_API FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderSequence> Sequences, FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy);
	ENGINE_API FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderSequence> Sequences, FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy, FAnimSequenceTransformProviderRenderData& RenderData);

public:
	virtual void CreateRenderThreadResources(FSceneInterface& Scene, FRHICommandListBase& RHICmdList) override;
	virtual void DestroyRenderThreadResources() override;

	FAnimSequenceTrackRenderPool& GetTracks()
	{
		return *Tracks;
	}

	TConstArrayView<FAnimSequenceTransformProviderSequence> GetSequences() const
	{
		return Sequences;
	}

	FInstancedSkinningSceneExtensionProxy* GetSceneExtensionProxy() const
	{
		return SceneExtensionProxy;
	}

private:
	TConstArrayView<FAnimSequenceTransformProviderSequence> Sequences;
	TUniquePtr<FAnimSequenceTrackRenderPool> TrackAllocator;
	FAnimSequenceTransformProviderRenderData* RenderData = nullptr;
	FAnimSequenceTrackRenderPool* Tracks;
	FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy = nullptr;
	const USkinnedAsset* SkinnedAsset = nullptr;
	IAnimSequenceTransformProvider* AnimSequenceTransformProvider = nullptr;
};

class IAnimSequenceTransformProvider
{
public:
	virtual ~IAnimSequenceTransformProvider() = default;

	virtual void RegisterProxy(FAnimSequenceTransformProviderProxy* Proxy) {}
	virtual void UnregisterProxy(FAnimSequenceTransformProviderProxy* Proxy) {}
};

struct FAnimSequenceTransformProviderCachedData
{
	TArray<FBoxSphereBounds> SequenceBounds;
};

inline FArchive& operator<<(FArchive& Ar, FAnimSequenceTransformProviderCachedData& CachedData)
{
	Ar << CachedData.SequenceBounds;
	return Ar;
}

UCLASS(config = Engine, hidecategories = Object, MinimalAPI, BlueprintType)
class UAnimSequenceTransformProviderData : public UTransformProviderData
{
	GENERATED_BODY()

public:
	virtual bool IsEnabled() const override;
	virtual const FGuid& GetTransformProviderID() const override;
	virtual uint32 GetUniqueAnimationCount() const override;
	virtual bool UsesSkeletonBatching() const override;
	virtual bool HasAnimationBounds() const override;
	virtual bool GetAnimationBounds(uint32 AnimationIndex, FRenderBounds& OutBounds) const override;
	virtual bool IsCompiling() const override;
	virtual uint32 GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const override;
	virtual FTransformProviderRenderProxy* CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* ExtensionProxy) const override;
	virtual void BeginDestroy() override;
	virtual bool IsReadyForFinishDestroy() override;
	virtual UTransformProviderData* GetRootTransformProvider() override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
	virtual void PostSaveRoot(FObjectPostSaveRootContext SaveContext) override;
	virtual void PostLoad() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void BeginCacheForCookedPlatformData(const ITargetPlatform* TargetPlatform) override;
	virtual bool IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform) override;
	virtual void ClearAllCachedCookedPlatformData() override;

	/** Try to cancel any pending async tasks. Returns true if there is no more async tasks pending, false otherwise. */
	bool TryCancelAsyncTasks();

	/** Returns false if there is currently an async task running */
	bool IsAsyncTaskComplete() const;

	/** Wait until all async tasks are complete, up to a time limit. Returns true if all tasks are completed. */
	bool WaitForAsyncTasks(float TimeLimitSeconds);
#endif

public:
	// Returns the skinned asset for the transform provider.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API USkinnedAsset* GetSkinnedAsset() const;

	// Returns the play length for a sequence.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API const TArray<struct FAnimSequenceTransformProviderSequence>& GetSequences() const;

	// Returns the play length for a sequence.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API float GetSequencePlayLength(int32 SequenceIndex) const;

#if WITH_EDITOR
	// Creates a transform provider data asset from an AnimBankData asset.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence", meta = (DevelopmentOnly))
	static ENGINE_API UAnimSequenceTransformProviderData* CreateFromAnimBankData(UAnimBankData* InAnimBankData);

	// Creates a transform provider data asset from an AnimBank asset.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence", meta = (DevelopmentOnly))
	static ENGINE_API UAnimSequenceTransformProviderData* CreateFromAnimBank(UAnimBank* InAnimBank);
#endif

protected:
	bool IsValidFor(FInstancedSkinningSceneExtensionProxy* ExtensionProxy) const;

private:
	virtual void SetParentProvider(UAnimSequenceTransformProviderData* Provider);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = TransformProvider, meta = (AllowPrivateAccess = "true", ShowOnlyInnerProperties))
	TObjectPtr<USkinnedAsset> SkinnedAsset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = TransformProvider, meta = (AllowPrivateAccess = "true", ShowOnlyInnerProperties))
	TObjectPtr<UAnimSequenceTransformProviderData> ParentProvider;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = TransformProvider, meta = (AllowPrivateAccess = "true", ShowOnlyInnerProperties, EditCondition = "ParentProvider == nullptr"))
	TArray<struct FAnimSequenceTransformProviderSequence> Sequences;

	double GetWorldTime() const;

	FRenderCommandFence DestroyFence;

	FAnimSequenceTransformProviderCachedData CachedData;

#if WITH_EDITOR
	FIoHash CreateDerivedDataKeyHash(const ITargetPlatform* TargetPlatform);
	FIoHash BeginCacheDerivedData(const ITargetPlatform* TargetPlatform);
	FAnimSequenceTransformProviderCachedData* CacheDerivedData(const ITargetPlatform* TargetPlatform);
	bool PollCacheDerivedData(const FIoHash& KeyHash) const;
	bool PollCacheDerivedData() const;
	void EndCacheDerivedData(const FIoHash& KeyHash);
	void FinishCacheDerivedData();

	FIoHash DataKeyHash;
	TMap<FIoHash, TUniquePtr<FAnimSequenceTransformProviderCachedData>> DataByPlatformKeyHash;
	TMap<FIoHash, TPimplPtr<FAnimSequenceTransformProviderBuildAsyncCacheTask>> CacheTasksByKeyHash;
#endif

	friend class UAnimSequenceTransformProviderDataInstance;
	friend class FAnimSequenceTransformProviderCompilingManager;
};

UCLASS(config = Engine, hidecategories = Object, MinimalAPI, BlueprintType, Within = InstancedSkinnedMeshComponent, NotBlueprintable, NotPlaceable)
class UAnimSequenceTransformProviderDataInstance : public UAnimSequenceTransformProviderData
{
	GENERATED_BODY()

public:
	virtual bool IsEnabled() const override;
	virtual uint32 GetUniqueAnimationCount() const override;
	virtual uint32 GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const override;
	virtual bool HasAnimationBounds() const;
	virtual bool GetAnimationBounds(uint32 AnimationIndex, FRenderBounds& OutBounds) const override;
	virtual bool IsCompiling() const override;
	virtual FTransformProviderRenderProxy* CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* ExtensionProxy) const override;
	virtual void BeginDestroy() override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void SubmitChanges() override;

public:
	// Copies items from this anim bank to create a new anim bank instance.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	static ENGINE_API UAnimSequenceTransformProviderDataInstance* CreateAnimSequenceTransformProviderDataInstance(UAnimSequenceTransformProviderData* ProviderData, UInstancedSkinnedMeshComponent* Owner);

	// Allocates a new track with auto play data, or -1 if the track allocation failed.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API int32 AllocateAutoPlayTrack(const FAnimSequenceTrackAutoPlayData& Data);

	// Allocates a new track with manual play data, or -1 if the track allocation failed.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API int32 AllocateManualTrack(const FAnimSequenceTrackManualData& Data);

	// Updates a track with auto play data. Returns whether the update succeeded.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API bool UpdateAutoPlayTrack(int32 TrackIndex, const FAnimSequenceTrackAutoPlayData& Data);

	// Updates a track with manual data. Returns whether the update succeeded.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API bool UpdateManualTrack(int32 TrackIndex, const FAnimSequenceTrackManualData& Data);

	// Deallocates a track. Returns whether the deallocation succeeded.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API bool DeallocateTrack(int32 TrackIndex);

	// Get the sequence index currently playing on a track
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API int32 GetSequenceIndex(int32 TrackIndex) const;

	// Assigns a new play rate to an existing track.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API bool SetPlayRate(int32 TrackIndex, float PlayRate);

	// Get current play rate of a track.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API float GetPlayRate(int32 TrackIndex) const;

	// Assigns a new loop mode to an existing track.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API bool SetLoopMode(int32 TrackIndex, EAnimSequenceTrackLoopMode LoopMode);

	// Get current loop mode of a track.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API EAnimSequenceTrackLoopMode GetLoopMode(int32 TrackIndex) const;

	// Get current position of a track.
	UFUNCTION(BlueprintCallable, Category = "TransformProviders|AnimSequence")
	ENGINE_API float GetPosition(int32 TrackIndex) const;

private:
	void MarkOwnerRenderStateDirty();
	void SetParentProvider(UAnimSequenceTransformProviderData* Provider) override;

	// Cached owner component for efficient dirty marking.
	UInstancedSkinnedMeshComponent* CachedOwnerComponent = nullptr;

	// Prevents redundant MarkRenderDynamicDataDirty calls within a frame.
	bool bPendingRenderStateDirty = false;

	// Defers initialization of timestamps after serialization until the world is available.
	bool bNeedsPostLoadInit = false;

	FAnimSequenceTrackPool Tracks;
	TUniquePtr<FAnimSequenceTransformProviderRenderData> RenderData{ new FAnimSequenceTransformProviderRenderData };
	FRenderCommandFence InstanceDestroyFence;
	UE::FMutex SubmitChangesMutex;

	friend class UAnimSequenceTransformProviderData;
};