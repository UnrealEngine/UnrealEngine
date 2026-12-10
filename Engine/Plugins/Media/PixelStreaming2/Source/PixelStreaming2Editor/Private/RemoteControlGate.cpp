// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RemoteControlGate.h"

#include "CoreGlobals.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IPixelStreaming2InputHandler.h"
#include "IPixelStreaming2Streamer.h"
#include "Logging.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopeLock.h"
#include "PixelStreaming2Delegates.h"
#include "UtilsAsync.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "PixelStreaming2RemoteControlGate"

namespace UE::EditorPixelStreaming2
{
	namespace RemoteControlGate
	{
		// Saved to the user's per-project settings, not the project settings that are usually checked in.
		static const TCHAR* ConfigSection = TEXT("PixelStreaming2.Editor");
		static const TCHAR* AlwaysAllowConfigKey = TEXT("bAlwaysAllowRemoteControl");

		static TSharedPtr<FRemoteControlGate> Instance;
	} // namespace RemoteControlGate

	FRemoteControlGate& FRemoteControlGate::Get()
	{
		if (!RemoteControlGate::Instance)
		{
			RemoteControlGate::Instance = Create();
		}
		return *RemoteControlGate::Instance;
	}

	void FRemoteControlGate::Shutdown()
	{
		RemoteControlGate::Instance.Reset();
	}

	TSharedRef<FRemoteControlGate> FRemoteControlGate::Create()
	{
		TSharedRef<FRemoteControlGate> Gate = MakeShareable(new FRemoteControlGate());

		bool bAlwaysAllowConfig = false;
		GConfig->GetBool(RemoteControlGate::ConfigSection, RemoteControlGate::AlwaysAllowConfigKey, bAlwaysAllowConfig, GEditorPerProjectIni);
		Gate->bAlwaysAllow = bAlwaysAllowConfig;

		if (UPixelStreaming2Delegates* Delegates = UPixelStreaming2Delegates::Get())
		{
			Gate->ClosedConnectionHandle = Delegates->OnClosedConnectionNative.AddSP(Gate, &FRemoteControlGate::OnClosedConnection);
			Gate->DataTrackClosedHandle = Delegates->OnDataTrackClosedNative.AddSP(Gate, &FRemoteControlGate::OnClosedConnection);
		}

		return Gate;
	}

	FRemoteControlGate::~FRemoteControlGate()
	{
		if (UPixelStreaming2Delegates* Delegates = UPixelStreaming2Delegates::Get())
		{
			Delegates->OnClosedConnectionNative.Remove(ClosedConnectionHandle);
			Delegates->OnDataTrackClosedNative.Remove(DataTrackClosedHandle);
		}

		for (const TPair<FPlayerKey, TWeakPtr<SNotificationItem>>& Prompt : Prompts)
		{
			if (TSharedPtr<SNotificationItem> Item = Prompt.Value.Pin())
			{
				Item->ExpireAndFadeout();
			}
		}
	}

	void FRemoteControlGate::Install(const TSharedPtr<IPixelStreaming2Streamer>& Streamer)
	{
		TSharedPtr<IPixelStreaming2InputHandler> InputHandler = Streamer ? Streamer->GetInputHandler().Pin() : nullptr;
		if (!InputHandler)
		{
			return;
		}

		InputHandler->SetInputAllowedCheck([WeakThis = AsWeak(), WeakStreamer = TWeakPtr<IPixelStreaming2Streamer>(Streamer), StreamerId = Streamer->GetId()](FString PlayerId) {
			TSharedPtr<FRemoteControlGate> This = WeakThis.Pin();
			return This && This->IsInputAllowed(WeakStreamer, FPlayerKey(StreamerId, MoveTemp(PlayerId)));
		});
	}

	bool FRemoteControlGate::IsAlwaysAllowEnabled() const
	{
		return bAlwaysAllow;
	}

