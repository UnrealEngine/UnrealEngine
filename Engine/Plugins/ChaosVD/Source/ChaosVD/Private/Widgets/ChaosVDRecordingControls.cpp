// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/ChaosVDRecordingControls.h"

#include "AsyncCompilationHelpers.h"
#include "Chaos/ChaosVDEngineEditorBridge.h"
#include "Chaos/ChaosVDRemoteSessionsManager.h"
#include "ChaosVDEngine.h"
#include "ChaosVDModule.h"
#include "ChaosVDScene.h"
#include "ChaosVDSettingsManager.h"
#include "ChaosVDStyle.h"
#include "ChaosVisualDebugger/ChaosVisualDebuggerTrace.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Input/Reply.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "RemoteSessionsManager.h"
#include "SChaosVDNameListPicker.h"
#include "SEnumCombo.h"
#include "Settings/ChaosVDGeneralSettings.h"
#include "SessionInfo.h"
#include "SocketSubsystem.h"
#include "StatusBarSubsystem.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "TraceDataRelayTransport.h"
#include "TraceSessionsManager.h"
#include "Trace/StoreClient.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SChaosVDMainTab.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosVDRecordingControls)

#define LOCTEXT_NAMESPACE "ChaosVisualDebugger"

class UChaosVDGeneralSettings;

FChaosVDRecordingControls::FChaosVDRecordingControls(const TSharedRef<SChaosVDMainTab>& InMainTabSharedRef)
{
	MainTabWeakPtr = InMainTabSharedRef;
	StatusBarID = InMainTabSharedRef->GetStatusBarName();
	
	RecordingAnimation = FCurveSequence();
	RecordingAnimation.AddCurve(0.f, 1.5f, ECurveEaseFunction::Linear);

	CurrentSelectedSessionId = UE::TraceBasedDebuggers::FRemoteSessionsManager::LocalEditorSessionID;
}

FChaosVDRecordingControls::~FChaosVDRecordingControls()
{
	Deinitialize();
}

void FChaosVDRecordingControls::Initialize()
{
	if (bInitialized)
	{
		return;
	}

	if (const TSharedPtr<UE::TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
	{
		RemoteSessionManager->OnSessionRecordingStarted().AddSP(this, &FChaosVDRecordingControls::HandleRecordingStart);
		RemoteSessionManager->OnSessionRecordingStopped().AddSP(this, &FChaosVDRecordingControls::HandleRecordingStop);
		RemoteSessionManager->OnSessionExpired().AddSP(this, &FChaosVDRecordingControls::CancelInFlightConnectionAttempt);
		RemoteSessionManager->OnSessionsUpdated().AddSP(this, &FChaosVDRecordingControls::HandleRemoteSessionsUpdated);
	}

	bInitialized = true;
}

void FChaosVDRecordingControls::Deinitialize()
{
	if (!bInitialized)
	{
		return;
	}

	if (const TSharedPtr<UE::TraceBasedDebuggers::FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
	{
		RemoteSessionManager->OnSessionRecordingStarted().RemoveAll(this);
		RemoteSessionManager->OnSessionRecordingStopped().RemoveAll(this);
		RemoteSessionManager->OnSessionExpired().RemoveAll(this);
		RemoteSessionManager->OnSessionsUpdated().RemoveAll(this);
	}

	bInitialized = false;
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateToggleRecordingStateButton(const FText& StartRecordingTooltip)
{
	return SNew(SButton)
			.OnClicked(FOnClicked::CreateRaw(this, &FChaosVDRecordingControls::ToggleRecordingState))
			.ForegroundColor(FSlateColor::UseForeground())
			.IsFocusable(false)
			.IsEnabled_Raw(this, &FChaosVDRecordingControls::IsRecordingToggleButtonEnabled)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			.OnHovered_Lambda([this](){ bRecordingButtonHovered = true;})
			.OnUnhovered_Lambda([this](){ bRecordingButtonHovered = false;})
			.ToolTipText_Lambda([this, StartRecordingTooltip]()
			{
				return IsRecording() ? LOCTEXT("StopRecordButtonDesc", "Stop the current recording ") : StartRecordingTooltip;
			})
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.Padding(FMargin(0, 0, 0, 0))
				.VAlign(VAlign_Center)
				.AutoWidth()
				[
					SNew(SImage)
					.Image_Raw(this, &FChaosVDRecordingControls::GetRecordOrStopButton)
					.ColorAndOpacity_Lambda([this]()
					{
						if (IsRecording())
						{
							TSharedPtr<SChaosVDMainTab> MainTabPtr = MainTabWeakPtr.Pin();
							if (MainTabPtr && !RecordingAnimation.IsPlaying())
							{
								RecordingAnimation.Play(MainTabPtr->AsShared(), true);
							}

							const FLinearColor Color = bRecordingButtonHovered ? FLinearColor::Red : FLinearColor::White;
							return FSlateColor(bRecordingButtonHovered ? Color : Color.CopyWithNewOpacity(0.2f + 0.8f * RecordingAnimation.GetLerp()));
						}

						RecordingAnimation.Pause();
						return FSlateColor::UseSubduedForeground();
					})
				]
				+SHorizontalBox::Slot()
				.Padding(FMargin(4, 0, 0, 0))
				.VAlign(VAlign_Center)
				.AutoWidth()
				[
					SNew(STextBlock)
					.Visibility_Lambda([this](){return IsRecording() ? EVisibility::Collapsed : EVisibility::Visible;})
					.TextStyle(FAppStyle::Get(), "SmallButtonText")
					.Text(LOCTEXT("StartRecordingButtonLabel", "Start Recording"))
				]
			];
}

FText FChaosVDRecordingControls::GetCurrentSelectedSessionName() const
{
	if (const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> CurrentSessionPtr = GetCurrentSessionInfo())
	{
		return FText::AsCultureInvariant(CurrentSessionPtr->SessionName);
	}

	static FText InvalidSessionName = LOCTEXT("InvalidSessionLabel", "Select a Session");

	return InvalidSessionName;
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateTargetSessionSelector()
{
	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SComboButton)
			.MenuPlacement(MenuPlacement_AboveAnchor).ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton"))
			.OnGetMenuContent(this, &FChaosVDRecordingControls::GenerateTargetSessionDropdown)
			.HasDownArrow(true)
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text_Raw(this, &FChaosVDRecordingControls::GetCurrentSelectedSessionName)
				.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"))
		]];
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateTargetSessionDropdown()
{
	using namespace UE::TraceBasedDebuggers;

	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.BeginSection("CVDRecordingWidgetTargets", LOCTEXT("CVDRecordingTargetsMenu", "Available Targets"));
	{
		if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
		{
			RemoteSessionManager->EnumerateActiveSessions([this, &MenuBuilder](const TSharedRef<FSessionInfo>& InSessionInfoRef)
			{
				if (EnumHasAnyFlags(InSessionInfoRef->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper))
				{
					return true;
				}

				const FText SessionNameAsText = FText::AsCultureInvariant(InSessionInfoRef->SessionName);
				MenuBuilder.AddMenuEntry(
				SessionNameAsText,
				FText::Format(LOCTEXT("SingleTargetItemTooltip", "Select {0} session as current target"), SessionNameAsText),
				GetIconForSession(InSessionInfoRef->InstanceId),
				FUIAction(FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::SelectTargetSession, InSessionInfoRef->InstanceId), EUIActionRepeatMode::RepeatDisabled));
				return true;
			});
		}
	}

	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("CVDRecordingWidgetTargetsMulti", LOCTEXT("CVDRecordingMultiTargetsMenu", "Multi Target"));

	const FText AllRemoteTargetsLabel = LOCTEXT("AllRemoteOption", "All Remote");
	MenuBuilder.AddMenuEntry(
			AllRemoteTargetsLabel,
			LOCTEXT("MultiRemoteTargetTooltip", "Select this to act on all remote targets"),
			GetIconForSession(FRemoteSessionsManager::AllRemoteSessionsWrapperGUID),
			FUIAction(FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::SelectTargetSession, FRemoteSessionsManager::AllRemoteSessionsWrapperGUID),
			FCanExecuteAction::CreateSP(this, &FChaosVDRecordingControls::CanSelectMultiSessionTarget, FRemoteSessionsManager::AllRemoteSessionsWrapperGUID),
			EUIActionRepeatMode::RepeatDisabled));

	const FText AllRemoteServersTargetsLabel = LOCTEXT("AllRemoteServersOption", "All Remote Servers");
	MenuBuilder.AddMenuEntry(
			AllRemoteServersTargetsLabel,
			LOCTEXT("MultiRemoteServerTargetTooltip", "Select this to act on all remote server targets"),
			GetIconForSession(FRemoteSessionsManager::AllRemoteServersWrapperGUID),
			FUIAction(FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::SelectTargetSession, FRemoteSessionsManager::AllRemoteServersWrapperGUID),
			FCanExecuteAction::CreateSP(this, &FChaosVDRecordingControls::CanSelectMultiSessionTarget, FRemoteSessionsManager::AllRemoteServersWrapperGUID),
			EUIActionRepeatMode::RepeatDisabled));

	const FText AllRemoteClientsTargetsLabel = LOCTEXT("AllRemoteClientsOption", "All Remote Clients");
	MenuBuilder.AddMenuEntry(
			AllRemoteClientsTargetsLabel,
			LOCTEXT("MultiRemoteClientTargetTooltip", "Select this to act on all remote client targets"),
			GetIconForSession(FRemoteSessionsManager::AllRemoteClientsWrapperGUID),
			FUIAction(FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::SelectTargetSession, FRemoteSessionsManager::AllRemoteClientsWrapperGUID),
			FCanExecuteAction::CreateSP(this, &FChaosVDRecordingControls::CanSelectMultiSessionTarget, FRemoteSessionsManager::AllRemoteClientsWrapperGUID),
			EUIActionRepeatMode::RepeatDisabled));

	const FText AllTargets = LOCTEXT("AllTargetsOption", "All");
	MenuBuilder.AddMenuEntry(
		AllTargets,
		LOCTEXT("MultiAllTargetTooltip", "Select this to act on all targets, both Local and Remote"),
		GetIconForSession(FRemoteSessionsManager::AllSessionsWrapperGUID),
		FUIAction(FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::SelectTargetSession, FRemoteSessionsManager::AllSessionsWrapperGUID), EUIActionRepeatMode::RepeatDisabled));

	MenuBuilder.AddMenuSeparator();

	const FText CustomTargets = LOCTEXT("CustomTargetsOption", "Custom Selection");
	MenuBuilder.AddSubMenu(CustomTargets,
		LOCTEXT("MultiCustomTargetTooltip", "Select this to act on the specific targets you selected"),
		FNewMenuDelegate::CreateSP(this, &FChaosVDRecordingControls::GenerateCustomTargetsMenu)
		);

	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateRecordingTimeTextBlock()
{
	return SNew(SBox)
			.VAlign(VAlign_Center)
			.Visibility_Raw(this, &FChaosVDRecordingControls::GetRecordingTimeTextBlockVisibility)
			.Padding(12.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), "SmallButtonText")
				.Text_Raw(this, &FChaosVDRecordingControls::GetRecordingTimeText)
				.ColorAndOpacity(FColor::White)
			];
}


