// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioInsightsShowSoundInWorldManager.h"

namespace UE::Audio::Insights
{
	void FAudioInsightsShowSoundInWorldManager::RequestSetShowSoundInWorldEnabled(const uint32 InWaveInstancePlayOrder, const bool bInEnabled)
	{
		OnSetShowSoundInWorldEnabledRequested.Broadcast(InWaveInstancePlayOrder, bInEnabled);
	}

	void FAudioInsightsShowSoundInWorldManager::RequestSetFilteredShowSoundInWorld(const TSet<uint32>& InWaveInstancePlayOrders)
	{
		OnSetFilteredShowSoundInWorldRequested.Broadcast(InWaveInstancePlayOrders);
	}

	void FAudioInsightsShowSoundInWorldManager::RequestClearAllShowSoundInWorld()
	{
		OnClearAllShowSoundInWorldRequested.Broadcast();
	}

	void FAudioInsightsShowSoundInWorldManager::RequestShowAndFocusInWorld(const uint32 InWaveInstancePlayOrder)
	{
		OnShowAndFocusInWorldRequested.Broadcast(InWaveInstancePlayOrder);
	}

	void FAudioInsightsShowSoundInWorldManager::ResetShowSoundInWorldByText()
	{
		OnResetShowSoundInWorldByText.Broadcast();
	}

	void FAudioInsightsShowSoundInWorldManager::SetActiveShowSoundInWorld(TMap<uint32, FLinearColor>&& InActiveShowSoundInWorldColors)
	{
		ActiveShowSoundInWorldColors = MoveTemp(InActiveShowSoundInWorldColors);
	}

	bool FAudioInsightsShowSoundInWorldManager::IsShowSoundInWorldActive(const uint32 InWaveInstancePlayOrder) const
	{
		return ActiveShowSoundInWorldColors.Contains(InWaveInstancePlayOrder);
	}

	bool FAudioInsightsShowSoundInWorldManager::GetShowSoundInWorldColor(const uint32 InWaveInstancePlayOrder, FLinearColor& OutColor) const
	{
		const FLinearColor* const Color = ActiveShowSoundInWorldColors.Find(InWaveInstancePlayOrder);
		if (Color != nullptr)
		{
			OutColor = *Color;

			return true;
		}

		return false;
	}
} // namespace UE::Audio::Insights
