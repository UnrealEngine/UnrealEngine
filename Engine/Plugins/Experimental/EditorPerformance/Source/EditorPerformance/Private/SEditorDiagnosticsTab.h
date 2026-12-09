// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorPerformanceModule.h"
#include "Framework/Commands/Commands.h"
#include "Widgets/Docking/SDockTab.h"

class FUICommandInfo;
class FVerticalToolBarBuilder;
class SBorder;
class SWidget;

class FEditorDiagnosticsCommands : public TCommands<FEditorDiagnosticsCommands>
{
public:
	FEditorDiagnosticsCommands();

	// TCommand<> interface
	virtual void RegisterCommands() override;
	// End of TCommand<> interface

public:
	TSharedPtr<FUICommandInfo> SetShowActivityMonitor;
	TSharedPtr<FUICommandInfo> SetShowStalls;
	TSharedPtr<FUICommandInfo> SetShowCrashes;
	TSharedPtr<FUICommandInfo> SetShowSystemConfig;
};

class SEditorDiagnosticsTab : public SDockTab
{
public:
	void Construct(const FArguments& InArgs);

	void ShowPage(EEditorDiagnosticsPage Page);

protected:
	TSharedRef<SWidget> CreateToolBar();

	TSharedRef<SWidget> CreateActivityMonitorPanel();
	TSharedRef<SWidget> CreateStallLogPanel();
	TSharedRef<SWidget> CreateCrashesLogPanel();
	TSharedRef<SWidget> CreateSystemConfigPanel();

	void SetShowActivityMonitor();
	void SetShowStalls();
	void SetShowCrashes();
	void SetShowSystemConfig();

	void UpdateSelectedToolBarIndex();

private:
	TWeakPtr<SBorder> ContentBorder;
	TWeakPtr<FUICommandInfo> SelectedCommand;

	TSharedPtr<FVerticalToolBarBuilder> ToolBarBuilder;

	/** Toolbar commands in button-add order, so the selected command maps to its toolbar index. */
	TArray<TWeakPtr<FUICommandInfo>> ToolBarCommands;
};