TSharedRef<SWidget> FChaosVDRecordingControls::GenerateAdvancedRecordOptionsButton()
{
	return SNew(SComboButton)
		.ContentPadding(FMargin(6.0f, 0.0f))
		.IsEnabled_Raw(this, &FChaosVDRecordingControls::IsRecordingToggleButtonEnabled) // This button needs to follow the enabled condition of the recording button
		.MenuPlacement(MenuPlacement_AboveAnchor).ComboButtonStyle(&FAppStyle::Get()
		.GetWidgetStyle<FComboButtonStyle>("ComboButton"))
		.OnGetMenuContent(this, &FChaosVDRecordingControls::GenerateAdvancedRecordOptionsMenu)
		.HasDownArrow(true);
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateAdvancedRecordOptionsMenu()
{
	using namespace Chaos::VisualDebugger;

	FMenuBuilder MenuBuilder(true, nullptr);

	constexpr bool bSearchable = true;
	constexpr bool bNoIndent = true;

	MenuBuilder.BeginSection("CVDRecordingWidget", LOCTEXT("CVDAdvancedRecordingMenu", "Advanced"));

	{
		FUIAction AutoStartPlaybackUIAction;
		AutoStartPlaybackUIAction.ExecuteAction = FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::ToggleAutoStartPlayback);
		AutoStartPlaybackUIAction.GetActionCheckState = FGetActionCheckState::CreateStatic(&FUIAction::IsActionCheckedPassthrough, FIsActionChecked::CreateSP(this, &FChaosVDRecordingControls::IsAutoStartPlaybackEnabled));
	
		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoStartPlaybackLabel", "Auto Start Playback"),
			LOCTEXT("AutoStartPlaybackToolTip", "If set to true, playback will start automatically as soon the recording is started and the connection is successfully established"),
			FSlateIcon(),
			AutoStartPlaybackUIAction, NAME_None, EUserInterfaceActionType::ToggleButton);
	}

	{
		FUIAction SaveToDiskUIAction;
		SaveToDiskUIAction.ExecuteAction = FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::ToggleSaveTracesToDisk);
		SaveToDiskUIAction.GetActionCheckState = FGetActionCheckState::CreateStatic(&FUIAction::IsActionCheckedPassthrough, FIsActionChecked::CreateSP(this, &FChaosVDRecordingControls::IsSaveTracesToDiskEnabled));

		MenuBuilder.AddMenuEntry(
		LOCTEXT("AutoSaveToDiskLabel", "Save Recorded Data to Disk"),
		LOCTEXT("AutoSaveToDiskToolTip", "If set to true, any recorded data for the session will be saved automatically as soon it is recorded."),
		FSlateIcon(),
		SaveToDiskUIAction, NAME_None, EUserInterfaceActionType::ToggleButton);
	}

	MenuBuilder.AddSeparator();
	
	MenuBuilder.AddWidget(
			GenerateLoadingModeSelector(),
			LOCTEXT("LoadingModeLabel", "Loading Mode"),
			bSearchable,
			bNoIndent,
			LOCTEXT("LoadingModeLabelTooltip", "Alters if the newly recorded data should unload previous loaded data (Single Source), or just add to it (Multi Source)"));

	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

