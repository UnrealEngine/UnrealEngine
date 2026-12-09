// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanTargetPreviewLoader.h"

#include "Async/Async.h"
#include "EditorReimportHandler.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanTargetPreviewLoader)

#define LOCTEXT_NAMESPACE "MetaHumanTargetPreviewLoader"

void UMetaHumanTargetPreviewCache::Initialize()
{
	if (ChangedHandle.IsValid()) { return; }
	ChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddWeakLambda(this,
		[this](UObject* Asset, FPropertyChangedEvent&) { Invalidate(Asset); });
	ReimportManager = FReimportManager::Instance();
	ReimportHandle = ReimportManager->OnPostReimport().AddWeakLambda(this,
		[this](UObject* Asset, bool bSuccess) { if (bSuccess) { Invalidate(Asset); } });
}

void UMetaHumanTargetPreviewCache::BeginDestroy()
{
	if (ChangedHandle.IsValid())
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ChangedHandle);
		ChangedHandle.Reset();
	}
	if (ReimportHandle.IsValid() && ReimportManager)
	{
		// The manager lives until cexit; use the registered owner without invoking a getter during GC.
		ReimportManager->OnPostReimport().Remove(ReimportHandle);
		ReimportHandle.Reset();
	}
	ReimportManager = nullptr;
	Entries.Reset();
	Super::BeginDestroy();
}

void UMetaHumanTargetPreviewCache::Invalidate(UObject* Asset)
{
	if (uint64* AssetRevision = AssetRevisions.Find(Asset))
	{
		++*AssetRevision;
		++Revision;
		Entries.RemoveAll([Asset](const FEntry& Entry) { return !Entry.Asset.IsValid() || Entry.Asset.Get() == Asset; });
	}
}

