// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class FSpawnTabArgs;
class SDockTab;
class SWidgetSwitcher;

/**
 * Top-level "Search in Niagara" nomad tab. Hosts two sub-panels: the material-parameter binding
 * audit and the global text find. Both panels share FNiagaraAssetSearchTask for streaming loads.
 */
class SNiagaraSearchTool : public SCompoundWidget
{
public:
	static const FName TabName;

	SLATE_BEGIN_ARGS(SNiagaraSearchTool) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static void RegisterTabSpawner();
	static void UnregisterTabSpawner();
	static TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args);

private:
	void SetActivePanel(int32 NewIndex);
	int32 GetActivePanelIndex() const { return ActivePanelIndex; }
	ECheckBoxState GetPanelToggleState(int32 PanelIndex) const;
	void OnPanelToggleChanged(ECheckBoxState NewState, int32 PanelIndex);

	int32 ActivePanelIndex = 0;
	TSharedPtr<SWidgetSwitcher> Switcher;
};