EVisibility FChaosVDRecordingControls::GetRecordingTimeTextBlockVisibility() const
{
	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FSessionInfo> SessionInfo = GetCurrentSessionInfo();
	const bool bIsVisible = SessionInfo && !EnumHasAnyFlags(SessionInfo->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper) && IsRecording();

	return bIsVisible ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateDataChannelsButton()
{
	return SNew(SComboButton)
			.ContentPadding(FMargin(6.0f, 0.0f))
			.IsEnabled_Raw(this, &FChaosVDRecordingControls::HasDataChannelsSupport)
			.MenuPlacement(MenuPlacement_AboveAnchor).ComboButtonStyle(&FAppStyle::Get()
			.GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.OnGetMenuContent(this, &FChaosVDRecordingControls::GenerateDataChannelsMenu)
			.HasDownArrow(true)
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("DataChannelsButton", "Data Channels"))
					.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("DialogButtonText"))
				]
			];
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateLoadingModeSelector()
{
	TAttribute<int32> GetCurrentValueAttribute;
	GetCurrentValueAttribute.BindSPLambda(this, [this]()
	{
		return static_cast<int32>(CurrentLoadingMode);
	});

	SEnumComboBox::FOnEnumSelectionChanged EnumValueChangedDelegate = SEnumComboBox::FOnEnumSelectionChanged::CreateSPLambda(this, [this](int32 NewValue, ESelectInfo::Type SelectionType)
	{
		CurrentLoadingMode = static_cast<EChaosVDLoadRecordedDataMode>(NewValue);
	});
	
	return SNew(SEnumComboBox, StaticEnum<EChaosVDLoadRecordedDataMode>())
		.IsEnabled_Raw(this, &FChaosVDRecordingControls::CanChangeLoadingMode)
		.CurrentValue(GetCurrentValueAttribute)
		.OnEnumSelectionChanged(EnumValueChangedDelegate);
}

TSharedRef<SWidget> FChaosVDRecordingControls::GenerateDataChannelsMenu()
{
	using namespace UE::TraceBasedDebuggers;

	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.BeginSection("CVDRecordingWidget", LOCTEXT("CVDRecordingMenuChannels", "Data Channels"));
	{
		if (const FChaosVDSessionData* SessionData = GetChaosDataForCurrentSession())
		{
			for (const TPair<FString, FChaosVDDataChannelState>& DataChannelStateWithName : SessionData->DataChannelsStatesByName)
			{
				FText ChannelNamesAsText = FText::AsCultureInvariant(DataChannelStateWithName.Key);
				MenuBuilder.AddMenuEntry(
				ChannelNamesAsText,
				FText::Format(LOCTEXT("ChannelDesc", "Enable/disable the {0} channel"), ChannelNamesAsText),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::ToggleChannelEnabledState, DataChannelStateWithName.Key),
					FCanExecuteAction::CreateSP(this, &FChaosVDRecordingControls::CanChangeChannelEnabledState, DataChannelStateWithName.Key), FIsActionChecked::CreateSP(this, &FChaosVDRecordingControls::IsChannelEnabled, DataChannelStateWithName.Key)), NAME_None, EUserInterfaceActionType::ToggleButton);
			}
		}
	}

	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void FChaosVDRecordingControls::ToggleChannelEnabledState(FString ChannelName)
{
	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager();
	const TSharedPtr<FSessionInfo> SessionInfo = GetCurrentSessionInfo();
	if (RemoteSessionManager && SessionInfo)
	{
		if (FChaosVDSessionData* ChaosData = SessionInfo->GetDebuggerData<FChaosVDSessionData>())
		{
			if (FChaosVDDataChannelState* ChannelState = ChaosData->DataChannelsStatesByName.Find(ChannelName))
			{
				ChannelState->bWaitingUpdatedState = true;
				RemoteSessionManager->SendCommand(SessionInfo->Address, FChaosVDChannelStateChangeCommandMessage
					{
						FChaosVDDataChannelState{.ChannelName = ChannelState->ChannelName, .bIsEnabled = !ChannelState->bIsEnabled}
					});
			}
		}
	}
}

bool FChaosVDRecordingControls::IsChannelEnabled(FString ChannelName)
{
	using namespace UE::TraceBasedDebuggers;
	if (const FChaosVDSessionData* ChaosData = GetChaosDataForCurrentSession())
	{
		if (const FChaosVDDataChannelState* ChannelState = ChaosData->DataChannelsStatesByName.Find(ChannelName))
		{
			return ChannelState->bIsEnabled;
		}
	}

	return false;
}

bool FChaosVDRecordingControls::CanChangeChannelEnabledState(FString ChannelName)
{
	using namespace UE::TraceBasedDebuggers;
	if (const FChaosVDSessionData* ChaosData = GetChaosDataForCurrentSession())
	{
		if (const FChaosVDDataChannelState* ChannelState = ChaosData->DataChannelsStatesByName.Find(ChannelName))
		{
			return ChannelState->bCanChangeChannelState && !ChannelState->bWaitingUpdatedState;
		}
	}
	
	return false;
}

void FChaosVDRecordingControls::SelectTargetSession(FGuid SessionId)
{
	CurrentSelectedSessionId = SessionId;
}

void FChaosVDRecordingControls::GenerateCustomTargetsMenu(FMenuBuilder& MenuBuilder)
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
	{
		RemoteSessionManager->EnumerateActiveSessions([this, &MenuBuilder](const TSharedRef<FSessionInfo>& InSessionInfoRef)
		{
			if (EnumHasAnyFlags(InSessionInfoRef->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper))
			{
				return true;
			}

			const FText SessionNameAsText = FText::AsCultureInvariant(InSessionInfoRef->SessionName);
			MenuBuilder.AddMenuEntry(
			SessionNameAsText,
			FText::Format(LOCTEXT("MultiTargetItemTooltip", "Select {0} session as one of the current targets"), SessionNameAsText),
			GetIconForSession(InSessionInfoRef->InstanceId),
			FUIAction(
			FExecuteAction::CreateSP(this, &FChaosVDRecordingControls::ToggleSessionSelectionInCustomTarget, InSessionInfoRef->InstanceId),
			FCanExecuteAction::CreateSP(this, &FChaosVDRecordingControls::CanSelectInCustomTarget, InSessionInfoRef->InstanceId),
			FIsActionChecked::CreateSP(this, &FChaosVDRecordingControls::IsSessionPartOfCustomTargetSelection, InSessionInfoRef->InstanceId)),
			NAME_None, EUserInterfaceActionType::ToggleButton);

			return true;
		});
	}
}

bool FChaosVDRecordingControls::IsSessionPartOfCustomTargetSelection(FGuid SessionGuid)
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
	{
		if (TSharedPtr<FMultiSessionInfo> CustomSessionTarget = StaticCastSharedPtr<FMultiSessionInfo>(RemoteSessionManager->GetSessionInfo(FRemoteSessionsManager::CustomSessionsWrapperGUID).Pin()))
		{
			return CustomSessionTarget->InnerSessionsByInstanceID.Find(SessionGuid) != nullptr;
		}
	}

	return false;
}

