// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechTrackerModels.h"

#include "Async/Async.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "MHTechModelLoad.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "Widgets/Notifications/SNotificationList.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MHTechTrackerModels)

#define LOCTEXT_NAMESPACE "FaceContourTracker"

TAutoConsoleVariable<FString> CVarMHTechFaceTrackerBackend{ TEXT("mh.TechTools.FaceTracker.Backend"),
#if PLATFORM_WINDOWS
	"NNERuntimeORTDml", TEXT("Controls which NNE backend is used. Tested options are \"NNERuntimeORTDml\" or \"NNERuntimeORTCpu\""),
#elif PLATFORM_LINUX
	"NNERuntimeORTCpu", TEXT("Controls which NNE backend is used. Tested options are \"NNERuntimeORTCpu\""),
#elif PLATFORM_MAC
	"NNERuntimeORTCpu", TEXT("Controls which NNE backend is used. Tested options are \"NNERuntimeORTCpu\""),
#else // Console
	"NNERuntimeORTCpu", TEXT("Controls which NNE backend is used. Tested options are \"NNERuntimeORTCpu\""),
#endif
	ECVF_Default };

UMHTechTrackerModels::UMHTechTrackerModels()
{
	FaceDetectorModelData = TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanCoreTech/GenericTracker/FaceDetector.FaceDetector")));
	FullFaceTrackerModelData = TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/FaceTracker.FaceTracker")));
	BrowsDenseTrackerModelData =
		TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/LeftBrowWholeFace.LeftBrowWholeFace")));
	EyesDenseTrackerModelData = TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/LeftEye.LeftEye")));
	MouthDenseTrackerModelData = TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/Lips.Lips")));
	LipzipDenseTrackerModelData = TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/LipZip.LipZip")));
	NasioLabialsDenseTrackerModelData =
		TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/NasolabialNose.NasolabialNose")));
	ChinDenseTrackerModelData = TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/Chin.Chin")));
	TeethDenseTrackerModelData = TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/Teeth.Teeth")));
	TeethConfidenceTrackerModelData =
		TSoftObjectPtr<UNNEModelData>(FSoftObjectPath(TEXT("/MetaHumanTrackingContent/GenericTracker/TeethConfidence.TeethConfidence")));
}

TArray<TSoftObjectPtr<UNNEModelData>> UMHTechTrackerModels::GetTrackerModelData() const
{
	return { FaceDetectorModelData, FullFaceTrackerModelData, BrowsDenseTrackerModelData, EyesDenseTrackerModelData, MouthDenseTrackerModelData,
		LipzipDenseTrackerModelData, NasioLabialsDenseTrackerModelData, ChinDenseTrackerModelData, TeethDenseTrackerModelData,
		TeethConfidenceTrackerModelData };
}

TArray<TSharedPtr<UE::NNE::IModelInstanceRunSync>> UMHTechTrackerModels::GetTrackerModels() const
{
	return { FaceDetectorModel, FullFaceTrackerModel, BrowsDenseTrackerModel, EyesDenseTrackerModel, MouthDenseTrackerModel, LipzipDenseTrackerModel,
		NasioLabialsDenseTrackerModel, ChinDenseTrackerModel, TeethDenseTrackerModel, TeethConfidenceTrackerModel };
}

bool UMHTechTrackerModels::SetTrackerModels()
{
	if (LoadedTrackerModels.Num() != GetTrackerModels().Num())
	{
		return false;
	}

	FaceDetectorModel = LoadedTrackerModels[0];
	FullFaceTrackerModel = LoadedTrackerModels[1];
	BrowsDenseTrackerModel = LoadedTrackerModels[2];
	EyesDenseTrackerModel = LoadedTrackerModels[3];
	MouthDenseTrackerModel = LoadedTrackerModels[4];
	LipzipDenseTrackerModel = LoadedTrackerModels[5];
	NasioLabialsDenseTrackerModel = LoadedTrackerModels[6];
	ChinDenseTrackerModel = LoadedTrackerModels[7];
	TeethDenseTrackerModel = LoadedTrackerModels[8];
	TeethConfidenceTrackerModel = LoadedTrackerModels[9];

	return true;
}