uint64 UMetaHumanTargetPreviewCache::Track(UObject* Asset)
{
	for (auto It = AssetRevisions.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
	return AssetRevisions.FindOrAdd(Asset);
}

uint64 UMetaHumanTargetPreviewCache::GetAssetRevision(UObject* Asset) const
{
	const uint64* Found = AssetRevisions.Find(Asset);
	return Found ? *Found : 0;
}

TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> UMetaHumanTargetPreviewCache::Find(UObject* Asset)
{
	for (FEntry& Entry : Entries)
	{
		if (Entry.Asset.Get() == Asset)
		{
			Entry.Used = ++Clock;
			return Entry.Result;
		}
	}
	return nullptr;
}

void UMetaHumanTargetPreviewCache::Store(UObject* Asset,
	TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> Result, uint64 InRevision)
{
	if (InRevision != GetAssetRevision(Asset) || !IsValid(Asset) || !Result || Result->Meshes.IsEmpty()) { return; }
	Entries.RemoveAll([Asset](const FEntry& Entry) { return !Entry.Asset.IsValid() || Entry.Asset.Get() == Asset; });
	Entries.Add({Asset, MoveTemp(Result), ++Clock});
	constexpr int32 MaxEntries = 8;
	constexpr SIZE_T MaxBytes = 256 * 1024 * 1024;
	auto CachedBytes = [this]()
	{
		SIZE_T Bytes = 0;
		for (const FEntry& Entry : Entries)
		{
			for (const auto& Mesh : Entry.Result->Meshes)
			{
				// Include a conservative allowance for the triangle hierarchy.
				Bytes += Mesh->Mesh.GetByteCount() + SIZE_T(Mesh->Mesh.TriangleCount()) * 128;
			}
		}
		return Bytes;
	};
	while (Entries.Num() > MaxEntries || (!Entries.IsEmpty() && CachedBytes() > MaxBytes))
	{
		int32 Oldest = 0;
		for (int32 Index = 1; Index < Entries.Num(); ++Index)
		{
			if (Entries[Index].Used < Entries[Oldest].Used) { Oldest = Index; }
		}
		Entries.RemoveAt(Oldest);
	}
}

void UMetaHumanTargetPreviewLoader::Initialize(UMetaHumanTargetPreviewCache* InCache)
{
	Cache = InCache;
	if (Cache) { Cache->Initialize(); SeenCacheRevision = Cache->GetRevision(); }
	bShutdown = false;
}

void UMetaHumanTargetPreviewLoader::CancelRequest(const TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request)
{
	*Request->Cancelled = true;
	if (Request->Handle) { Request->Handle->CancelHandle(); Request->Handle.Reset(); }
	Request->Result.Reset();
	Request->ReleaseAssets();
}

void UMetaHumanTargetPreviewLoader::SetSelections(TArray<FMetaHumanTargetPreviewSelection> Selections)
{
	check(IsInGameThread());
	if (bShutdown) { return; }
	TSet<FName> Slots;
	for (const FMetaHumanTargetPreviewSelection& Selection : Selections)
	{
		if (!Selection.Asset.IsNull()) { Slots.Add(Selection.Slot); }
	}
	for (auto It = Requests.CreateIterator(); It; ++It)
	{
		if (!Slots.Contains(It.Key()))
		{
			CancelRequest(It.Value());
			OnRemoved.Broadcast(It.Key());
			It.RemoveCurrent();
		}
	}
	for (const FMetaHumanTargetPreviewSelection& Selection : Selections)
	{
		if (Selection.Asset.IsNull()) { continue; }
		const auto* Existing = Requests.Find(Selection.Slot);
		if (Existing && (*Existing)->Selection == Selection && !*(*Existing)->Cancelled) { continue; }
		if (Existing) { CancelRequest(*Existing); }
		OnRemoved.Broadcast(Selection.Slot);
		TSharedPtr<FRequest, ESPMode::ThreadSafe> Request = MakeShared<FRequest, ESPMode::ThreadSafe>();
		Request->Selection = Selection;
		Request->Generation = ++NextGeneration;
		Requests.Add(Selection.Slot, MoveTemp(Request));
	}
}

void UMetaHumanTargetPreviewLoader::Tick()
{
	check(IsInGameThread());
	if (bShutdown) { return; }
	if (Cache && SeenCacheRevision != Cache->GetRevision())
	{
		SeenCacheRevision = Cache->GetRevision();
		for (auto& Pair : Requests)
		{
			if (!*Pair.Value->Cancelled && Pair.Value->SourceAsset.IsValid()
				&& Pair.Value->CacheRevision != Cache->GetAssetRevision(Pair.Value->SourceAsset.Get()))
			{
				Restart(Pair.Value);
			}
		}
	}
	// Queue callbacks so only one snapshot or completed slot is installed per tick.
	for (auto& Pair : Requests)
	{
		const auto Request = Pair.Value;
		if (*Request->Cancelled) { continue; }
		if (Request->Result)
		{
			auto Result = MoveTemp(Request->Result);
			Request->bBuilding = false;
			Request->Error = Result->Error;
			if (!Result->Meshes.IsEmpty())
			{
				if (Cache) { Cache->Store(Request->Asset.Get(), Result, Request->CacheRevision); }
				OnReady.Broadcast(Pair.Key, Request->Asset.Get(), Request->Material.Get(), Result);
			}
			Request->ReleaseAssets();
			return;
		}
		if (Request->bLoaded)
		{
			Prepare(Request);
			return;
		}
	}
	for (auto& Pair : Requests)
	{
		if (Pair.Value->bPending && !*Pair.Value->Cancelled)
		{
			Start(Pair.Value);
			break;
		}
	}
}

void UMetaHumanTargetPreviewLoader::Restart(TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request)
{
	const FMetaHumanTargetPreviewSelection Selection = Request->Selection;
	CancelRequest(Request);
	Request = MakeShared<FRequest, ESPMode::ThreadSafe>();
	Request->Selection = Selection;
	Request->Generation = ++NextGeneration;
	OnRemoved.Broadcast(Selection.Slot);
}

void UMetaHumanTargetPreviewLoader::Start(const TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request)
{
	Request->bPending = false;
	TArray<FSoftObjectPath> Paths;
	Paths.Add(Request->Selection.Asset);
	if (!Request->Selection.Material.IsNull()) { Paths.AddUnique(Request->Selection.Material); }
	Request->Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths,
		FStreamableDelegate::CreateUObject(this, &UMetaHumanTargetPreviewLoader::Loaded,
			Request->Selection.Slot, Request->Generation),
		FStreamableManager::DefaultAsyncLoadPriority, false, true);
	if (!Request->Handle)
	{
		Request->Error = LOCTEXT("LoadStartFailed", "Could not load the target preview.");
		return;
	}
	// Store the handle before resident assets can invoke the completion callback.
	const TSharedPtr<FStreamableHandle> Handle = Request->Handle;
	Handle->StartStalledHandle();
}