void FChaosVDRecordingControls::ToggleSessionSelectionInCustomTarget(FGuid SessionGuid)
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
	{
		if (TSharedPtr<FMultiSessionInfo> CustomSessionTarget = StaticCastSharedPtr<FMultiSessionInfo>(RemoteSessionManager->GetSessionInfo(FRemoteSessionsManager::CustomSessionsWrapperGUID).Pin()))
		{
			if (CustomSessionTarget->InnerSessionsByInstanceID.Find(SessionGuid) != nullptr)
			{
				CustomSessionTarget->InnerSessionsByInstanceID.Remove(SessionGuid);
			}
			else
			{
				CustomSessionTarget->InnerSessionsByInstanceID.Add(SessionGuid, RemoteSessionManager->GetSessionInfo(SessionGuid));
			}

			SelectTargetSession(FRemoteSessionsManager::CustomSessionsWrapperGUID);
		}
	}
}

bool FChaosVDRecordingControls::CanSelectInCustomTarget(FGuid SessionGuid) const
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
	{
		if (const TSharedPtr<FSessionInfo> CustomSessionTarget = RemoteSessionManager->GetSessionInfo(SessionGuid).Pin())
		{
			return CustomSessionTarget->ReadyState == ERemoteSessionReadyState::Ready;
		}
	}

	return false;
}

bool FChaosVDRecordingControls::CanSelectMultiSessionTarget(FGuid SessionGuid) const
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
	{
		if (const TSharedPtr<FSessionInfo> CustomSessionTarget = RemoteSessionManager->GetSessionInfo(SessionGuid).Pin())
		{
			return CanSelectMultiSessionTarget(CustomSessionTarget.ToSharedRef());
		}
	}

	return false;
}

bool FChaosVDRecordingControls::CanSelectMultiSessionTarget(const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfoRef) const
{
	using namespace UE::TraceBasedDebuggers;
	if (EnumHasAnyFlags(SessionInfoRef->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper))
	{
		const TSharedRef<FMultiSessionInfo> AsMultiSessionInfo = StaticCastSharedRef<FMultiSessionInfo>(SessionInfoRef);
		return !AsMultiSessionInfo->InnerSessionsByInstanceID.IsEmpty();
	}

	return false;
}

void FChaosVDRecordingControls::ToggleAutoStartPlayback()
{
	if (UChaosVDGeneralSettings* Settings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDGeneralSettings>())
	{
		FProperty* AutoStartProperty = FindFieldChecked<FProperty>(UChaosVDGeneralSettings::StaticClass(), "bAutoStartLiveSessionsPlayback");
		Settings->PreEditChange(AutoStartProperty);
		Settings->bAutoStartLiveSessionsPlayback = !Settings->bAutoStartLiveSessionsPlayback;
		Settings->PostEditChange();
	}
}

bool FChaosVDRecordingControls::IsAutoStartPlaybackEnabled() const
{
	const UChaosVDGeneralSettings* Settings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDGeneralSettings>();
	return Settings ? Settings->bAutoStartLiveSessionsPlayback : false;
}

void FChaosVDRecordingControls::ToggleSaveTracesToDisk()
{
	if (UChaosVDGeneralSettings* Settings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDGeneralSettings>())
	{
		FProperty* SaveToDiskProperty = FindFieldChecked<FProperty>(UChaosVDGeneralSettings::StaticClass(), "bSaveRecordingsToDisk");
		Settings->PreEditChange(SaveToDiskProperty);
		Settings->bSaveRecordingsToDisk = !Settings->bSaveRecordingsToDisk;
		Settings->PostEditChange();
	}
}

bool FChaosVDRecordingControls::IsSaveTracesToDiskEnabled()
{
	const UChaosVDGeneralSettings* Settings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDGeneralSettings>();
	return Settings ? Settings->bSaveRecordingsToDisk : false;
}

FSlateIcon FChaosVDRecordingControls::GetIconForSession(FGuid SessionId)
{
	if (const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> SessionInfo = GetSessionInfo(SessionId))
	{
		return SessionInfo->IsRecording(Chaos::VD::DebuggerGuid) ? FSlateIcon(FChaosVDStyle::GetStyleSetName(),FName("RecordIcon"), FName("RecordIcon")) : FSlateIcon();
	}

	return FSlateIcon();
}

TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> FChaosVDRecordingControls::GetCurrentSessionInfo() const
{
	return GetSessionInfo(CurrentSelectedSessionId);
}

FChaosVDSessionData* FChaosVDRecordingControls::GetChaosDataForCurrentSession() const
{
	if (const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> SessionInfo = GetCurrentSessionInfo())
	{
		return SessionInfo->GetDebuggerData<FChaosVDSessionData>();
	}
	return nullptr;
}

TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> FChaosVDRecordingControls::GetSessionInfo(FGuid Id) const
{
	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager();
	TSharedPtr<FSessionInfo> SessionInfo = RemoteSessionManager ? RemoteSessionManager->GetSessionInfo(Id).Pin() : nullptr;

	return SessionInfo;
}

bool FChaosVDRecordingControls::HasDataChannelsSupport() const
{
	if (const FChaosVDSessionData* SessionData = GetChaosDataForCurrentSession())
	{
		return !SessionData->DataChannelsStatesByName.IsEmpty();
	}
	return false;
}

bool FChaosVDRecordingControls::CanChangeLoadingMode() const
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FSessionInfo> CurrentSession = GetCurrentSessionInfo())
	{
		// In multi session mode targets, the loading mode is controlled automatically
		if (EnumHasAnyFlags(CurrentSession->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper))
		{
			return false;
		}
		else if (const TSharedPtr<SChaosVDMainTab> MainTabSharedPtr = MainTabWeakPtr.Pin())
		{
			// If nothing is loaded yet, it does not make sense change the loading mode
			return !MainTabSharedPtr->GetChaosVDEngineInstance()->GetTraceSessionDescriptors().IsEmpty();
		}
	}

	return false;
}

const FSlateBrush* FChaosVDRecordingControls::GetRecordOrStopButton() const
{
	const FSlateBrush* RecordIconBrush = FChaosVDStyle::Get().GetBrush("RecordIcon");
	return bRecordingButtonHovered && IsRecording() ? FChaosVDStyle::Get().GetBrush("StopIcon") : RecordIconBrush;
}

void FChaosVDRecordingControls::HandleRecordingStop(const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo>&)
{
	if (UStatusBarSubsystem* StatusBarSubsystem = GEditor ? GEditor->GetEditorSubsystem<UStatusBarSubsystem>() : nullptr)
	{
		StatusBarSubsystem->PopStatusBarMessage(StatusBarID, RecordingMessageHandle);

		const FText LiveSessionEnded = LOCTEXT("RecordingSessionEndedMessage", "Recording session has ended");
		LiveSessionEndedMessageHandle = StatusBarSubsystem->PushStatusBarMessage(StatusBarID, LiveSessionEnded);
	}
}

void FChaosVDRecordingControls::HandleRecordingStart(const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo>& InSessionInfo)
{
	UStatusBarSubsystem* StatusBarSubsystem = GEditor ? GEditor->GetEditorSubsystem<UStatusBarSubsystem>() : nullptr;
	if (!StatusBarSubsystem)
	{
		return;
	}
	
	if (RecordingPathMessageHandle.IsValid())
	{
		StatusBarSubsystem->PopStatusBarMessage(StatusBarID, RecordingPathMessageHandle);
		RecordingPathMessageHandle = FStatusBarMessageHandle();
	}
	
	if (LiveSessionEndedMessageHandle.IsValid())
	{
		StatusBarSubsystem->PopStatusBarMessage(StatusBarID, LiveSessionEndedMessageHandle);
		LiveSessionEndedMessageHandle = FStatusBarMessageHandle();
	}

	RecordingMessageHandle = StatusBarSubsystem->PushStatusBarMessage(StatusBarID, LOCTEXT("RecordingMessage", "Recording..."));
}

