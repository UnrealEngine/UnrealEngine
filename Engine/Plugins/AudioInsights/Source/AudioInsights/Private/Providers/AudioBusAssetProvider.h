// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Providers/AssetProvider.h"

class UAudioBus;
struct FAssetData;

namespace UE::Audio::Insights
{
	struct FAudioBusDashboardEntry;

	class FAudioBusAssetProvider : public TAssetProvider<UAudioBus, FAudioBusDashboardEntry>
	{
	protected:
		virtual uint32 GetAssetId(const TSharedPtr<FAudioBusDashboardEntry>& InEntry) const override;
		virtual void InitAssetEntry(TSharedPtr<FAudioBusDashboardEntry>& InEntry, const FAssetData& InAssetData) override;
	};
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