TArray<FSoftObjectPath> UMHTechTrackerModels::GetTrackerModelDataAsSoftObjectPaths() const
{
	TArray<TSoftObjectPtr<UNNEModelData>> TrackerModelData = GetTrackerModelData();
	TArray<FSoftObjectPath> TrackerModelDataSoftObjectPaths;
	TrackerModelDataSoftObjectPaths.Reserve(TrackerModelData.Num());

	for (const TSoftObjectPtr<UNNEModelData>& ModelData : TrackerModelData)
	{
		TrackerModelDataSoftObjectPaths.Emplace(ModelData.ToSoftObjectPath());
	}

	return TrackerModelDataSoftObjectPaths;
}

bool UMHTechTrackerModels::CanProcess() const
{
	// TODO we want to add more validation here that the NNE models have the right number of outputs if possible
	// but needs extra functionality adding to the Pipeline HyprSense node
	for (const TSoftObjectPtr<UNNEModelData>& ModelData : GetTrackerModelData())
	{
		if (ModelData.IsNull())
		{
			return false;
		}
	}

	// we don't need to check the tracker models are valid, just the tracker model data

	return true;
}

void UMHTechTrackerModels::LoadTrackers(bool bInShowProgressNotification, TFunction<void(bool)>&& Callback)
{
	check(IsInGameThread());
	TrackerLoadCallbacks.Add(MoveTemp(Callback));

	if (bInShowProgressNotification && !AreTrackerModelsLoaded() && !LoadNotification.IsValid())
	{
		FNotificationInfo Info(LOCTEXT("LoadTrackersNotification", "Loading trackers..."));
		Info.bFireAndForget = false;
		LoadNotification = FSlateNotificationManager::Get().AddNotification(Info);
		if (LoadNotification.IsValid())
		{
			LoadNotification.Pin()->SetCompletionState(SNotificationItem::CS_Pending);
		}
	}

	// Join an existing request on this loader instead of creating duplicate sessions.
	if (ActiveTrackerLoad)
	{
		return;
	}
	const TSharedRef<FMHTechModelLoad> Load = MakeShared<FMHTechModelLoad>();
	Load->Backend = GetNNEBackend();
	ActiveTrackerLoad = Load;
	const TWeakObjectPtr<UMHTechTrackerModels> WeakThis(this);
	FStreamableManager& StreamableManager = UAssetManager::GetStreamableManager();
	TrackersLoadHandle = StreamableManager.RequestAsyncLoad(GetTrackerModelDataAsSoftObjectPaths(),
		[WeakThis, Load]()
		{
			UMHTechTrackerModels* Self = WeakThis.Get();
			if (!Self || Self->ActiveTrackerLoad != Load || Load->bCancelled.load())
			{
				return;
			}
			if (!Self->LoadedTrackerModels.IsEmpty() && Self->AreTrackerModelsLoaded())
			{
				Self->CompleteTrackerModelLoad(Load, true);
				return;
			}
			if (!Self->PrepareTrackerModels(*Load))
			{
				Self->CompleteTrackerModelLoad(Load, false);
				return;
			}
			Self->StartTrackerModelLoad(Load);
		}, FStreamableManager::DefaultAsyncLoadPriority, false, true);
	if (!TrackersLoadHandle.IsValid())
	{
		CompleteTrackerModelLoad(Load, false);
	}
	else
	{
		// Publish the handle before resident assets can complete inline and invoke failure cleanup or a reentrant load.
		const TSharedPtr<FStreamableHandle> Handle = TrackersLoadHandle;
		Handle->StartStalledHandle();
	}
}

void UMHTechTrackerModels::StartTrackerModelLoad(const TSharedRef<FMHTechModelLoad>& Load)
{
	const TWeakObjectPtr<UMHTechTrackerModels> WeakThis(this);
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, Load]()
		{
			const bool bSucceeded = Load->CreateInstances();
			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, Load, bSucceeded]()
				{
					if (UMHTechTrackerModels* Self = WeakThis.Get())
					{
						Self->CompleteTrackerModelLoad(Load, bSucceeded);
					}
				});
		});
}

