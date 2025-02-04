// Copyright Epic Games, Inc. All Rights Reserved.

#include "TakesView.h"

#include "CaptureManagerPanelController.h"
#include "SIngestJobProcessor.h"
#include "ImageUtils.h"
#include "CaptureSourceVirtualAsset.h"
#include "TakeThumbnail.h"
#include "ContentBrowserModule.h"
#include "Async/Monitor.h"
#include "Misc/FileHelper.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"
#include "Ingest/IngestCapability_Events.h"
#include "Ingest/IngestCapability_TakeInformation.h"

#define LOCTEXT_NAMESPACE "CaptureManagerPanelViews"

DEFINE_LOG_CATEGORY_STATIC(LogTakesView, Log, All);

static const FText JobPresetText = LOCTEXT("JobPresetText", "Job Preset");

static const FString OuterPackageName = TEXT("CaptureDevices");

STakesView::STakesView() = default;

void STakesView::Construct(
	const FArguments& InArgs, 
	TSharedRef<UE::CaptureManager::FIngestJobSettingsManager> InIngestJobsSettingsManager,
	TUniquePtr<FGetCurrentSelectionDelegate> InGetCurrentSelectionDelegate
)
{
	GetCurrentSelectionDelegate = MoveTemp(InGetCurrentSelectionDelegate);
	check(GetCurrentSelectionDelegate);

	IngestJobSettingsManager = InIngestJobsSettingsManager.ToSharedPtr();
	OnAddTakesToIngestQueue = InArgs._OnAddTakesToIngestQueue;
	CurrentPresetName = IngestJobSettingsManager->GetSelectedPreset().DisplayName;

	TArray<FText> PresetDisplayNames = IngestJobSettingsManager->GetPresetDisplayNames();
	PresetDisplayNames.Sort(FText::FSortPredicate());

	for (const FText& PresetDisplayName : PresetDisplayNames)
	{
		IngestJobPresetNames.Emplace(MakeShared<FText>(PresetDisplayName));
	}

	AddToQueueButton = SNew(SButton)
		.HAlign(EHorizontalAlignment::HAlign_Center)
		.Text(LOCTEXT("AddToQueueText", "Add to Queue"))
		.OnClicked_Raw(this, &STakesView::OnAddToQueueButtonClicked);

	IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();

	FAssetPickerConfig DevicesPickerConfig = InArgs._DevicesPickerConfig;
	FAssetPickerConfig TakesPickerConfig = InArgs._TakesPickerConfig;

	ChildSlot
		[
			SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				[
					SNew(SSplitter)
						.Orientation(Orient_Horizontal)
						+ SSplitter::Slot()
						.Value(0.25f)
						[
							ContentBrowser.CreateAssetPicker(DevicesPickerConfig)
						]
						+ SSplitter::Slot()
						.Value(0.75f)
						[
							ContentBrowser.CreateAssetPicker(TakesPickerConfig)
						]
				]
				+ SVerticalBox::Slot()
				.VAlign(EVerticalAlignment::VAlign_Bottom)
				.AutoHeight()
				.Padding(2.0f)
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.Padding(2.0f)
						.AutoWidth()
						.VAlign(EVerticalAlignment::VAlign_Center)
						[
							SNew(STextBlock)
								.Text(JobPresetText)
						]
						+ SHorizontalBox::Slot()
						.Padding(2.0f)
						.HAlign(EHorizontalAlignment::HAlign_Fill)
						.VAlign(EVerticalAlignment::VAlign_Center)
						[
							SNew(SComboBox<TSharedRef<FText>>)
								.OptionsSource(&IngestJobPresetNames)
								.OnGenerateWidget_Raw(this, &STakesView::OnGeneratePresetNameWidget)
								.OnSelectionChanged_Raw(this, &STakesView::OnPresetSelectionChanged)
								.Content()
								[
									SNew(STextBlock)
										.MinDesiredWidth(200)
										.Text_Lambda(
											[this]()
											{
												return CurrentPresetName;
											}
										)
								]
						]
						+ SHorizontalBox::Slot()
						.Padding(2.0f)
						.AutoWidth()
						.VAlign(EVerticalAlignment::VAlign_Center)
						[
							AddToQueueButton.ToSharedRef()
						]
				]
		];
}

