// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StatusBarSubsystem.h"
#include "ChaosVDEngine.h"
#include "RemoteSessionsManager.h"
#include "SessionInfo.h"
#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

#include "ChaosVDRecordingControls.generated.h"

struct FChaosVDSessionData;
class FMenuBuilder;

namespace Chaos::VisualDebugger
{
	struct FChaosVDOptionalDataChannel;
}

class FAsyncCompilationNotification;
class FReply;
class SButton;
class SChaosVDMainTab;
struct FSlateBrush;
struct FSlateIcon;

UENUM()
enum class EChaosVDLiveConnectionAttemptResult
{
	Success,
	Failed,
	Canceled
};

typedef Chaos::VisualDebugger::FChaosVDOptionalDataChannel FCVDDataChannel;

class FChaosVDRecordingControls : public TSharedFromThis<FChaosVDRecordingControls>
{
public:

	FChaosVDRecordingControls(const TSharedRef<SChaosVDMainTab>& InMainTabSharedRef);
	~FChaosVDRecordingControls();

	void Initialize();
	void Deinitialize();
	void AddToMenu(FName ExistingMenu);

protected:

	TSharedRef<SWidget> GenerateToggleRecordingStateButton(const FText& StartRecordingTooltip);
	TSharedRef<SWidget> GenerateTargetSessionSelector();
	TSharedRef<SWidget> GenerateTargetSessionDropdown();
	TSharedRef<SWidget> GenerateDataChannelsMenu();
	TSharedRef<SWidget> GenerateDataChannelsButton();
	TSharedRef<SWidget> GenerateLoadingModeSelector();
	TSharedRef<SWidget> GenerateRecordingTimeTextBlock();
	TSharedRef<SWidget> GenerateAdvancedRecordOptionsButton();
	TSharedRef<SWidget> GenerateAdvancedRecordOptionsMenu();
	
	EVisibility GetRecordingTimeTextBlockVisibility() const;

	void ToggleChannelEnabledState(FString ChannelName);
	bool IsChannelEnabled(FString ChannelName);
	bool CanChangeChannelEnabledState(FString ChannelName);

	void SelectTargetSession(FGuid SessionId);

	void GenerateCustomTargetsMenu(FMenuBuilder& MenuBuilder);

	bool IsSessionPartOfCustomTargetSelection(FGuid SessionGuid);
	void ToggleSessionSelectionInCustomTarget(FGuid SessionGuid);
	bool CanSelectInCustomTarget(FGuid SessionGuid) const;

	bool CanSelectMultiSessionTarget(FGuid SessionGuid) const;
	bool CanSelectMultiSessionTarget(const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfoRef) const;

	void ToggleAutoStartPlayback();
	bool IsAutoStartPlaybackEnabled() const;
	void ToggleSaveTracesToDisk();
	bool IsSaveTracesToDiskEnabled();

	FSlateIcon GetIconForSession(FGuid SessionId);

	TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> GetCurrentSessionInfo() const;
	TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> GetSessionInfo(FGuid Id) const;

	FChaosVDSessionData* GetChaosDataForCurrentSession() const;

	void HandleRemoteSessionsUpdated();

	bool HasDataChannelsSupport() const;

	bool CanChangeLoadingMode() const;
	
	const FSlateBrush* GetRecordOrStopButton() const;
	
	void HandleRecordingStop(const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfo);
	void HandleRecordingStart(const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfo);

	void ExecuteAsyncConnectionAttemptTaskWithRetry(FGuid SessionID, int32 RemainingRetries, const TFunction<bool()>& InRecordingStartAttemptCallback, const TFunction<void()>& InRecordingFailedCallback);

	FReply ToggleRecordingState();
	void ToggleMultiSessionSessionRecordingState(const TSharedRef<UE::TraceBasedDebuggers::FMultiSessionInfo>& InSessionInfoRef);
	void ToggleSingleSessionRecordingState(const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfoRef);
	void SetSessionRecordingState(bool bIsRecording, const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfoRef);

	bool IsRecordingToggleButtonEnabled() const;
	EVisibility IsRecordingToggleButtonVisible() const;

	bool IsRecording() const;

	FText GetRecordingTimeText() const;

	TSharedPtr<SNotificationItem> PushConnectionAttemptNotification(const FNotificationInfo& InNotificationInfo);
	void UpdateConnectionAttemptNotification(const TSharedPtr<SNotificationItem>& InNotification, int32 AttemptsRemaining);
	void HandleConnectionAttemptResult(FGuid SessionGUID, EChaosVDLiveConnectionAttemptResult Result, const TSharedPtr<SNotificationItem>& InNotification);

	struct FTraceStoreConnectionSettings
	{
		int32 TraceID = INDEX_NONE;
		FString SessionAddress;
	};

	FTraceStoreConnectionSettings GetTraceStoreConnectionSettings(const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& InSessionInfoRef);

	FText GetCurrentSelectedSessionName() const;

	FGuid CurrentSelectedSessionId = FGuid();

	FName StatusBarID;
	
	FStatusBarMessageHandle RecordingMessageHandle;
	FStatusBarMessageHandle RecordingPathMessageHandle;
	FStatusBarMessageHandle LiveSessionEndedMessageHandle;
	FDelegateHandle RecordingStartedHandle;
	FDelegateHandle RecordingStoppedHandle;

	TWeakPtr<SChaosVDMainTab> MainTabWeakPtr;

	float IntervalBetweenAutoplayConnectionAttemptsSeconds = 1.0f;

	bool bRecordingButtonHovered = false;

	FCurveSequence RecordingAnimation;

	EChaosVDLoadRecordedDataMode CurrentLoadingMode = EChaosVDLoadRecordedDataMode::SingleSource;

	void CancelInFlightConnectionAttempt(const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfo);

	enum class ERecordingStartRequestState
	{
		Invalid,
		InProgress,
		Success,
		Failed,
		Canceled,
	};

	struct FAsyncConnectionAttemptTask : public TSharedFromThis<FAsyncConnectionAttemptTask>
	{
		explicit FAsyncConnectionAttemptTask(FGuid InSessionID, const TFunction<bool()>& InRecordingStartAttemptCallback, const TFunction<void()>& InRecordingFailedCallback, const TWeakPtr<FChaosVDRecordingControls>& RequestOwner)
			: SessionID(InSessionID),
			RecordingStartAttemptCallback(InRecordingStartAttemptCallback),
			RecordingFailedCallback(InRecordingFailedCallback),
			Owner(RequestOwner)
		{
		}

		~FAsyncConnectionAttemptTask();

		enum class EState : uint8
		{
			NotStarted,
			InProgress,
			Success,
			Canceled,
			Failed
		};

		void Cancel();

		void Start(int32 InMaxRetriesAttempts, float InIntervalBetweenAttemptsSeconds);
		void ScheduleRetry();
		void HandleSuccess();
		void HandleFailure();

	private:

		bool CanExecute() const;

		void Execute();

		FGuid SessionID;
		int32 RemainingRetries = 10;

		float IntervalBetweenAttemptsSeconds = 1.0f;
	
		TFunction<bool()> RecordingStartAttemptCallback;
		TSharedPtr<SNotificationItem> ProgressNotification;
		const TFunction<void()> RecordingFailedCallback;
		EState State = EState::NotStarted;
		FTSTicker::FDelegateHandle RetryDelegateHandle;
		TWeakPtr<FChaosVDRecordingControls> Owner;
	};

	TMap<FGuid, TSharedPtr<FAsyncConnectionAttemptTask>> InFlightAsyncConnectionRequests;
	bool bInitialized = false;
};