void UMHTechTrackerModels::CompleteTrackerModelLoad(const TSharedRef<FMHTechModelLoad>& Load, bool bSucceeded)
{
	check(IsInGameThread());
	if (ActiveTrackerLoad != Load || Load->bCancelled.load())
	{
		return;
	}
	bSucceeded &= Load->Backend == GetNNEBackend();
	if (bSucceeded && !Load->Instances.IsEmpty())
	{
		PublishTrackerModels(*Load);
	}
	bSucceeded &= AreTrackerModelsLoaded();
	if (!bSucceeded)
	{
		ResetTrackerModels();
		if (TrackersLoadHandle.IsValid())
		{
			TrackersLoadHandle->ReleaseHandle();
			TrackersLoadHandle.Reset();
		}
	}
	ActiveTrackerLoad.Reset();
	if (LoadNotification.IsValid())
	{
		LoadNotification.Pin()->SetCompletionState(bSucceeded ? SNotificationItem::CS_None : SNotificationItem::CS_Fail);
		LoadNotification.Pin()->ExpireAndFadeout();
		LoadNotification.Reset();
	}

	// Callbacks may start another load. Detach them before notifying consumers.
	TArray<TFunction<void(bool)>> Callbacks = MoveTemp(TrackerLoadCallbacks);
	for (const TFunction<void(bool)>& Callback : Callbacks)
	{
		Callback(bSucceeded);
	}
}

void UMHTechTrackerModels::CancelLoadTrackers()
{
	check(IsInGameThread());
	if (ActiveTrackerLoad)
	{
		// An in-flight NNE call cannot be interrupted. Stop between models and discard its eventual result.
		ActiveTrackerLoad->bCancelled.store(true);
		ActiveTrackerLoad.Reset();
	}
	TrackerLoadCallbacks.Reset();
	if (TrackersLoadHandle.IsValid())
	{
		TrackersLoadHandle->CancelHandle();
		TrackersLoadHandle.Reset();
	}
	if (LoadNotification.IsValid())
	{
		LoadNotification.Pin()->SetCompletionState(SNotificationItem::CS_Fail);
		LoadNotification.Pin()->ExpireAndFadeout();
		LoadNotification.Reset();
	}
}

void UMHTechTrackerModels::BeginDestroy()
{
	CancelLoadTrackers();
	Super::BeginDestroy();
}

bool UMHTechTrackerModels::LoadTrackersSynchronous()
{
	check(IsInGameThread());
	// A synchronous consumer may take over a shared async load. Its completion still belongs to all waiting consumers.
	TArray<TFunction<void(bool)>> Callbacks = MoveTemp(TrackerLoadCallbacks);
	const TSharedPtr<SNotificationItem> Notification = LoadNotification.Pin();
	LoadNotification.Reset();
	CancelLoadTrackers();
	bool bLoadSucceeded = !LoadedTrackerModels.IsEmpty() && AreTrackerModelsLoaded();
	if (!bLoadSucceeded)
	{
		FStreamableManager& StreamableManager = UAssetManager::GetStreamableManager();
		StreamableManager.RequestSyncLoad(GetTrackerModelDataAsSoftObjectPaths());
		bLoadSucceeded = CreateTrackerModels();
	}
	if (Notification.IsValid())
	{
		Notification->SetCompletionState(bLoadSucceeded ? SNotificationItem::CS_None : SNotificationItem::CS_Fail);
		Notification->ExpireAndFadeout();
	}
	for (const TFunction<void(bool)>& Callback : Callbacks)
	{
		Callback(bLoadSucceeded);
	}
	return bLoadSucceeded;
}

bool UMHTechTrackerModels::AreTrackerModelsLoaded() const
{
	if (LoadedTrackerBackend.IsEmpty() || LoadedTrackerBackend != GetNNEBackend())
	{
		return false;
	}

	TArray<TSoftObjectPtr<UNNEModelData>> ModelData = GetTrackerModelData();
	TArray<TSharedPtr<UE::NNE::IModelInstanceRunSync>> Models = GetTrackerModels();
	for (int i = 0; i < ModelData.Num(); i++)
	{
		if (!ModelData[i].IsNull() && (!ModelData[i].IsLoaded() || !Models[i].IsValid()))
		{
			return false;
		}
	}

	return true;
}

