// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"

#include <atomic>

class IPixelStreaming2Streamer;
class SNotificationItem;

namespace UE::EditorPixelStreaming2
{
	/**
	 * Drops input from players of editor-hosted streams until the local user allows them. A player in control has the
	 * same access as the local user, including console commands and scripts, so this cannot be filtered per input.
	 */
	class FRemoteControlGate : public TSharedFromThis<FRemoteControlGate>
	{
	public:
		/** Returns the gate, creating it on first use. */
		static FRemoteControlGate& Get();

		/** Destroys the gate. Call while the engine is still running, since destruction unbinds delegates and closes prompts. */
		static void Shutdown();

		~FRemoteControlGate();

		/** Holds back input on the streamer's current input handler until each player is allowed. */
		void Install(const TSharedPtr<IPixelStreaming2Streamer>& Streamer);

		bool IsAlwaysAllowEnabled() const;

		/** Enabling asks the local user to confirm first. Disabling keeps players already allowed. Returns true if the setting changed. */
		bool SetAlwaysAllowEnabled(bool bEnabled);

	private:
		enum class EPlayerState : uint8
		{
			Pending,
			Allowed,
			Denied
		};

		// Streamer id, player id
		using FPlayerKey = TTuple<FString, FString>;

		FRemoteControlGate() = default;

		[[nodiscard]] static TSharedRef<FRemoteControlGate> Create();

		bool IsInputAllowed(const TWeakPtr<IPixelStreaming2Streamer>& WeakStreamer, const FPlayerKey& Key);
		void ShowPrompt(const TWeakPtr<IPixelStreaming2Streamer>& WeakStreamer, const FPlayerKey& Key);
		void ResolvePrompt(TWeakPtr<IPixelStreaming2Streamer> WeakStreamer, FPlayerKey Key, EPlayerState NewState);
		void OnAlwaysAllowClicked(TWeakPtr<IPixelStreaming2Streamer> WeakStreamer, FPlayerKey Key);
		void DismissPrompt(const FPlayerKey& Key, bool bAllowed);
		void OnClosedConnection(FString StreamerId, FString PlayerId);

		// Input handlers query player states from their Tick, which may not be on the game thread.
		mutable FCriticalSection PlayerStatesLock;
		TMap<FPlayerKey, EPlayerState> PlayerStates;

		// Game thread only
		TMap<FPlayerKey, TWeakPtr<SNotificationItem>> Prompts;

		std::atomic<bool> bAlwaysAllow = false;
		FDelegateHandle ClosedConnectionHandle;
		// SFU-relayed players only report their data track closing.
		FDelegateHandle DataTrackClosedHandle;
	};
} // namespace UE::EditorPixelStreaming2
