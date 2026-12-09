// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Insights/IUnrealInsightsModule.h"

namespace UE::NiagaraInsights
{

/** Tab IDs owned by the Niagara Insights plugin. */
struct FNiagaraInsightsTabs
{
	static const FName NiagaraInsightsTabId;
};

/** Adds the Niagara Insights major tab to the Insights Tools menu group. */
class FNiagaraInsightsComponent : public IInsightsComponent
{
public:
	//~ Begin IInsightsComponent interface
	virtual void Initialize(IUnrealInsightsModule& InsightsModule) override;
	virtual void Shutdown() override;
	virtual void RegisterMajorTabs(IUnrealInsightsModule& InsightsModule) override;
	virtual void UnregisterMajorTabs() override;
	//~ End IInsightsComponent interface

private:
	TSharedRef<SDockTab> SpawnTab_NiagaraInsights(const FSpawnTabArgs& Args);
};

} // namespace UE::NiagaraInsights