void UMetaHumanTargetPreviewLoader::Loaded(FName Slot, uint64 Generation)
{
	const auto* Found = Requests.Find(Slot);
	if (bShutdown || !Found || (*Found)->Generation != Generation || *(*Found)->Cancelled) { return; }
	const auto Request = *Found;
	Request->Asset.Reset(Request->Selection.Asset.ResolveObject());
	Request->Material.Reset(Cast<UMaterialInterface>(Request->Selection.Material.ResolveObject()));
	Request->Handle.Reset();
	if (!Request->Asset.IsValid())
	{
		Request->Error = LOCTEXT("LoadFailed", "Could not load the selected template.");
		Request->ReleaseAssets();
		return;
	}
	Request->SourceAsset = Request->Asset.Get();
	Request->CacheRevision = Cache ? Cache->Track(Request->Asset.Get()) : 0;
	Request->bLoaded = true;
}

void UMetaHumanTargetPreviewLoader::Prepare(const TSharedPtr<FRequest, ESPMode::ThreadSafe>& Request)
{
	Request->bLoaded = false;
	const FName Slot = Request->Selection.Slot;
	const uint64 Generation = Request->Generation;
	if (Cache)
	{
		if (auto Result = Cache->Find(Request->Asset.Get())) { Complete(Slot, Generation, Result); return; }
	}
	UE::MetaHuman::TargetPreview::FBuildInput Input;
	if (!UE::MetaHuman::TargetPreview::Capture(Request->Asset.Get(), Input, Request->Error))
	{
		Request->ReleaseAssets();
		return;
	}
	Request->bBuilding = true;
	const TWeakObjectPtr<UMetaHumanTargetPreviewLoader> WeakThis(this);
	// The worker owns only source snapshots and a cancellation token, never UObject references.
	const auto Cancelled = Request->Cancelled;
	Async(EAsyncExecution::ThreadPool, [WeakThis, Cancelled, Input = MoveTemp(Input), Slot, Generation]() mutable
	{
		auto Result = MakeShared<UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe>(
			UE::MetaHuman::TargetPreview::Build(MoveTemp(Input), *Cancelled));
		Async(EAsyncExecution::TaskGraphMainTick, [WeakThis, Result, Slot, Generation]()
		{
			if (auto* Loader = WeakThis.Get()) { Loader->Complete(Slot, Generation, Result); }
		});
	});
}

void UMetaHumanTargetPreviewLoader::Complete(FName Slot, uint64 Generation,
	TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> Result)
{
	const auto* Found = Requests.Find(Slot);
	if (bShutdown || !Found || (*Found)->Generation != Generation || *(*Found)->Cancelled) { return; }
	if (Cache && (*Found)->CacheRevision != Cache->GetAssetRevision((*Found)->SourceAsset.Get()))
	{
		Restart(Requests.FindChecked(Slot));
		return;
	}
	(*Found)->Result = MoveTemp(Result);
}

void UMetaHumanTargetPreviewLoader::Cancel()
{
	for (auto& Pair : Requests)
	{
		if (Pair.Value->IsBusy())
		{
			CancelRequest(Pair.Value);
		}
	}
}

void UMetaHumanTargetPreviewLoader::Shutdown()
{
	bShutdown = true;
	Cancel();
	Requests.Reset();
	OnReady.Clear();
	OnRemoved.Clear();
	Cache = nullptr;
}

void UMetaHumanTargetPreviewLoader::BeginDestroy()
{
	Shutdown();
	Super::BeginDestroy();
}

bool UMetaHumanTargetPreviewLoader::IsBusy() const
{
	for (const auto& Pair : Requests)
	{
		const auto& Request = Pair.Value;
		if (!*Request->Cancelled && Request->IsBusy()) { return true; }
	}
	return false;
}

FText UMetaHumanTargetPreviewLoader::GetStatus() const
{
	int32 Pending = 0, Building = 0, Completed = 0;
	FText Error;
	for (const auto& Pair : Requests)
	{
		const auto& Request = Pair.Value;
		if (*Request->Cancelled) { continue; }
		if (!Request->Error.IsEmpty()) { Error = Request->Error; }
		else if (Request->bBuilding || Request->bLoaded || Request->Result) { ++Building; }
		else if (Request->bPending || Request->Handle) { ++Pending; }
		else { ++Completed; }
	}
	if (Pending + Building > 0)
	{
		return FText::Format(Building > 0 ? LOCTEXT("Preparing", "Preparing target preview... {0}/{1}")
			: LOCTEXT("Loading", "Loading target preview... {0}/{1}"), Completed, Completed + Pending + Building);
	}
	return Error;
}

#undef LOCTEXT_NAMESPACE