	bool FRemoteControlGate::SetAlwaysAllowEnabled(bool bEnabled)
	{
		if (bEnabled == bAlwaysAllow)
		{
			return false;
		}

		if (bEnabled)
		{
			const FText Message = LOCTEXT("AlwaysAllowWarning",
				"Any player that connects to an editor stream will be able to control this editor without asking.\n\n"
				"A player in control has full access to the editor and this machine, including console commands and scripts. "
				"Only enable this when every client that can reach the signalling server is trusted.\n\n"
				"Always allow remote control?");
			if (FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, Message, LOCTEXT("AlwaysAllowWarningTitle", "Always Allow Remote Control")) != EAppReturnType::Yes)
			{
				return false;
			}
		}

		bAlwaysAllow = bEnabled;
		GConfig->SetBool(RemoteControlGate::ConfigSection, RemoteControlGate::AlwaysAllowConfigKey, bEnabled, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);

		if (bEnabled)
		{
			{
				FScopeLock Lock(&PlayerStatesLock);
				for (TPair<FPlayerKey, EPlayerState>& PlayerState : PlayerStates)
				{
					if (PlayerState.Value == EPlayerState::Pending)
					{
						PlayerState.Value = EPlayerState::Allowed;
					}
				}
			}

			TArray<FPlayerKey> PromptKeys;
			Prompts.GetKeys(PromptKeys);
			for (const FPlayerKey& Key : PromptKeys)
			{
				DismissPrompt(Key, true);
			}
		}