void STakesView::SetAddToQueueButtonEnabled(const bool bIsEnabled)
{
	check(AddToQueueButton);

	if (AddToQueueButton)
	{
		AddToQueueButton->SetEnabled(bIsEnabled);
	}
}

TArray<TStrongObjectPtr<UTakeVirtualAsset>> STakesView::GetSelectedTakeAssets() const
{
	check(GetCurrentSelectionDelegate);

	if (!GetCurrentSelectionDelegate)
	{
		return {};
	}

	const TArray<FAssetData> SelectedAssetDatas = GetCurrentSelectionDelegate->Execute();

	TArray<TStrongObjectPtr<UTakeVirtualAsset>> TakeAssets;
	TakeAssets.Reserve(SelectedAssetDatas.Num());

	for (const FAssetData& AssetData : SelectedAssetDatas)
	{
		TStrongObjectPtr<UTakeVirtualAsset> TakeAsset(Cast<UTakeVirtualAsset>(AssetData.GetAsset()));

		if (TakeAsset)
		{
			TakeAssets.Emplace(MoveTemp(TakeAsset));
		}
	}

	return TakeAssets;
}

FReply STakesView::OnAddToQueueButtonClicked()
{
	check(IngestJobSettingsManager);

	if (IngestJobSettingsManager)
	{
		TArray<TStrongObjectPtr<UTakeVirtualAsset>> SelectedTakeAssets = GetSelectedTakeAssets();

		// If the user has selected a lot of takes, rather than add them in a random order, we add them in the order of
		// acquisition, just so that it is deterministic
		SelectedTakeAssets.Sort(
			[](const TStrongObjectPtr<const UTakeVirtualAsset>& LeftItem, const TStrongObjectPtr<const UTakeVirtualAsset>& RightItem)
			{
				return LeftItem->Metadata.DateTime.Get(FDateTime()) < RightItem->Metadata.DateTime.Get(FDateTime());
			}
		);

		const UIngestJobSettingsBase& SelectedPreset = IngestJobSettingsManager->GetSelectedPreset();

		OnAddTakesToIngestQueue.ExecuteIfBound(SelectedTakeAssets, SelectedPreset);
	}

	return FReply::Handled();
}

TSharedRef<SWidget> STakesView::OnGeneratePresetNameWidget(TSharedRef<FText> InText)
{
	return SNew(STextBlock).Text(*InText);
}

void STakesView::OnPresetSelectionChanged(TSharedPtr<FText> InText, ESelectInfo::Type InSelectType)
{
	check(IngestJobSettingsManager);

	if (InText)
	{
		if (IngestJobSettingsManager->SelectPresetByDisplayName(*InText))
		{
			CurrentPresetName = *InText;
		}
	}
}

TArray<FAssetData> FTakesView::CreateTakeAssetsDataForCaptureDevice(TOptional<FString> InCaptureDeviceName)
{
	using namespace UE::CaptureManager;

	TMap<FString, TArray<TStrongObjectPtr<UTakeVirtualAsset>>> SelectedDevicesTakesMap;

	TSharedPtr<FCaptureManagerPanelController> Controller = PanelController.Pin();
	if (Controller)
	{
		for (const TPair<FGuid, TArray<TStrongObjectPtr<UTakeVirtualAsset>>>& CSIdTakeTuple : CaptureDeviceTakesMap)
		{
			FGuid CaptureDeviceId = CSIdTakeTuple.Key;
			TObjectPtr<ULiveLinkDevice> Device = Controller->GetCaptureDevice(CaptureDeviceId);

			if (!InCaptureDeviceName.IsSet() || Device.GetName() == InCaptureDeviceName.GetValue())
			{
				TArray<TStrongObjectPtr<UTakeVirtualAsset>> Takes;

				for (const TStrongObjectPtr<UTakeVirtualAsset>& Take : CSIdTakeTuple.Value)
				{
					Takes.Add(Take);
				}
				SelectedDevicesTakesMap.Add(Device.GetName(), MoveTemp(Takes));
			}
		}
	}

	return CreateTakeAssetsData(SelectedDevicesTakesMap);
}