void FChaosVDRecordingControls::ExecuteAsyncConnectionAttemptTaskWithRetry(FGuid SessionID, int32 RemainingRetries, const TFunction<bool()>& InRecordingStartAttemptCallback, const TFunction<void()>& InRecordingFailedCallback)
{
	TSharedPtr<FAsyncConnectionAttemptTask> ConnectionAttemptRequest = MakeShared<FAsyncConnectionAttemptTask>(SessionID, InRecordingStartAttemptCallback, InRecordingFailedCallback, StaticCastWeakPtr<FChaosVDRecordingControls>(AsWeak()));
	ConnectionAttemptRequest->Start(RemainingRetries, IntervalBetweenAutoplayConnectionAttemptsSeconds);
}

void FChaosVDRecordingControls::FAsyncConnectionAttemptTask::HandleSuccess()
{
	State = EState::Success;

	if (TSharedPtr<FChaosVDRecordingControls> OwnerPtr = Owner.Pin())
	{
		OwnerPtr->HandleConnectionAttemptResult(SessionID, EChaosVDLiveConnectionAttemptResult::Success, ProgressNotification);
	}
}

void FChaosVDRecordingControls::FAsyncConnectionAttemptTask::HandleFailure()
{
	State = EState::Failed;

	if (RecordingFailedCallback)
	{
		RecordingFailedCallback();
	}

	if (TSharedPtr<FChaosVDRecordingControls> OwnerPtr = Owner.Pin())
	{
		OwnerPtr->HandleConnectionAttemptResult(SessionID, EChaosVDLiveConnectionAttemptResult::Failed, ProgressNotification);
	}
}

bool FChaosVDRecordingControls::FAsyncConnectionAttemptTask::CanExecute() const
{
	// The only two states where Execute() can be run are Not Started and InProgress
	// In Progress is allowed because we might need to execute again as part of the retry process
	return State == EState::NotStarted || State == EState::InProgress;
}

void FChaosVDRecordingControls::CancelInFlightConnectionAttempt(const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfo)
{
	const FGuid SessionID = SessionInfo ? SessionInfo->InstanceId : FGuid{};
	if (const TSharedPtr<FAsyncConnectionAttemptTask>* ExistingRequestInFlightPtrPtr = InFlightAsyncConnectionRequests.Find(SessionID))
	{
		if (const TSharedPtr<FAsyncConnectionAttemptTask> ExistingRequestInFlightPtr = *ExistingRequestInFlightPtrPtr)
		{
			ExistingRequestInFlightPtr->Cancel();
		}
		else
		{
			UE_LOG(LogChaosVDEditor, Verbose, TEXT("[%hs] Attempted to cancel a connection of a Session that is no linger valid | Session ID [%s] ."), __func__, *SessionID.ToString());
		}

		return;
	}

	UE_LOG(LogChaosVDEditor, Verbose, TEXT("[%hs] Session ID [%s] not found."), __func__, *SessionID.ToString());
}

void FChaosVDRecordingControls::HandleRemoteSessionsUpdated()
{
	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FSessionInfo> CurrentSessionPtr = GetCurrentSessionInfo();
	if (!CurrentSessionPtr)
	{
		// if the session that is currently selected is not valid, try to find a valid session and select that as default target session
		if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager())
		{
			if (const TSharedPtr<FSessionInfo> FirstValidSession = RemoteSessionManager->GetFirstAvailableSingleSessionInfo().Pin())
			{
				SelectTargetSession(FirstValidSession->InstanceId);
				return;
			}
		}

		SelectTargetSession(FRemoteSessionsManager::InvalidSessionGUID);
	}
}

FChaosVDRecordingControls::FAsyncConnectionAttemptTask::~FAsyncConnectionAttemptTask()
{
	if (RetryDelegateHandle.IsValid())
	{
		FTSTicker::RemoveTicker(RetryDelegateHandle);
		RetryDelegateHandle = FTSTicker::FDelegateHandle();
	}
}

void FChaosVDRecordingControls::FAsyncConnectionAttemptTask::Cancel()
{
	State = EState::Canceled;

	if (RecordingFailedCallback)
	{
		RecordingFailedCallback();
	}

	if (TSharedPtr<FChaosVDRecordingControls> OwnerPtr = Owner.Pin())
	{
		OwnerPtr->HandleConnectionAttemptResult(SessionID, EChaosVDLiveConnectionAttemptResult::Canceled, ProgressNotification);
	}
}

void FChaosVDRecordingControls::FAsyncConnectionAttemptTask::ScheduleRetry()
{
	if (!CanExecute())
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] This connection attempt is in an invalid state | Current State Value [%u]"), __func__, State);
		return;
	}

	if (RetryDelegateHandle.IsValid())
	{
		UE_LOG(LogChaosVDEditor, Warning, TEXT("[%hs] Attempted to schedule a retry when there is one already scheduled"), __func__);
		return;
	}

	if (RemainingRetries <= 0)
	{
		UE_LOG(LogChaosVDEditor, Warning, TEXT("[%hs] Failed to connect to live session | attempts exhausted..."), __func__);
		HandleFailure();
		return;
	}
	
	RemainingRetries--;

	RetryDelegateHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSPLambda(AsShared(), [this](float DeltaTime)
	{
		Execute();
		return false;
	}), IntervalBetweenAttemptsSeconds);
}

void FChaosVDRecordingControls::FAsyncConnectionAttemptTask::Start(int32 InMaxRetriesAttempts, float InIntervalBetweenAttemptsSeconds)
{
	if (State != EState::NotStarted)
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] This connection attempt is already started or in an invalid state | Current State Value [%u]"), __func__, State);
		return;
	}

	TSharedPtr<FChaosVDRecordingControls> OwnerPtr = Owner.Pin();
	if (!OwnerPtr)
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] This connection attempt is does not have a valid owner | Cannot start attempt... "), __func__);
		return;
	}

	if (TSharedPtr<FAsyncConnectionAttemptTask>* ExistingRequestInFlight = OwnerPtr->InFlightAsyncConnectionRequests.Find(SessionID))
	{
		UE_LOG(LogChaosVDEditor, Warning, TEXT("[%hs] There is a connection attempt in fight for this session. attempting to cancel it | Session ID [%s]"), __func__, *SessionID.ToString());
		(*ExistingRequestInFlight)->Cancel();
	}

	OwnerPtr->InFlightAsyncConnectionRequests.Add(SessionID, AsShared());

	State = EState::InProgress;

	RemainingRetries = InMaxRetriesAttempts;
	IntervalBetweenAttemptsSeconds = InIntervalBetweenAttemptsSeconds;
	
	if (!ProgressNotification)
	{
		FNotificationInfo Info(LOCTEXT("ConnectingToSessionMessage", "Connecting Session ..."));
		Info.bFireAndForget = false;
		Info.FadeOutDuration = 3.0f;
		Info.ExpireDuration = 0.0f;
		Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("CancelConnectionAttemptButton", "Cancel"), LOCTEXT("CancelConnectionAttemptButtonTip", "Cancels the active connection attempt."),
		FSimpleDelegate::CreateSP(AsShared(), &FAsyncConnectionAttemptTask::Cancel)));

		ProgressNotification = OwnerPtr->PushConnectionAttemptNotification(Info);
	}
	
	// We need to wait at least one tick before attempting to connect to give it time to the trace to be initialized, write to disk, and for the
	// session manager to hear back from a remote instance
	ScheduleRetry();
}