bool UMHTechTrackerModels::IsLoadingTrackers() const
{
	return ActiveTrackerLoad.IsValid();
}

void UMHTechTrackerModels::ResetTrackerModels()
{
	LoadedTrackerBackend.Reset();
	LoadedTrackerModelData.Reset();
	LoadedTrackerModels.Reset();
	FaceDetectorModel.Reset();
	FullFaceTrackerModel.Reset();
	BrowsDenseTrackerModel.Reset();
	EyesDenseTrackerModel.Reset();
	MouthDenseTrackerModel.Reset();
	LipzipDenseTrackerModel.Reset();
	NasioLabialsDenseTrackerModel.Reset();
	ChinDenseTrackerModel.Reset();
	TeethDenseTrackerModel.Reset();
	TeethConfidenceTrackerModel.Reset();
}

bool UMHTechTrackerModels::PrepareTrackerModels(FMHTechModelLoad& Load)
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(MetaHuman_PrepareTrackerModels);
	using namespace UE::NNE;
	ResetTrackerModels();
	const TArray<TSoftObjectPtr<UNNEModelData>> ModelDataArray = GetTrackerModelData();
	Load.bGPU = Load.Backend == TEXT("NNERuntimeORTDml");

	for (const TSoftObjectPtr<UNNEModelData>& ModelData : ModelDataArray)
	{
		if (!ModelData.IsLoaded())
		{
			return false;
		}
		LoadedTrackerModelData.Add(ModelData.Get());
	}

	// CreateModel accesses runtime UObjects and model-data caches. Only the native instance factories run off-thread.
	if (Load.bGPU)
	{
		TWeakInterfacePtr<INNERuntimeGPU> Runtime = GetRuntime<INNERuntimeGPU>(Load.Backend);
		if (!Runtime.IsValid())
		{
			return false;
		}
		for (UNNEModelData* ModelData : LoadedTrackerModelData)
		{
			TSharedPtr<IModelGPU> Model = Runtime->CreateModelGPU(ModelData);
			if (!Model)
			{
				return false;
			}
			Load.Factories.Add([Model]() -> FMHTechModelLoad::FInstance { return Model->CreateModelInstanceGPU(); });
		}
	}
	else
	{
		TWeakInterfacePtr<INNERuntimeCPU> Runtime = GetRuntime<INNERuntimeCPU>(Load.Backend);
		if (!Runtime.IsValid())
		{
			return false;
		}
		for (UNNEModelData* ModelData : LoadedTrackerModelData)
		{
			TSharedPtr<IModelCPU> Model = Runtime->CreateModelCPU(ModelData);
			if (!Model)
			{
				return false;
			}
			Load.Factories.Add([Model]() -> FMHTechModelLoad::FInstance { return Model->CreateModelInstanceCPU(); });
		}
	}
	return Load.Factories.Num() == ModelDataArray.Num();
}

void UMHTechTrackerModels::PublishTrackerModels(FMHTechModelLoad& Load)
{
	check(IsInGameThread());
	LoadedTrackerModels = MoveTemp(Load.Instances);
	LoadedTrackerBackend = Load.Backend;
	SetTrackerModels();
}

bool UMHTechTrackerModels::CreateTrackerModels()
{
	if (!LoadedTrackerModels.IsEmpty() && AreTrackerModelsLoaded())
	{
		return SetTrackerModels();
	}
	FMHTechModelLoad Load;
	Load.Backend = GetNNEBackend();
	if (!PrepareTrackerModels(Load) || !Load.CreateInstances())
	{
		return false;
	}
	PublishTrackerModels(Load);
	return true;
}

void UMHTechTrackerModels::SetNNEBackend(const FString& InNNEBackend)
{
	if (NNEBackend != InNNEBackend)
	{
		CancelLoadTrackers();
		ResetTrackerModels();
		NNEBackend = InNNEBackend;
	}
}

FString UMHTechTrackerModels::GetNNEBackend() const
{
	if (NNEBackend.IsEmpty())
	{
		return CVarMHTechFaceTrackerBackend.GetValueOnAnyThread();
	}
	else
	{
		return NNEBackend;
	}
}

#undef LOCTEXT_NAMESPACE
