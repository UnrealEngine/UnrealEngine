// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioInsightsPlotManager.h"

namespace UE::Audio::Insights
{
	void FAudioInsightsPlotManager::RequestSetPlotEnabled(const uint32 WaveInstancePlayOrder, const bool bEnabled)
	{
		OnSetPlotEnabledRequested.Broadcast(WaveInstancePlayOrder, bEnabled);
	}

	void FAudioInsightsPlotManager::RequestSetFilteredPlots(const TSet<uint32>& WaveInstancePlayOrders)
	{
		OnSetFilteredPlotsRequested.Broadcast(WaveInstancePlayOrders);
	}

	void FAudioInsightsPlotManager::RequestClearAllPlots()
	{
		OnClearAllPlotsRequested.Broadcast();
	}

	void FAudioInsightsPlotManager::ResetPlotByText()
	{
		OnResetPlotByText.Broadcast();
	}

	void FAudioInsightsPlotManager::SetActivePlots(TMap<uint32, FLinearColor>&& InActivePlotColors)
	{
		ActivePlotColors = MoveTemp(InActivePlotColors);
	}

	bool FAudioInsightsPlotManager::IsPlotActive(const uint32 WaveInstancePlayOrder) const
	{
		return ActivePlotColors.Contains(WaveInstancePlayOrder);
	}

	bool FAudioInsightsPlotManager::GetPlotColor(const uint32 WaveInstancePlayOrder, FLinearColor& OutColor) const
	{
		const FLinearColor* const Color = ActivePlotColors.Find(WaveInstancePlayOrder);
		if (Color != nullptr)
		{
			OutColor = *Color;
			return true;
		}

		return false;
	}
} // namespace UE::Audio::Insights