void FChaosVDRecordingControls::FAsyncConnectionAttemptTask::Execute()
{
	if (RetryDelegateHandle.IsValid())
	{
		FTSTicker::RemoveTicker(RetryDelegateHandle);
		RetryDelegateHandle.Reset();
	}

	if (!CanExecute())
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] This connection attempt is in an invalid state | Current State Value [%u]"), __func__, State);
		return;
	}

	if (!RecordingStartAttemptCallback)
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] Failed to connect to session | Invalid callback provided..."), __func__);
		HandleFailure();
		return;
	}

	if (TSharedPtr<FChaosVDRecordingControls> OwnerPtr = Owner.Pin())
	{
		 OwnerPtr->UpdateConnectionAttemptNotification(ProgressNotification, RemainingRetries);
	}

	// CVD needs the trace session name to be able to load a live session. Although the session exist, the session name might not be written right away
	// Trace files don't really have metadata, it is all part of the same stream, so we need to wait until it is written which might take a few ticks.
	// Therefore, if it is not ready, try again a few times.
	if (!RecordingStartAttemptCallback())
	{
		UE_LOG(LogChaosVDEditor, Verbose, TEXT("[%hs] Failed to connect to live session | Attempting again in [%f]..."), __func__, IntervalBetweenAttemptsSeconds);
		ScheduleRetry();
	}
	else
	{
		HandleSuccess();
	}
}

FChaosVDRecordingControls::FTraceStoreConnectionSettings FChaosVDRecordingControls::GetTraceStoreConnectionSettings(const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& InSessionInfoRef)
{
	using namespace UE::TraceBasedDebuggers;
	FTraceStoreConnectionSettings ConnectionSettings;

	if (!ensure(!EnumHasAnyFlags(InSessionInfoRef->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper)))
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%s] Cannot not be called with a multi session wrapper."), ANSI_TO_TCHAR(__FUNCTION__));

		return ConnectionSettings;
	}

	const FTraceConnectionDetails& RecordingSessionDetails = InSessionInfoRef->GetTraceConnectionDetails();

	if (const UE::Trace::FStoreClient::FSessionInfo* TraceSessionInfo = FTraceSessionsManager::GetTraceSessionInfo(RecordingSessionDetails.TraceTarget, RecordingSessionDetails.TraceGuid))
	{
		ConnectionSettings.SessionAddress = RecordingSessionDetails.TraceTarget;
		ConnectionSettings.TraceID = TraceSessionInfo->GetTraceId();
		return ConnectionSettings;
	}

	return ConnectionSettings;
}

void FChaosVDRecordingControls::ToggleMultiSessionSessionRecordingState(const TSharedRef<UE::TraceBasedDebuggers::FMultiSessionInfo>& InSessionInfoRef)
{
	const TSharedPtr<SChaosVDMainTab> MainTabSharedPtr = MainTabWeakPtr.Pin();
	if (!ensure(MainTabSharedPtr))
	{
		return;
	}

	bool bNewRecordingState = !IsRecording();

	if (bNewRecordingState)
	{
		CurrentLoadingMode = EChaosVDLoadRecordedDataMode::MultiSource;
		MainTabSharedPtr->GetChaosVDEngineInstance()->CloseActiveTraceSessions();
	}

	InSessionInfoRef->EnumerateInnerSessions([this, bNewRecordingState](const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& InInnerSessionRef)
	{
		SetSessionRecordingState(bNewRecordingState, InInnerSessionRef);
		return true;
	});
}

void FChaosVDRecordingControls::ToggleSingleSessionRecordingState(const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfoRef)
{
	SetSessionRecordingState(!SessionInfoRef->IsRecording(Chaos::VD::DebuggerGuid), SessionInfoRef);
}

void FChaosVDRecordingControls::SetSessionRecordingState(bool bIsRecording, const TSharedRef<UE::TraceBasedDebuggers::FSessionInfo>& SessionInfoRef)
{
	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetSessionsManager();
	if (!RemoteSessionManager)
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] Session Manager is not available"), __func__);
		return;
	}

	if (bIsRecording)
	{
		const TSharedPtr<SChaosVDMainTab> MainTabSharedPtr = MainTabWeakPtr.Pin();
		if (!ensure(MainTabSharedPtr))
		{
			// This should not be possible, but if we don't have a valid tab instance it will not be possible to properly handle any start recording attempt
			UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] Main Tab instance is not available"), __func__);
			return;
		}

		TArray<FString, TInlineAllocator<1>> RecordingArgs;

		int32 RemainingRetries = 4;
		ETraceTransportMode DataTransportOverrideMode = ETraceTransportMode::Invalid;

		if (const UChaosVDGeneralSettings* Settings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDGeneralSettings>())
		{
			RemainingRetries = Settings->MaxConnectionRetries;
			DataTransportOverrideMode = Settings->GetTransportModeForTargetType(SessionInfoRef->BuildTargetType);
		}
		else
		{
			UE_LOG(LogChaosVDEditor, Warning, TEXT("Failed to obtain setting object. Setting the retries attempts to connect to a session to 4 as a fallback."))
		}

		// Set the session in a busy state so the auto-expire policy for it is relaxed. Starting a recording might cause the remote instance to stall for a few seconds
		// if the map loaded is too complex
		SessionInfoRef->ReadyState = ERemoteSessionReadyState::Busy;

		auto RecordingAttemptFailedCallback = [WeakMainTabPtr = StaticCastWeakPtr<SChaosVDMainTab>(MainTabSharedPtr->AsWeak()), SessionGUID = SessionInfoRef->InstanceId]()
		{
			const TSharedPtr<FRemoteSessionsManager> RemoteSessionManagerPtr = FChaosVDEngineEditorBridge::Get().GetSessionsManager();
			const TSharedPtr<FSessionInfo> SessionInfoPtr = RemoteSessionManagerPtr ? RemoteSessionManagerPtr->GetSessionInfo(SessionGUID).Pin() : nullptr;

			if (!SessionInfoPtr)
			{
				return;
			}

			SessionInfoPtr->ReadyState = ERemoteSessionReadyState::Ready;

			if (const TSharedPtr<SChaosVDMainTab> MainTab = WeakMainTabPtr.Pin())
			{
				MainTab->GetChaosVDEngineInstance()->CloseSessionByRemoteSessionID(SessionGUID);
			}
		};

		FChaosVDStartRecordingCommandMessage RecordingParams;
		RecordingParams.RecordingMode = ERecordingMode::Live;
		RecordingParams.TransportMode = DataTransportOverrideMode != ETraceTransportMode::Invalid ? DataTransportOverrideMode : ETraceTransportMode::Direct;

		check(GLog);
		bool bOutCanBindAll = false;
		//TODO: Add a way to specify a local address in case we have multiple adapters?
		TSharedRef<FInternetAddr> LocalIP = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLocalHostAddr(*GLog, bOutCanBindAll);

		constexpr bool bAppendPort = false;
		RecordingParams.Target = LocalIP->ToString(bAppendPort);

