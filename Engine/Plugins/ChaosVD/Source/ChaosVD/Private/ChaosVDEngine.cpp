// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVDEngine.h"

#include "ChaosVDModule.h"
#include "ChaosVDPlaybackController.h"
#include "ChaosVDRuntimeModule.h"
#include "ChaosVDScene.h"
#include "ChaosVDSettingsManager.h"
#include "Chaos/ChaosVDEngineEditorBridge.h"
#include "ChaosVisualDebugger/ChaosVDOptionalDataChannel.h"
#include "Settings/ChaosVDMiscSettings.h"
#include "Trace/ChaosVDTraceManager.h"

void FChaosVDEngine::Initialize()
{
	if (bIsInitialized)
	{
		return;
	}

	// Create an Empty Scene
	CurrentScene = MakeShared<FChaosVDScene>();
	CurrentScene->Initialize();

	PlaybackController = MakeShared<FChaosVDPlaybackController>(CurrentScene);

	if (TSharedPtr<FChaosVDRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetRemoteSessionsManager())
	{
		LiveSessionStoppedDelegateHandle = RemoteSessionManager->OnSessionRecordingStopped().AddLambda([WeakThis = AsWeak()](TWeakPtr<FChaosVDSessionInfo> Session)
		{
			if (const TSharedPtr<FChaosVDEngine> CVDEngine = WeakThis.Pin())
			{
				if (CVDEngine->HasAnyLiveSessionActive())
				{
					CVDEngine->StopActiveTraceSessions();

					if (CVDEngine->PlaybackController)
					{
						CVDEngine->PlaybackController->HandleDisconnectedFromSession();
					}
				}
			}
		});
	}

	RestoreDataChannelsEnabledStateFromSave();
	
	bIsInitialized = true;
}

void FChaosVDEngine::CloseActiveTraceSessions()
{
	if (const TSharedPtr<FChaosVDTraceManager> CVDTraceManager = FChaosVDModule::Get().GetTraceManager())
	{
		for (FChaosVDTraceSessionDescriptor& SessionDescriptor : CurrentSessionDescriptors)
		{
			OnSessionClosed().Broadcast(SessionDescriptor);

			CVDTraceManager->CloseSession(SessionDescriptor.SessionName);
			SessionDescriptor.bIsLiveSession = false;
		}
	}

	CurrentSessionDescriptors.Reset();

	if (PlaybackController)
	{
		PlaybackController->UnloadCurrentRecording(EChaosVDUnloadRecordingFlags::BroadcastChanges);
	}
}

void FChaosVDEngine::StopActiveTraceSessions()
{
	if (const TSharedPtr<FChaosVDTraceManager> CVDTraceManager = FChaosVDModule::Get().GetTraceManager())
	{
		for (FChaosVDTraceSessionDescriptor& SessionDescriptor : CurrentSessionDescriptors)
		{
			CVDTraceManager->StopSession(SessionDescriptor.SessionName);
		}
	}
}

void FChaosVDEngine::DeInitialize()
{
	if (!bIsInitialized)
	{
		return;
	}

	CurrentScene->DeInitialize();
	CurrentScene.Reset();
	PlaybackController.Reset();

	CloseActiveTraceSessions();

	if (TSharedPtr<FChaosVDRemoteSessionsManager> RemoteSessionManager = FChaosVDEngineEditorBridge::Get().GetRemoteSessionsManager())
	{
		RemoteSessionManager->OnSessionRecordingStopped().Remove(LiveSessionStoppedDelegateHandle);
	}

	LiveSessionStoppedDelegateHandle = FDelegateHandle();

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

#if WITH_CHAOS_VISUAL_DEBUGGER

	if (DataChannelStateUpdatedHandle.IsValid())
	{
		Chaos::VisualDebugger::FChaosVDDataChannelsManager::Get().OnChannelStateChanged().Remove(DataChannelStateUpdatedHandle);
	}

#endif

	bIsInitialized = false;
}

void FChaosVDEngine::RestoreDataChannelsEnabledStateFromSave()
{
#if WITH_CHAOS_VISUAL_DEBUGGER

	UChaosVDMiscSettings* MiscSettings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDMiscSettings>();
	if (!MiscSettings)
	{
		return;
	}

	using namespace Chaos::VisualDebugger;
	FChaosVDDataChannelsManager::Get().EnumerateChannels([MiscSettings](const TSharedRef<FChaosVDOptionalDataChannel>& Channel)
	{
		if (bool* SavedEnabledState = MiscSettings->DataChannelEnabledState.Find(Channel->GetId().ToString()))
		{
			Channel->SetChannelEnabled(*SavedEnabledState);
		}
		return true;
	});

	DataChannelStateUpdatedHandle = FChaosVDDataChannelsManager::Get().OnChannelStateChanged().AddSP(this, &FChaosVDEngine::UpdateSavedDataChannelsEnabledState);

#endif
}