TArray<FAssetData> FTakesView::CreateTakeAssetsData(const TMap<FString, TArray<TStrongObjectPtr<UTakeVirtualAsset>>>& InSelectedCaptureDevicesTakesMap)
{
	TArray<FAssetData> TakeAssetsData;
	for (const TTuple<FString, TArray<TStrongObjectPtr<UTakeVirtualAsset>>>& CaptureDeviceTakesTuple : InSelectedCaptureDevicesTakesMap)
	{
		for (TStrongObjectPtr<UTakeVirtualAsset> TakeItem : CaptureDeviceTakesTuple.Value)
		{
			FAssetData TakeAssetData(TakeItem.Get());
			TakeAssetData.AssetClassPath = FTopLevelAssetPath(*(TakeItem->GetPackage()->GetName()), *TakeItem->GetName());

			TakeAssetsData.Add(TakeAssetData);
		}
	}
	return TakeAssetsData;
}

FTakesView::FTakesView(TWeakPtr<FCaptureManagerPanelController> InController) : 
	PanelController(InController)
{
	CreateTakesView();
}

void FTakesView::AddTakesToIngestQueue(const TArray<TStrongObjectPtr<UTakeVirtualAsset>>& InTakeAssets, const UIngestJobSettingsBase& InJobPreset)
{
	using namespace UE::CaptureManager;

	TSharedPtr<FCaptureManagerPanelController> Controller = PanelController.Pin();

	if (!Controller)
	{
		UE_LOG(LogTakesView, Error, TEXT("Failed to add takes to the ingest queue, controller is not available"));
		return;
	}

	TArray<TSharedRef<FIngestJob>> IngestJobs;
	IngestJobs.Reserve(InTakeAssets.Num());

	for (const TStrongObjectPtr<UTakeVirtualAsset>& TakeAsset : InTakeAssets)
	{
		// We convert the UObject based settings into something that the ingest job can truly own
		FIngestJob::FSettings IngestJobSettings =
		{
			.LocalWorkFolder = InJobPreset.LocalWorkFolder.Path,
			.VideoSettings =
			{
				.Format = StaticEnum<EOutputImageFormat>()->GetDisplayNameTextByValue(static_cast<std::underlying_type_t<EOutputImageFormat>>(InJobPreset.ImageFormat)).ToString(),
				.FileNamePrefix = InJobPreset.ImageFileNamePrefix,
				.ImagePixelFormat = InJobPreset.ImagePixelFormat
			},
			.AudioSettings =
			{
				.Format = StaticEnum<EAudioFormat>()->GetDisplayNameTextByValue(static_cast<std::underlying_type_t<EAudioFormat>>(InJobPreset.AudioFormat)).ToString(),
				.FileNamePrefix = InJobPreset.AudioFileNamePrefix
			}
		};

		IngestJobs.Emplace(MakeShared<FIngestJob>(TakeAsset->CaptureDeviceId, TakeAsset->TakeId, TakeAsset->Metadata, MoveTemp(IngestJobSettings)));
	}

	const int32 ExpectedNumAdded = IngestJobs.Num();

	TSharedRef<SIngestJobProcessor> IngestJobProcessor = Controller->GetIngestJobProcessorWidget();
	const int32 NumAdded = IngestJobProcessor->AddJobs(MoveTemp(IngestJobs));

	if (NumAdded != ExpectedNumAdded)
	{
		UE_LOG(LogTakesView, Error, TEXT("Some ingest jobs were not added to the queue (%d out of %d added)"), NumAdded, ExpectedNumAdded);
	}
}