		return true;
	}

	bool FRemoteControlGate::IsInputAllowed(const TWeakPtr<IPixelStreaming2Streamer>& WeakStreamer, const FPlayerKey& Key)
	{
		{
			FScopeLock Lock(&PlayerStatesLock);
			if (const EPlayerState* State = PlayerStates.Find(Key))
			{
				return *State == EPlayerState::Allowed;
			}
		}

		// Input queued before a disconnect can be processed after the close callback, so never recreate state for a player that has gone.
		TSharedPtr<IPixelStreaming2Streamer> Streamer = WeakStreamer.Pin();
		if (!Streamer || !Streamer->GetConnectedPlayers().Contains(Key.Get<1>()))
		{
			return false;
		}

		{
			FScopeLock Lock(&PlayerStatesLock);
			if (const EPlayerState* State = PlayerStates.Find(Key))
			{
				return *State == EPlayerState::Allowed;
			}

			// Recorded so that disabling Always Allow later doesn't cut off input mid-press.
			if (bAlwaysAllow)
			{
				PlayerStates.Add(Key, EPlayerState::Allowed);
				return true;
			}
			PlayerStates.Add(Key, EPlayerState::Pending);
		}

		UE_LOGF(LogPixelStreaming2Editor, Warning, "Player %ls is requesting control of stream %ls. Its input is ignored until it is allowed in the editor.", *Key.Get<1>(), *Key.Get<0>());

		UE::PixelStreaming2::DoOnGameThread([WeakThis = AsWeak(), WeakStreamer, Key]() {
			if (TSharedPtr<FRemoteControlGate> This = WeakThis.Pin())
			{
				This->ShowPrompt(WeakStreamer, Key);
			}
		});
		return false;
	}

	void FRemoteControlGate::ShowPrompt(const TWeakPtr<IPixelStreaming2Streamer>& WeakStreamer, const FPlayerKey& Key)
	{
		{
			// Always Allow may have been enabled before this ran.
			FScopeLock Lock(&PlayerStatesLock);
			const EPlayerState* State = PlayerStates.Find(Key);
			if (!State || *State != EPlayerState::Pending)
			{
				return;
			}
		}

		// The player may have disconnected while this was queued for the game thread.
		TSharedPtr<IPixelStreaming2Streamer> Streamer = WeakStreamer.Pin();
		if (!Streamer || !Streamer->GetConnectedPlayers().Contains(Key.Get<1>()))
		{
			FScopeLock Lock(&PlayerStatesLock);
			PlayerStates.Remove(Key);
			return;
		}

		if (!FSlateNotificationManager::Get().AreNotificationsAllowed())
		{
			UE_LOGF(LogPixelStreaming2Editor, Warning, "Could not show the remote control prompt for player %ls because notifications are disabled. Enable Always Allow Remote Control to let players control the editor without a prompt.", *Key.Get<1>());
			return;
		}

		FNotificationInfo Info(FText::Format(LOCTEXT("RemoteControlRequest", "Pixel Streaming: {0} is requesting control of the editor"), FText::FromString(Key.Get<1>())));
		Info.SubText = LOCTEXT("RemoteControlRequestSubText", "A player in control has full access to the editor, including console commands and scripts. Only allow players you trust.");
		Info.bFireAndForget = false;
		Info.ButtonDetails.Emplace(
			LOCTEXT("RemoteControlAllow", "Allow"),
			LOCTEXT("RemoteControlAllowToolTip", "Let this player control the editor until it disconnects."),
			FSimpleDelegate::CreateSP(this, &FRemoteControlGate::ResolvePrompt, WeakStreamer, Key, EPlayerState::Allowed));
		Info.ButtonDetails.Emplace(
			LOCTEXT("RemoteControlDeny", "Deny"),
			LOCTEXT("RemoteControlDenyToolTip", "Ignore this player's input and disconnect it. Players relayed through an SFU stay connected but are ignored."),
			FSimpleDelegate::CreateSP(this, &FRemoteControlGate::ResolvePrompt, WeakStreamer, Key, EPlayerState::Denied));
		Info.ButtonDetails.Emplace(
			LOCTEXT("RemoteControlAlwaysAllow", "Always Allow"),
			LOCTEXT("RemoteControlAlwaysAllowToolTip", "Let every player control editor streams without asking. This could be dangerous: anyone who can reach the stream gets full access to this editor."),
			FSimpleDelegate::CreateSP(this, &FRemoteControlGate::OnAlwaysAllowClicked, WeakStreamer, Key));

		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(SNotificationItem::CS_Pending);
			Prompts.Add(Key, Item);
		}
	}

	void FRemoteControlGate::ResolvePrompt(TWeakPtr<IPixelStreaming2Streamer> WeakStreamer, FPlayerKey Key, EPlayerState NewState)
	{
		{
			FScopeLock Lock(&PlayerStatesLock);
			EPlayerState* State = PlayerStates.Find(Key);
			if (!State)
			{
				return;
			}
			*State = NewState;
		}

		DismissPrompt(Key, NewState == EPlayerState::Allowed);

		if (NewState == EPlayerState::Denied)
		{
			if (TSharedPtr<IPixelStreaming2Streamer> Streamer = WeakStreamer.Pin())
			{
				Streamer->KickPlayer(Key.Get<1>());
			}
		}
	}

	void FRemoteControlGate::OnAlwaysAllowClicked(TWeakPtr<IPixelStreaming2Streamer> WeakStreamer, FPlayerKey Key)
	{
		if (SetAlwaysAllowEnabled(true))
		{
			ResolvePrompt(MoveTemp(WeakStreamer), MoveTemp(Key), EPlayerState::Allowed);
		}
	}

	void FRemoteControlGate::DismissPrompt(const FPlayerKey& Key, bool bAllowed)
	{
		TWeakPtr<SNotificationItem> WeakItem;
		if (Prompts.RemoveAndCopyValue(Key, WeakItem))
		{
			if (TSharedPtr<SNotificationItem> Item = WeakItem.Pin())
			{
				Item->SetCompletionState(bAllowed ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
				Item->ExpireAndFadeout();
			}
		}
	}

	void FRemoteControlGate::OnClosedConnection(FString StreamerId, FString PlayerId)
	{
		const FPlayerKey Key(MoveTemp(StreamerId), MoveTemp(PlayerId));
		{
			FScopeLock Lock(&PlayerStatesLock);
			PlayerStates.Remove(Key);
		}
		DismissPrompt(Key, false);
	}
} // namespace UE::EditorPixelStreaming2

#undef LOCTEXT_NAMESPACE
