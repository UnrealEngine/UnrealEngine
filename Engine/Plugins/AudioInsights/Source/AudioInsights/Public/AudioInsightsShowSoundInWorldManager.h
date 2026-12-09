// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "Math/Color.h"

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	// Bridges show in world requests originating outside the Sounds dashboard (e.g. the Signal Flow graph)
	// to the Sounds dashboard, which owns the show in world state and drives the in-world visualization.
	// Sound sources are identified by their WaveInstancePlayOrder.
	class FAudioInsightsShowSoundInWorldManager final
	{
	public:
		// Requests issued by external views (fulfilled by the Sounds dashboard, which listens to the delegates below).
		UE_API void RequestSetShowSoundInWorldEnabled(const uint32 InWaveInstancePlayOrder, const bool bInEnabled);
		UE_API void RequestSetFilteredShowSoundInWorld(const TSet<uint32>& InWaveInstancePlayOrders);
		UE_API void RequestClearAllShowSoundInWorld();
		UE_API void ResetShowSoundInWorldByText();

		// Requests showing the sound in world and focusing the camera on it: the level viewport in editor, the traced game's debug camera in standalone.
		UE_API void RequestShowAndFocusInWorld(const uint32 InWaveInstancePlayOrder);

		// Published by the Sounds dashboard after every show in world change so other views (e.g. Signal Flow node buttons)
		// can reflect the current show in world state and tint themselves with each sound source's entry color.
		UE_API void SetActiveShowSoundInWorld(TMap<uint32, FLinearColor>&& InActiveShowSoundInWorldColors);
		UE_API bool IsShowSoundInWorldActive(const uint32 InWaveInstancePlayOrder) const;
		UE_API bool GetShowSoundInWorldColor(const uint32 InWaveInstancePlayOrder, FLinearColor& OutColor) const;

		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSetShowSoundInWorldEnabledRequested, const uint32 /*WaveInstancePlayOrder*/, const bool /*bEnabled*/);
		FOnSetShowSoundInWorldEnabledRequested OnSetShowSoundInWorldEnabledRequested;

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSetFilteredShowSoundInWorldRequested, const TSet<uint32>& /*WaveInstancePlayOrders*/);
		FOnSetFilteredShowSoundInWorldRequested OnSetFilteredShowSoundInWorldRequested;

		DECLARE_MULTICAST_DELEGATE(FOnClearAllShowSoundInWorldRequested);
		FOnClearAllShowSoundInWorldRequested OnClearAllShowSoundInWorldRequested;

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnShowAndFocusInWorldRequested, const uint32 /*WaveInstancePlayOrder*/);
		FOnShowAndFocusInWorldRequested OnShowAndFocusInWorldRequested;

		DECLARE_MULTICAST_DELEGATE(FOnResetShowSoundInWorldByText);
		FOnResetShowSoundInWorldByText OnResetShowSoundInWorldByText;

	private:
		TMap<uint32, FLinearColor> ActiveShowSoundInWorldColors;
	};
} // namespace UE::Audio::Insights

#undef UE_API