void FTakesView::CreateTakesView()
{
	TSharedPtr<FCaptureManagerPanelController> Controller = PanelController.Pin();

	if (!Controller)
	{
		return;
	}

	TSharedRef<UE::CaptureManager::FIngestJobSettingsManager> IngestJobSettingsManager = Controller->GetIngestJobSettingsManager();

	FAssetPickerConfig DevicesPickerConfig;
	{
		DevicesPickerConfig.SelectionMode = ESelectionMode::Single;
		DevicesPickerConfig.InitialAssetViewType = EAssetViewType::Column;
		DevicesPickerConfig.bFocusSearchBoxWhenOpened = true;
		DevicesPickerConfig.bAllowNullSelection = false;
		DevicesPickerConfig.bShowBottomToolbar = true;
		DevicesPickerConfig.bAutohideSearchBar = false;
		DevicesPickerConfig.bAllowDragging = false;
		DevicesPickerConfig.bCanShowClasses = false;
		DevicesPickerConfig.bShowPathInColumnView = false;
		DevicesPickerConfig.bSortByPathInColumnView = false;
		DevicesPickerConfig.bShowTypeInColumnView = false;
		DevicesPickerConfig.bForceShowEngineContent = true;
		DevicesPickerConfig.bForceShowPluginContent = true;
		DevicesPickerConfig.SyncToAssetsDelegates.Add(&SyncToDevicesDelegate);
		DevicesPickerConfig.RefreshAssetViewDelegates.Add(&RefreshDevicesViewDelegate);
		DevicesPickerConfig.Filter.ClassPaths.Add(UCaptureSourceVirtualAsset::StaticClass()->GetClassPathName());
		DevicesPickerConfig.Filter.bRecursiveClasses = true;
		DevicesPickerConfig.Filter.bRecursivePaths = true;

		DevicesPickerConfig.OnGetCustomSourceAssets =
			FOnGetCustomSourceAssets::CreateLambda([this](const FARFilter& SourceFilter, TArray<FAssetData>& OutAssets)
				{
					for (const TStrongObjectPtr<UCaptureSourceVirtualAsset>& CaptureDevice : CaptureDevices)
					{
						FAssetData AssetData(CaptureDevice.Get());
						OutAssets.Add(MoveTemp(AssetData));
					}
				});

		DevicesPickerConfig.OnAssetSelected = FOnAssetSelected::CreateLambda([this](const FAssetData& InSelectedItemData)
			{
				if (!InSelectedItemData.GetAsset())
				{
					SelectedItem = nullptr;
					RefreshTakesViewDelegate.ExecuteIfBound(true);
					return;
				}

				TStrongObjectPtr<UCaptureSourceVirtualAsset>* CaptureDevice = 
					CaptureDevices.FindByPredicate([InSelectedItemData](const TStrongObjectPtr<UCaptureSourceVirtualAsset>& InCaptureDevice)
				{
					return InCaptureDevice->Id == StaticCast<UCaptureSourceVirtualAsset*>(InSelectedItemData.GetAsset())->Id;
				});

				if (CaptureDevice)
				{
					SelectedItem = CaptureDevice->Get();
					RefreshTakesViewDelegate.ExecuteIfBound(true);
				}
			});
	}

	TUniquePtr<FGetCurrentSelectionDelegate> GetCurrentSelectionDelegate = MakeUnique<FGetCurrentSelectionDelegate>();

	FAssetPickerConfig TakesPickerConfig;
	{
		TakesPickerConfig.SelectionMode = ESelectionMode::Multi;
		TakesPickerConfig.InitialAssetViewType = EAssetViewType::Tile;
		TakesPickerConfig.bFocusSearchBoxWhenOpened = true;
		TakesPickerConfig.bAllowNullSelection = false;
		TakesPickerConfig.bShowBottomToolbar = true;
		TakesPickerConfig.bAutohideSearchBar = false;
		TakesPickerConfig.bAllowDragging = false;
		TakesPickerConfig.bCanShowClasses = false;
		TakesPickerConfig.bShowPathInColumnView = false;
		TakesPickerConfig.bSortByPathInColumnView = false;
		TakesPickerConfig.bShowTypeInColumnView = false;
		TakesPickerConfig.bForceShowEngineContent = true;
		TakesPickerConfig.bForceShowPluginContent = true;
		TakesPickerConfig.RefreshAssetViewDelegates.Add(&RefreshTakesViewDelegate);
		TakesPickerConfig.Filter.ClassPaths.Add(UTakeVirtualAsset::StaticClass()->GetClassPathName());
		TakesPickerConfig.Filter.bRecursiveClasses = true;
		TakesPickerConfig.Filter.bRecursivePaths = true;
		TakesPickerConfig.GetCurrentSelectionDelegates.Add(GetCurrentSelectionDelegate.Get());

		TakesPickerConfig.OnGetCustomSourceAssets =
			FOnGetCustomSourceAssets::CreateLambda([this](const FARFilter& SourceFilter, TArray<FAssetData>& OutAssets)
				{
					TOptional<FString> CaptureDeviceName;
					if (SelectedItem.IsValid())
					{
						CaptureDeviceName = SelectedItem->GetName();
					}

					OutAssets = CreateTakeAssetsDataForCaptureDevice(CaptureDeviceName);
				});
	}

	SAssignNew(TakesTileView, STakesView, MoveTemp(IngestJobSettingsManager), MoveTemp(GetCurrentSelectionDelegate))
		.OnAddTakesToIngestQueue_Raw(this, &FTakesView::AddTakesToIngestQueue)
		.DevicesPickerConfig(DevicesPickerConfig)
		.TakesPickerConfig(TakesPickerConfig);
}

