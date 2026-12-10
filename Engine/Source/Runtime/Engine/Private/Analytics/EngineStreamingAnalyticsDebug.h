// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if !UE_BUILD_SHIPPING

#include "Analytics/EngineStreamingAnalytics.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"

class APlayerController;
class UCanvas;

namespace UE::Analytics::Streaming
{
	/**
	 * Debug only (Analytics.Streaming.Debug): on-screen hud with one line per streaming quality slot, showing whether it is currently above the bad wanting threshold plus the accrued time-in-bad.
	 *
	 * Reads the published slots rather than being pushed to from the sampler, so the hud reflects the live state every frame.
	 */
	class FStreamingQualityDebugHud
	{
	public:
		/**
		 * The hud owns its own registration, so it outlives the cvar callback that toggles it.
		 */
		static FStreamingQualityDebugHud& Get();

		/**
		 * Registers or unregisters the draw callback. Idempotent, game thread only.
		 */
		void SetEnabled(bool bEnabled);

	private:
		void Draw(UCanvas* Canvas, APlayerController* PlayerController);

		static const TCHAR* SlotDisplayName(EStreamingQualitySlot Slot);

		FDebugDrawerHandle DrawHandle;
	};
} // namespace UE::Analytics::Streaming

#endif // !UE_BUILD_SHIPPING