#if WITH_CHAOS_VISUAL_DEBUGGER
		{
			using namespace Chaos::VisualDebugger;
			FChaosVDDataChannelsManager::Get().EnumerateDataChannels([&RecordingParams](const TWeakPtr<FChaosVDOptionalDataChannel>& Channel)
			{
				if (TSharedPtr<FChaosVDOptionalDataChannel> LockedChannel = Channel.Pin())
				{
					if (LockedChannel->IsChannelEnabled())
					{
						RecordingParams.DataChannelsEnabledOverrideList.Add(LockedChannel->GetId().ToString());
					}
				}
				return true;
			});
		}
#endif

		if (RecordingParams.TransportMode == ETraceTransportMode::Direct)
		{
			// Direct Tracing mode requires opening a trace session in the editor side first before starting the recording
			// so targets have something to connect to (Usually targets connect to a running trace server)
			if (!MainTabSharedPtr->ConnectToLiveSession_Direct(SessionInfoRef->InstanceId, CurrentLoadingMode))
			{
				UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] Failed to connect to live session using direct trace mode"), __func__);
				RecordingAttemptFailedCallback();
				return;
			}

			// If we get here it means we have at least one valid session
			const FTraceSessionDescriptor& SessionDesc = MainTabSharedPtr->GetChaosVDEngineInstance()->GetTraceSessionDescriptors().Last();

			RecordingParams.Target.Appendf(TEXT(":%u"), SessionDesc.SessionPort);

			RemoteSessionManager->SendCommand(SessionInfoRef->Address, RecordingParams);

			ExecuteAsyncConnectionAttemptTaskWithRetry(SessionInfoRef->InstanceId, RemainingRetries, [WeakThis = AsWeak(), SessionInstanceId = SessionInfoRef->InstanceId]()
			{
				const TSharedPtr<FRemoteSessionsManager> RemoteSessionManagerPtr = FChaosVDEngineEditorBridge::Get().GetSessionsManager();
				const TSharedPtr<FSessionInfo> SessionInfoPtr = RemoteSessionManagerPtr ? RemoteSessionManagerPtr->GetSessionInfo(SessionInstanceId).Pin() : nullptr;
				if (!SessionInfoPtr)
				{
					return false;
				}

				// In Direct trace mode we if we get connection details from the remote instance, we can assume the connection succeeded.
				return SessionInfoPtr->GetTraceConnectionDetails().IsValid();

			}, RecordingAttemptFailedCallback);
		}
		else if (RecordingParams.TransportMode == ETraceTransportMode::Relay)
		{
			// Relay Tracing mode requires opening a trace session in the editor side first before starting the recording
			// so targets have something to connect to (Usually targets connect to a running trace server)
			if (!MainTabSharedPtr->ConnectToLiveSession_Relay(SessionInfoRef->InstanceId, CurrentLoadingMode))
			{
				UE_LOG(LogChaosVDEditor, Error, TEXT("[%hs] Failed to connect to live session using relay trace mode"), __func__);
				RecordingAttemptFailedCallback();
				return;
			}

			RemoteSessionManager->SendCommand(SessionInfoRef->Address, RecordingParams);

#if WITH_CHAOS_VISUAL_DEBUGGER
			// Once the start recording command is issued, we can try to connect to the created session (if everything went well).
			// If it didn't go well, this will take care of update the UI to notify the user
			ExecuteAsyncConnectionAttemptTaskWithRetry(SessionInfoRef->InstanceId, RemainingRetries, [WeakThis = AsWeak(), SessionInstanceId = SessionInfoRef->InstanceId]()
			{
				const TSharedPtr<FRemoteSessionsManager> RemoteSessionManagerPtr = FChaosVDEngineEditorBridge::Get().GetSessionsManager();
				const TSharedPtr<FSessionInfo> SessionInfoPtr = RemoteSessionManagerPtr ? RemoteSessionManagerPtr->GetSessionInfo(SessionInstanceId).Pin() : nullptr;
				if (!SessionInfoPtr)
				{
					return false;
				}

				const FTraceConnectionDetails& RecordingSessionDetails = SessionInfoPtr->GetTraceConnectionDetails();

				// We didn't receive the connection details yet. Trying again later...
				if (!RecordingSessionDetails.IsValid())
				{
					return false;
				}

				// Check if there is a connection attempt in progress and its results
				const EConnectionAttemptResult ConnectionAttemptStatus = FChaosVDEngineEditorBridge::Get().GetTraceRelayTransportInstance()->GetConnectionAttemptResult(SessionInstanceId);
				switch (ConnectionAttemptStatus)
				{
				case EConnectionAttemptResult::InProgress:
					{
						// A connection attempt started, but we don't have the results yet. Trying again later...
						return false;
					}
				case EConnectionAttemptResult::NotStarted:
					{
						FRelayConnectionInfo ConnectionInfo;
						ConnectionInfo.Port = RecordingSessionDetails.Port;
						ConnectionInfo.Address = RecordingSessionDetails.TraceTarget;
						ConnectionInfo.CertificateAuthority = RecordingSessionDetails.CertAuth;
						EConnectionAttemptResult Result = FChaosVDEngineEditorBridge::Get().GetTraceRelayTransportInstance()->ConnectToRelay(SessionInstanceId, ConnectionInfo);

						return Result == EConnectionAttemptResult::Success;
					}
				case EConnectionAttemptResult::Success:
					// The current connection attempt succeeded, we can stop the async retry loop
					return true;
				case EConnectionAttemptResult::Failed:
				default:
					// There was a connection attempt, but it failed. Abandoning the retry attempt as they will not succeed
					return false;
				}
			},
			RecordingAttemptFailedCallback);
#endif
		}
	}
	else
	{
		CancelInFlightConnectionAttempt(SessionInfoRef.ToSharedPtr());
		RemoteSessionManager->SendCommand(SessionInfoRef->Address, FChaosVDStopRecordingCommandMessage{});
	}
}

FReply FChaosVDRecordingControls::ToggleRecordingState()
{
	using namespace UE::TraceBasedDebuggers;
	TSharedPtr<FSessionInfo> SessionInfoPtr = GetCurrentSessionInfo();
	if (!SessionInfoPtr)
	{
		return FReply::Handled();
	}

	if (EnumHasAnyFlags(SessionInfoPtr->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper))
	{
		ToggleMultiSessionSessionRecordingState(StaticCastSharedPtr<FMultiSessionInfo>(SessionInfoPtr).ToSharedRef());
	}
	else
	{
		ToggleSingleSessionRecordingState(SessionInfoPtr.ToSharedRef());
	}

	return FReply::Handled();
}

