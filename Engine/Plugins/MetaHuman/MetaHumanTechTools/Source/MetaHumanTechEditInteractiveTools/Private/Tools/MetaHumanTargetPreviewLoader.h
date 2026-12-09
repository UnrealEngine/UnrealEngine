// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/MetaHumanTargetPreviewBuilder.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "MetaHumanTargetPreviewLoader.generated.h"

struct FStreamableHandle;
class FReimportManager;
class UMaterialInterface;

struct FMetaHumanTargetPreviewSelection
{
	FName Slot;
	FSoftObjectPath Asset;
	FSoftObjectPath Material;
	bool operator==(const FMetaHumanTargetPreviewSelection& Other) const
	{
		return Slot == Other.Slot && Asset == Other.Asset && Material == Other.Material;
	}
};

/** Shared, bounded geometry cache. Invalidated when source assets change or are reimported. */
UCLASS()
class UMetaHumanTargetPreviewCache : public UObject
{
	GENERATED_BODY()
public:
	void Initialize();
	virtual void BeginDestroy() override;
	TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> Find(UObject* Asset);
	void Store(UObject* Asset, TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> Result, uint64 Revision);
	uint64 GetRevision() const { return Revision; }
	uint64 Track(UObject* Asset);
	uint64 GetAssetRevision(UObject* Asset) const;
private:
	void Invalidate(UObject* Asset);
	struct FEntry
	{
		TWeakObjectPtr<UObject> Asset;
		TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> Result;
		uint64 Used = 0;
	};
	TArray<FEntry> Entries;
	TMap<TWeakObjectPtr<UObject>, uint64> AssetRevisions;
	uint64 Revision = 0;
	uint64 Clock = 0;
	FDelegateHandle ChangedHandle;
	FDelegateHandle ReimportHandle;
	FReimportManager* ReimportManager = nullptr;
};

/** Async loading and geometry preparation, independent of any tool or preview world. */
UCLASS()
class UMetaHumanTargetPreviewLoader : public UObject
{
	GENERATED_BODY()
public:
	void Initialize(UMetaHumanTargetPreviewCache* InCache);
	void SetSelections(TArray<FMetaHumanTargetPreviewSelection> InSelections);
	void Tick();
	void Cancel();
	void Shutdown();
	virtual void BeginDestroy() override;
	bool IsBusy() const;
	FText GetStatus() const;
	using FResultPtr = TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe>;
	DECLARE_MULTICAST_DELEGATE_FourParams(FOnReady, FName, UObject*, UMaterialInterface*, FResultPtr);
	FOnReady OnReady;
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRemoved, FName);
	FOnRemoved OnRemoved;
private:
	struct FRequest
	{
		FMetaHumanTargetPreviewSelection Selection;
		uint64 Generation = 0;
		uint64 CacheRevision = 0;
		TSharedPtr<FStreamableHandle> Handle;
		TWeakObjectPtr<UObject> SourceAsset;
		TStrongObjectPtr<UObject> Asset;
		TStrongObjectPtr<UMaterialInterface> Material;
		TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> Cancelled = MakeShared<FThreadSafeBool, ESPMode::ThreadSafe>(false);
		bool bPending = true;
		bool bBuilding = false;
		bool bLoaded = false;
		FResultPtr Result;
		FText Error;
		bool IsBusy() const { return bPending || Handle || bLoaded || bBuilding || Result; }
		void ReleaseAssets() { Asset.Reset(); Material.Reset(); }
	};
	void Start(const TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request);
	void Loaded(FName Slot, uint64 Generation);
	void Prepare(const TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request);
	void Restart(TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request);
	void Complete(FName Slot, uint64 Generation,
		TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> Result);
	void CancelRequest(const TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request);
	UPROPERTY()
	TObjectPtr<UMetaHumanTargetPreviewCache> Cache;
	TMap<FName, TSharedPtr<FRequest, ESPMode::ThreadSafe>> Requests;
	uint64 NextGeneration = 0;
	uint64 SeenCacheRevision = 0;
	bool bShutdown = false;
};