void FTakesView::CaptureDeviceStarted(FGuid InCaptureDeviceId)
{
	AsyncTask(ENamedThreads::GameThread, [this, Controller = PanelController.Pin(), InCaptureDeviceId]()
	{
		if (!Controller)
		{
			return;
		}

		using namespace UE::CaptureManager;

		TObjectPtr<ULiveLinkDevice> Device = Controller->GetCaptureDevice(InCaptureDeviceId);

		if (!Device)
		{
			return;
		}

		if (!Device->Implements<ULiveLinkDeviceCapability_Ingest>())
		{
			return;
		}

		FString PackageName = GetTransientPackage()->GetPathName() / OuterPackageName;
		UPackage* Package = CreatePackage(*PackageName);

		FString CaptureDeviceName = Device->GetName();
		FName Name(CaptureDeviceName);

		if (UCaptureSourceVirtualAsset* FoundObject = FindObject<UCaptureSourceVirtualAsset>(Package, *CaptureDeviceName, true))
		{
			Name = MakeUniqueObjectName(Package, UCaptureSourceVirtualAsset::StaticClass(), FName(CaptureDeviceName));
		}
		
		TStrongObjectPtr<UCaptureSourceVirtualAsset> CaptureDeviceObjectPtr(NewObject<UCaptureSourceVirtualAsset>(Package, Name));
		CaptureDeviceObjectPtr->Id = InCaptureDeviceId;

		CaptureDevices.AddUnique(MoveTemp(CaptureDeviceObjectPtr));

		FIngestUpdateTakeListCallback Callback = FIngestUpdateTakeListCallback::Type::CreateLambda(
			[this, InCaptureDeviceId](const TArray<FTakeId>& InTakeIds)
			{
				CaptureDeviceTakesMap.Remove(InCaptureDeviceId);

				TArray<TStrongObjectPtr<UTakeVirtualAsset>> TakeObjects = MakeTakeObjects(InCaptureDeviceId, InTakeIds);

				CaptureDeviceTakesMap.Add(InCaptureDeviceId, MoveTemp(TakeObjects));

				RefreshDevicesViewDelegate.ExecuteIfBound(true);
				RefreshTakesViewDelegate.ExecuteIfBound(true);
			}
		);

		TScriptInterface<ILiveLinkDeviceCapability_Ingest> CapabilityInterface(Device);

		CapabilityInterface->SubscribeToEvent(FString(FIngestCapability_TakeAddedEvent::Name),
											  FCaptureEventHandler([this, InCaptureDeviceId](TSharedPtr<const FCaptureEvent> InTakeAddedEvent)
		{
			check(IsInGameThread());

			TSharedPtr<const FIngestCapability_TakeAddedEvent> Event = 
				StaticCastSharedPtr<const FIngestCapability_TakeAddedEvent>(InTakeAddedEvent);

			TArray<FTakeId> TakeIds = { Event->TakeId };
			TArray<TStrongObjectPtr<UTakeVirtualAsset>> NewTakeObject = MakeTakeObjects(InCaptureDeviceId, { TakeIds });

			if (TArray<TStrongObjectPtr<UTakeVirtualAsset>>* TakeObjects = CaptureDeviceTakesMap.Find(InCaptureDeviceId))
			{
				TakeObjects->Append(NewTakeObject.GetData(), NewTakeObject.Num());

				RefreshTakesViewDelegate.ExecuteIfBound(true);
			}
		}));

		CapabilityInterface->SubscribeToEvent(FString(FIngestCapability_TakeUpdatedEvent::Name),
											  FCaptureEventHandler([this, InCaptureDeviceId](TSharedPtr<const FCaptureEvent> InTakeUpdatedEvent)
		{
			check(IsInGameThread());

			TSharedPtr<const FIngestCapability_TakeUpdatedEvent> Event = 
				StaticCastSharedPtr<const FIngestCapability_TakeUpdatedEvent>(InTakeUpdatedEvent);

			TArray<FTakeId> TakeIds = { Event->TakeId };
			TArray<TStrongObjectPtr<UTakeVirtualAsset>> NewTakeObject = MakeTakeObjects(InCaptureDeviceId, { TakeIds });
			check(NewTakeObject.Num() == 1);

			if (TArray<TStrongObjectPtr<UTakeVirtualAsset>>* TakeObjects = CaptureDeviceTakesMap.Find(InCaptureDeviceId))
			{
				for (TStrongObjectPtr<UTakeVirtualAsset>& TakeVirtualAsset : *TakeObjects)
				{
					if (TakeVirtualAsset->TakeId == Event->TakeId)
					{
						TakeVirtualAsset = NewTakeObject[0];
						break;
					}
				}

				RefreshTakesViewDelegate.ExecuteIfBound(true);
			}
		}));

		CapabilityInterface->SubscribeToEvent(FString(FIngestCapability_TakeRemovedEvent::Name),
											  FCaptureEventHandler([this, InCaptureDeviceId](TSharedPtr<const FCaptureEvent> InTakeRemovedEvent)
		{
			check(IsInGameThread());

			TSharedPtr<const FIngestCapability_TakeRemovedEvent> Event = 
				StaticCastSharedPtr<const FIngestCapability_TakeRemovedEvent>(InTakeRemovedEvent);

			if (TArray<TStrongObjectPtr<UTakeVirtualAsset>>* TakeObjects = CaptureDeviceTakesMap.Find(InCaptureDeviceId))
			{
				int32 NumRemoved = TakeObjects->RemoveAll([this, TakeId = Event->TakeId](const TStrongObjectPtr<UTakeVirtualAsset>& InObject)
				{
					return InObject->TakeId == TakeId;
				});

				if (NumRemoved > 0)
				{
					RefreshTakesViewDelegate.ExecuteIfBound(true);
				}
			}
		}));
		
		ILiveLinkDeviceCapability_Ingest::Execute_CreateUpdateTakeListCallback(Device)->Callback = MoveTemp(Callback);
		ILiveLinkDeviceCapability_Ingest::Execute_UpdateTakeListAsync(Device);
	});
}