bool FChaosVDRecordingControls::IsRecordingToggleButtonEnabled() const
{
	using namespace UE::TraceBasedDebuggers;
	if (CurrentSelectedSessionId == FRemoteSessionsManager::InvalidSessionGUID)
	{
		return false;
	}

	TSharedPtr<FSessionInfo> SessionInfo = GetCurrentSessionInfo();
	if (!SessionInfo)
	{
		return false;
	}

	// Do not allow recording if another trace-based debuggers is already recording in the current session
	if (SessionInfo->LastKnownRecordingState.DebuggerId.IsValid()
		&& SessionInfo->LastKnownRecordingState.DebuggerId != Chaos::VD::DebuggerGuid
		&& SessionInfo->LastKnownRecordingState.bIsRecording)
	{
		return false;
	}

	if (!IsRecording())
	{
		return true;
	}

	// If we are recording, don't show the stop button for the mode that is disabled
	if (EnumHasAnyFlags(SessionInfo->GetSessionTypeAttributes(), ERemoteSessionAttributes::IsMultiSessionWrapper))
	{
		TSharedPtr<FMultiSessionInfo> AsMultiSessionInfo = StaticCastSharedPtr<FMultiSessionInfo>(SessionInfo);

		return CanSelectMultiSessionTarget(SessionInfo.ToSharedRef());
	}

	return true;
}

EVisibility FChaosVDRecordingControls::IsRecordingToggleButtonVisible() const
{
	return EVisibility::Visible;
}

void FChaosVDRecordingControls::AddToMenu(FName ExistingMenu)
{
	UToolMenu* ToolBar = UToolMenus::Get()->ExtendMenu(ExistingMenu);
	if (!ensure(ToolBar))
	{
		return;
	}

	FToolMenuSection& Section = ToolBar->AddSection("RecordingControls");

	Section.AddDynamicEntry("Controls", FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
	{
		const UChaosVDMainToolbarMenuContext* Context = InSection.FindContext<UChaosVDMainToolbarMenuContext>();
		TSharedPtr<SChaosVDMainTab> MainTabPtr = Context->MainTab.Pin();
		TSharedPtr<FChaosVDRecordingControls> RecordingControls = MainTabPtr ? MainTabPtr->GetRecordingControls() : nullptr;
		if (!ensure(RecordingControls))
		{
			return;
		}

		TSharedRef<SWidget> StartRecordingButton = SNew(SBox).Padding(4.0f,0.0f)[ RecordingControls->GenerateToggleRecordingStateButton(LOCTEXT("RecordButtonDesc", "Starts a recording for the current session, saving it directly to file")) ];
		TSharedRef<SWidget> SessionsDropdown = SNew(SBox).Padding(4.0f,0.0f)[ RecordingControls->GenerateTargetSessionSelector() ];
		TSharedRef<SWidget> RecordingTime = RecordingControls->GenerateRecordingTimeTextBlock();
		TSharedRef<SWidget> DataChannelsButton = SNew(SBox).Padding(4.0f,0.0f)[ RecordingControls->GenerateDataChannelsButton() ];
		TSharedRef<SWidget> AdvancedRecordingOptionsButton = SNew(SBox).Padding(1.0f,0.0f)[ RecordingControls->GenerateAdvancedRecordOptionsButton() ];

		InSection.AddSeparator("RecordingControlsDivider");

		InSection.AddEntry(
			FToolMenuEntry::InitWidget(
				"AvailableSessions",
				SessionsDropdown,
				FText::GetEmpty(),
				false,
				false
			));

		InSection.AddEntry(
			FToolMenuEntry::InitWidget(
				"StartRecording",
				StartRecordingButton,
				FText::GetEmpty(),
				true,
				false
			));

		InSection.AddEntry(
		FToolMenuEntry::InitWidget(
			"AdvancedRecordingOptions",
			AdvancedRecordingOptionsButton,
			FText::GetEmpty(),
			true,
			false
		));

		InSection.AddEntry(
			FToolMenuEntry::InitWidget(
				"RecordingTime",
				RecordingTime,
				FText::GetEmpty(),
				false,
				false
			));

		InSection.AddEntry(
			FToolMenuEntry::InitWidget(
				"DataChannelsButton",
				DataChannelsButton,
				FText::GetEmpty(),
				false,
				false
			));
	}));
}

bool FChaosVDRecordingControls::IsRecording() const
{
	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FSessionInfo> SessionInfo = GetCurrentSessionInfo();
	return SessionInfo ? SessionInfo->IsRecording(Chaos::VD::DebuggerGuid) : false;
}

FText FChaosVDRecordingControls::GetRecordingTimeText() const
{
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FSessionInfo> SessionInfo = GetCurrentSessionInfo())
	{
		FNumberFormattingOptions FormatOptions;
		FormatOptions.MinimumFractionalDigits = 2;
		FormatOptions.MaximumFractionalDigits = 2;

		FText SecondsText = FText::AsNumber(SessionInfo->LastKnownRecordingState.ElapsedTime, &FormatOptions);
		return FText::Format(LOCTEXT("RecordingTimer","{0} s"), SecondsText);
	}

	return LOCTEXT("RecordingTimerError","Failed to get time information");
}

TSharedPtr<SNotificationItem> FChaosVDRecordingControls::PushConnectionAttemptNotification(const FNotificationInfo& InNotificationInfo)
{
	TSharedPtr<SNotificationItem> ConnectionAttemptNotification = FSlateNotificationManager::Get().AddNotification(InNotificationInfo);
	
	if (ConnectionAttemptNotification.IsValid())
	{
		ConnectionAttemptNotification->SetCompletionState(SNotificationItem::CS_Pending);
		return ConnectionAttemptNotification;
	}

	return nullptr;
}

void FChaosVDRecordingControls::UpdateConnectionAttemptNotification(const TSharedPtr<SNotificationItem>& InNotification, int32 AttemptsRemaining)
{
	if (InNotification)
	{
		InNotification->SetSubText(FText::FormatOrdered(LOCTEXT("SessionConnectionAttemptSubText", "Attempts Remaining {0}"), AttemptsRemaining));
	}
}

void FChaosVDRecordingControls::HandleConnectionAttemptResult(FGuid SessionGUID, EChaosVDLiveConnectionAttemptResult Result, const TSharedPtr<SNotificationItem>& InNotification)
{
	InFlightAsyncConnectionRequests.Remove(SessionGUID);

	if (InNotification)
	{
		switch (Result)
		{
		case EChaosVDLiveConnectionAttemptResult::Success:
			{
				InNotification->SetText(LOCTEXT("SessionConnectionSuccess", "Connected!"));
				InNotification->SetSubText(FText::GetEmpty());
				InNotification->SetCompletionState(SNotificationItem::ECompletionState::CS_Success);
				break;
			}
		case EChaosVDLiveConnectionAttemptResult::Canceled:
			{
				InNotification->SetText(LOCTEXT("SessionConnectionCanceledText", "Connection Attempt Canceled"));
				InNotification->SetCompletionState(SNotificationItem::ECompletionState::CS_None);
				break;
			}
		case EChaosVDLiveConnectionAttemptResult::Failed:
			{
				InNotification->SetText(LOCTEXT("SessionConnectionFailedText", "Failed to connect"));
				InNotification->SetSubText(LOCTEXT("SessionConnectionFailedSubText", "See the logs for more details..."));
				InNotification->SetCompletionState(SNotificationItem::ECompletionState::CS_Fail);
				break;
			}
		default:
			{
				InNotification->SetText(LOCTEXT("SessionConnectionUnknownText", "Something went wrong..."));
				InNotification->SetSubText(LOCTEXT("SessionConnectionUnknownTextSubText", "See the logs for more details..."));
				InNotification->SetCompletionState(SNotificationItem::ECompletionState::CS_Fail);
				break;
			}
		}

		InNotification->ExpireAndFadeout();
	}
}

#undef LOCTEXT_NAMESPACE 
