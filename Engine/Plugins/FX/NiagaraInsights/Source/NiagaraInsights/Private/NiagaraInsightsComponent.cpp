// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraInsightsComponent.h"
#include "Widgets/SNiagaraInsightsView.h"

#include "Framework/Docking/TabManager.h"
#include "Framework/Docking/WorkspaceItem.h"
#include "HAL/IConsoleManager.h"
#include "Insights/IUnrealInsightsModule.h"
#include "Internationalization/Text.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "NiagaraInsightsComponent"

namespace UE::NiagaraInsights
{

const FName FNiagaraInsightsTabs::NiagaraInsightsTabId("NiagaraInsights");

void FNiagaraInsightsComponent::Initialize(IUnrealInsightsModule& InsightsModule)
{
}

void FNiagaraInsightsComponent::Shutdown()
{
}

void FNiagaraInsightsComponent::RegisterMajorTabs(IUnrealInsightsModule& InsightsModule)
{
	IConsoleVariable* CVarEnableUEFNMode = IConsoleManager::Get().FindConsoleVariable(TEXT("Insights.EnableUEFNMode"));
	if (CVarEnableUEFNMode != nullptr && CVarEnableUEFNMode->GetBool())
	{
		return;
	}

	const FInsightsMajorTabConfig& Config = InsightsModule.FindMajorTabConfig(FNiagaraInsightsTabs::NiagaraInsightsTabId);
	if (!Config.bIsAvailable)
	{
		return;
	}

	FTabSpawnerEntry& TabSpawnerEntry = FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		FNiagaraInsightsTabs::NiagaraInsightsTabId,
		FOnSpawnTab::CreateRaw(this, &FNiagaraInsightsComponent::SpawnTab_NiagaraInsights))
		.SetDisplayName(Config.TabLabel.Get(LOCTEXT("NiagaraInsights_TabLabel", "Niagara Insights")))
		.SetTooltipText(Config.TabTooltip.Get(LOCTEXT("NiagaraInsights_TabTooltip", "Open the Niagara Insights tab.")));

	// TraceInsights keeps the Insights Tools group private, so it can only be found by display name. Matching the
	// group's own text rather than a literal keeps the lookup working in cultures where that string is translated.
	const FText InsightsToolsGroupName = NSLOCTEXT("InsightsMenuTools", "InsightTools", "Insights Tools");
	const TSharedRef<FWorkspaceItem>* FoundWorkspace = FGlobalTabmanager::Get()->GetLocalWorkspaceMenuRoot()->GetChildItems().FindByPredicate(
		[&InsightsToolsGroupName](const TSharedRef<FWorkspaceItem>& WorkspaceItem)
		{
			return WorkspaceItem->GetDisplayName().EqualTo(InsightsToolsGroupName);
		});
	if (FoundWorkspace != nullptr)
	{
		TabSpawnerEntry.SetGroup(*FoundWorkspace);
	}
}

void FNiagaraInsightsComponent::UnregisterMajorTabs()
{
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(FNiagaraInsightsTabs::NiagaraInsightsTabId);
}

TSharedRef<SDockTab> FNiagaraInsightsComponent::SpawnTab_NiagaraInsights(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.ShouldAutosize(false)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SNiagaraInsightsView)
		];
}

} // namespace UE::NiagaraInsights

#undef LOCTEXT_NAMESPACE