void FTakesView::CaptureDeviceStopped(FGuid InCaptureDeviceId)
{
	AsyncTask(ENamedThreads::GameThread, [this, Controller = PanelController.Pin(), InCaptureDeviceId]()
	{
		if (!Controller)
		{
			return;
		}

		using namespace UE::CaptureManager;

		TObjectPtr<ULiveLinkDevice> Device = Controller->GetCaptureDevice(InCaptureDeviceId);

		if (!Device)
		{
			return;
		}

		CaptureDeviceTakesMap.Remove(InCaptureDeviceId);
		CaptureDevices.RemoveAll([InCaptureDeviceId](const TStrongObjectPtr<UCaptureSourceVirtualAsset>& InCaptureDevice)
		{
			return InCaptureDevice->Id == InCaptureDeviceId;
		});

		RefreshDevicesViewDelegate.ExecuteIfBound(true);
		RefreshTakesViewDelegate.ExecuteIfBound(true);
	});
}

void FTakesView::CaptureDeviceToBeRemoved(FGuid InCaptureDeviceId)
{
	AsyncTask(ENamedThreads::GameThread, [this, InCaptureDeviceId]()
	{
		CaptureDeviceTakesMap.Remove(InCaptureDeviceId);
		CaptureDevices.RemoveAll([InCaptureDeviceId](const TStrongObjectPtr<UCaptureSourceVirtualAsset>& InCaptureDevice)
		{
			return InCaptureDevice->Id == InCaptureDeviceId;
		});

		RefreshDevicesViewDelegate.ExecuteIfBound(true);
		RefreshTakesViewDelegate.ExecuteIfBound(true);
	});
}

