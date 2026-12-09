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
	// Bridges plot requests originating outside the Sounds dashboard (e.g. the Signal Flow graph)
	// to the Sounds dashboard, which owns the plot data and drives the shared Plots tab.
	// Sound sources are identified by their WaveInstancePlayOrder.
	class FAudioInsightsPlotManager final
	{
	public:
		// Requests issued by external views (fulfilled by the Sounds dashboard, which listens to the delegates below).
		UE_API void RequestSetPlotEnabled(const uint32 WaveInstancePlayOrder, const bool bEnabled);
		UE_API void RequestSetFilteredPlots(const TSet<uint32>& WaveInstancePlayOrders);
		UE_API void RequestClearAllPlots();
		UE_API void ResetPlotByText();

		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSetPlotEnabledRequested, const uint32 /*WaveInstancePlayOrder*/, const bool /*bEnabled*/);
		FOnSetPlotEnabledRequested OnSetPlotEnabledRequested;

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSetFilteredPlotsRequested, const TSet<uint32>& /*WaveInstancePlayOrders*/);
		FOnSetFilteredPlotsRequested OnSetFilteredPlotsRequested;

		DECLARE_MULTICAST_DELEGATE(FOnClearAllPlotsRequested);
		FOnClearAllPlotsRequested OnClearAllPlotsRequested;

		DECLARE_MULTICAST_DELEGATE(FOnResetPlotByText);
		FOnResetPlotByText OnResetPlotByText;

		// Published by the Sounds dashboard after every plot change so other views (e.g. Signal Flow
		// node buttons) can reflect the current plot state and tint themselves with each sound source's
		// plot line colour.
		UE_API void SetActivePlots(TMap<uint32, FLinearColor>&& InActivePlotColors);
		UE_API bool IsPlotActive(const uint32 WaveInstancePlayOrder) const;
		UE_API bool GetPlotColor(const uint32 WaveInstancePlayOrder, FLinearColor& OutColor) const;

	private:
		TMap<uint32, FLinearColor> ActivePlotColors;
	};
} // namespace UE::Audio::Insights

#undef UE_API