void FChaosVDEngine::UpdateSavedDataChannelsEnabledState(TWeakPtr<Chaos::VisualDebugger::FChaosVDOptionalDataChannel> DataChannelChanged)
{
#if WITH_CHAOS_VISUAL_DEBUGGER

	UChaosVDMiscSettings* MiscSettings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDMiscSettings>();
	if (!MiscSettings)
	{
		return;
	}

	if (TSharedPtr<Chaos::VisualDebugger::FChaosVDOptionalDataChannel> DataChannelPtr = DataChannelChanged.Pin())
	{
		MiscSettings->DataChannelEnabledState.FindOrAdd(DataChannelPtr->GetId().ToString()) = DataChannelPtr->IsChannelEnabled();
	}

	MiscSettings->SaveConfig();

#endif
}

void FChaosVDEngine::UpdateRecentFilesList(const FString& InFilename)
{
	UChaosVDMiscSettings* MiscSettings = FChaosVDSettingsManager::Get().GetSettingsObject<UChaosVDMiscSettings>();
	if (!MiscSettings)
	{
		return;
	}

	FDateTime CurrentTime = FDateTime::UtcNow();
	if (FChaosVDRecentFile* RecentProject = MiscSettings->RecentFiles.FindByKey(InFilename))
	{
		RecentProject->LastOpenTime = CurrentTime;
	}
	else
	{
		FChaosVDRecentFile RecentFileEntry(InFilename, CurrentTime);
		MiscSettings->RecentFiles.Emplace(RecentFileEntry);
	}
	
	MiscSettings->RecentFiles.Sort(FChaosVDRecentFile::FRecentFilesSortPredicate());

	if (MiscSettings->RecentFiles.Num() > MiscSettings->MaxRecentFilesNum)
	{
		MiscSettings->RecentFiles.SetNum(MiscSettings->MaxRecentFilesNum);
	}

	MiscSettings->SaveConfig();
}

bool FChaosVDEngine::HasAnyLiveSessionActive() const
{
	return PlaybackController && PlaybackController->IsPlayingLiveSession();
}

void FChaosVDEngine::LoadRecording(const FString& FilePath, EChaosVDLoadRecordedDataMode LoadingMode)
{
	FChaosVDTraceSessionDescriptor NewSessionFromFileDescriptor;

	if (LoadingMode == EChaosVDLoadRecordedDataMode::MultiSource && !CurrentSessionDescriptors.IsEmpty())
	{
		TSharedPtr<FChaosVDRecording> ExistingRecordingInstance = nullptr;
		if (const TSharedPtr<const TraceServices::IAnalysisSession> TraceSession = FChaosVDModule::Get().GetTraceManager()->GetSession(CurrentSessionDescriptors[0].SessionName))
		{
			if (const FChaosVDTraceProvider* ChaosVDProvider = TraceSession->ReadProvider<FChaosVDTraceProvider>(FChaosVDTraceProvider::ProviderName))
			{
				ExistingRecordingInstance = ChaosVDProvider->GetRecordingForSession();
			}
		}

		NewSessionFromFileDescriptor.SessionName = FChaosVDModule::Get().GetTraceManager()->LoadTraceFile(FilePath, ExistingRecordingInstance);
	}
	else
	{
		NewSessionFromFileDescriptor.SessionName = FChaosVDModule::Get().GetTraceManager()->LoadTraceFile(FilePath);
	}
	
	NewSessionFromFileDescriptor.bIsLiveSession = false;

	if (NewSessionFromFileDescriptor.IsValid())
	{
		UpdateRecentFilesList(FilePath);
		OpenSession(NewSessionFromFileDescriptor, LoadingMode);
	}
}

bool FChaosVDEngine::ConnectToLiveSession(uint32 SessionID, const FString& InSessionAddress, EChaosVDLoadRecordedDataMode LoadingMode)
{
	FChaosVDTraceSessionDescriptor NewSessionFromFileDescriptor;

	NewSessionFromFileDescriptor.bIsLiveSession = true;
	
	TSharedPtr<FChaosVDRecording> ExistingRecordingInstance = nullptr;
	if (LoadingMode == EChaosVDLoadRecordedDataMode::MultiSource && PlaybackController)
	{
		ExistingRecordingInstance = PlaybackController->GetCurrentRecording().Pin();
	}

	NewSessionFromFileDescriptor.SessionName = FChaosVDModule::Get().GetTraceManager()->ConnectToLiveSession(InSessionAddress, SessionID, ExistingRecordingInstance);

	bool bSuccess = false;

	if (NewSessionFromFileDescriptor.IsValid())
	{
		OpenSession(NewSessionFromFileDescriptor, LoadingMode);
		bSuccess = true;
	}

	return bSuccess;
}

void FChaosVDEngine::OpenSession(const FChaosVDTraceSessionDescriptor& SessionDescriptor, EChaosVDLoadRecordedDataMode LoadingMode)
{
	if (LoadingMode == EChaosVDLoadRecordedDataMode::SingleSource)
	{
		CloseActiveTraceSessions();
	}

	CurrentSessionDescriptors.Emplace(SessionDescriptor);

	if (CurrentSessionDescriptors.Num() <= 1)
	{
		PlaybackController->LoadChaosVDRecordingFromTraceSession(SessionDescriptor);
	}

	OnSessionOpened().Broadcast(SessionDescriptor);
}

bool FChaosVDEngine::Tick(float DeltaTime)
{
	return true;
}