TArray<TStrongObjectPtr<UTakeVirtualAsset>> FTakesView::MakeTakeObjects(FGuid InCaptureDeviceId, TOptional<TArray<UE::CaptureManager::FTakeId>> InTakeIds) {
	TArray<TStrongObjectPtr<UTakeVirtualAsset>> TakeObjects;

	TSharedPtr<FCaptureManagerPanelController> Controller = PanelController.Pin();
	if (!Controller)
	{
		return TakeObjects;
	}

	using namespace UE::CaptureManager;

	TObjectPtr<ULiveLinkDevice> Device = Controller->GetCaptureDevice(InCaptureDeviceId);

	if (!Device)
	{
		return TakeObjects;
	}

	if (!Device->Implements<ULiveLinkDeviceCapability_Ingest>())
	{
		return TakeObjects;
	}

	const FString& CaptureDeviceName = Device.GetName();

	TScriptInterface<ILiveLinkDeviceCapability_Ingest> IngestInterface(Device);

	TArray<FTakeId> TakeIds;
	if (InTakeIds.IsSet())
	{
		TakeIds = InTakeIds.GetValue();
	}
	else
	{
		TakeIds = IngestInterface->GetTakeIdentifiers();
	}

	FString PackageName = GetTransientPackage()->GetPathName() / OuterPackageName / CaptureDeviceName;
	UPackage* Package = CreatePackage(*PackageName);

	for (const FTakeId& TakeId : TakeIds)
	{
		TOptional<FTakeMetadata> TakeInfoOpt = IngestInterface->GetTakeMetadata(TakeId);
		if (!TakeInfoOpt.IsSet())
		{
			continue;
		}

		FTakeMetadata TakeInfo = TakeInfoOpt.GetValue();

		FName DesiredName(TakeInfo.Slate, TakeInfo.TakeNumber);
		FName Name = MakeUniqueObjectName(Package, UTakeVirtualAsset::StaticClass(), FName(DesiredName));

		TStrongObjectPtr<UTakeVirtualAsset> TakeObject(NewObject<UTakeVirtualAsset>(Package, Name));
		TakeObject->CaptureDeviceId = InCaptureDeviceId;
		TakeObject->TakeId = TakeId;
		TakeObject->Metadata = MoveTemp(TakeInfo);

		TOptional<FTakeThumbnail> TakeThumbnail = CreateThumbnail(TakeObject->Metadata.Thumbnail);

		if (TakeThumbnail.IsSet())
		{
			TakeObject->Thumbnail = MoveTemp(TakeThumbnail.GetValue());
		}

		TakeObjects.Add(MoveTemp(TakeObject));
	}

	return TakeObjects;
}

TOptional<FTakeThumbnail> FTakesView::CreateThumbnail(const FTakeThumbnailData& InThumbnailData)
{
	TOptional<TArray<uint8>> ThumbnailRawDataOpt = InThumbnailData.GetThumbnailData();

	if (!ThumbnailRawDataOpt.IsSet())
	{
		return {};
	}

	TArray<uint8> ThumbnailRawData = MoveTemp(ThumbnailRawDataOpt.GetValue());

	FImage Image;
	FImageUtils::DecompressImage(ThumbnailRawData.GetData(), ThumbnailRawData.Num(), Image);
	Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);

	UTexture2D* PreviewImageTexture = FImageUtils::CreateTexture2DFromImage(Image);
	if (!PreviewImageTexture)
	{
		return {};
	}

	return FTakeThumbnail(PreviewImageTexture);
}


#undef LOCTEXT_NAMESPACE
