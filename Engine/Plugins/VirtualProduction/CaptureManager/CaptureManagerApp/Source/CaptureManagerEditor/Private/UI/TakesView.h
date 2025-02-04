// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"

#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "Input/Reply.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STileView.h"
#include "TakeVirtualAsset.h"
#include "CaptureSourceVirtualAsset.h"
#include "ContentBrowserDelegates.h"
#include "IContentBrowserSingleton.h"

#include "IngestManagement/IngestJobSettingsManager.h"

class FCaptureManagerPanelController;
class FCaptureSourcesView;
class SEditableTextBox;
class SSearchBox;
class SSlateBoxBrush;

namespace UE::CaptureManager
{
class SIngestJobProcessor;
}

class STakesView : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_TwoParams(FOnAddTakesToIngestQueue, const TArray<TStrongObjectPtr<UTakeVirtualAsset>>&, const UIngestJobSettingsBase&);

	SLATE_BEGIN_ARGS(STakesView) {}
		SLATE_ARGUMENT(FAssetPickerConfig, DevicesPickerConfig)
		SLATE_ARGUMENT(FAssetPickerConfig, TakesPickerConfig)
		SLATE_EVENT(FOnAddTakesToIngestQueue, OnAddTakesToIngestQueue)
	SLATE_END_ARGS()

	STakesView();
	~STakesView() = default;

	void Construct(
		const FArguments& InArgs, 
		TSharedRef<UE::CaptureManager::FIngestJobSettingsManager> IngestJobsSettingsManager,
		TUniquePtr<FGetCurrentSelectionDelegate> GetCurrentSelectionDelegate
	);
	void SetAddToQueueButtonEnabled(bool bIsEnabled);

private:
	FReply OnAddToQueueButtonClicked();
	TSharedRef<SWidget> OnGeneratePresetNameWidget(TSharedRef<FText> InText);
	void OnPresetSelectionChanged(TSharedPtr<FText> InText, ESelectInfo::Type InSelectType);
	TArray<TStrongObjectPtr<UTakeVirtualAsset>> GetSelectedTakeAssets() const;

	TUniquePtr<FGetCurrentSelectionDelegate> GetCurrentSelectionDelegate;
	TSharedPtr<SButton> AddToQueueButton;
	FOnAddTakesToIngestQueue OnAddTakesToIngestQueue;

	TArray<TSharedRef<FText>> IngestJobPresetNames;
	TSharedPtr<UE::CaptureManager::FIngestJobSettingsManager> IngestJobSettingsManager;
	FText CurrentPresetName;
};

class FTakesView
{
public:
	FTakesView(TWeakPtr<FCaptureManagerPanelController> InController);

	void CaptureDeviceStarted(FGuid InCaptureDeviceId);
	void CaptureDeviceStopped(FGuid InCaptureDeviceId);
	void CaptureDeviceToBeRemoved(FGuid InCaptureDeviceId);

	TSharedPtr<STakesView> TakesTileView;
private:
	void CreateTakesView();
	TWeakPtr<FCaptureManagerPanelController> PanelController;

	TMap<FGuid, TArray<TStrongObjectPtr<UTakeVirtualAsset>>> CaptureDeviceTakesMap;
	TArray<TStrongObjectPtr<UCaptureSourceVirtualAsset>> CaptureDevices;
	TWeakObjectPtr<UCaptureSourceVirtualAsset> SelectedItem;

	FRefreshAssetViewDelegate RefreshTakesViewDelegate;
	FRefreshAssetViewDelegate RefreshDevicesViewDelegate;
	FSyncToAssetsDelegate SyncToDevicesDelegate;

	TArray<FAssetData> CreateTakeAssetsDataForCaptureDevice(TOptional<FString> InCaptureDeviceName = TOptional<FString>());
	TArray<FAssetData> CreateTakeAssetsData(const TMap<FString, TArray<TStrongObjectPtr<UTakeVirtualAsset>>>& InSelectedCaptureDevicesTakesMap);
	void AddTakesToIngestQueue(const TArray<TStrongObjectPtr<UTakeVirtualAsset>>& InTakeAssets, const UIngestJobSettingsBase& InJobPreset);

	TArray<TStrongObjectPtr<UTakeVirtualAsset>> MakeTakeObjects(FGuid InCaptureDeviceId,
																TOptional<TArray<UE::CaptureManager::FTakeId>> InTakeIds = TOptional<TArray<UE::CaptureManager::FTakeId>>());
	TOptional<FTakeThumbnail> CreateThumbnail(const FTakeThumbnailData& InThumbnailData);
};
