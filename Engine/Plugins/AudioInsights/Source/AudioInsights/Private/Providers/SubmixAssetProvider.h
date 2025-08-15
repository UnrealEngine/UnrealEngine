// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Providers/AssetProvider.h"

class USoundSubmix;
struct FAssetData;

namespace UE::Audio::Insights
{
	struct FSubmixDashboardEntry;

	class FSubmixAssetProvider : public TAssetProvider<USoundSubmix, FSubmixDashboardEntry>
	{
	protected:
		virtual uint32 GetAssetId(const TSharedPtr<FSubmixDashboardEntry>& InEntry) const override;
		virtual void InitAssetEntry(TSharedPtr<FSubmixDashboardEntry>& InEntry, const FAssetData& InAssetData) override;
	};
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
