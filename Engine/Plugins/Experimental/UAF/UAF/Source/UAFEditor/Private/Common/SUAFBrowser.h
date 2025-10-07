// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Workspace
{
	class IWorkspaceEditor;
}	// end namespace UE::Workspace

namespace UE::UAF::Editor
{

/** 
 * Experimental. Widget for searching for UAF related assets
 * 
 * Note: The layout & implementation of this widget may change drastically in future revisions.
 * Please consider widget implementation details as placeholder for now.
 */
class SUAFBrowser : public SCompoundWidget
{

public:

	SLATE_BEGIN_ARGS(SUAFBrowser)
	{}

	SLATE_END_ARGS()

public:

	void Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp, ETabState::Type InTabState);

private:

	/** Callback for when swap hotkey is pressed. Chnages hotkey behavior in project settings & hides all drawers. */
	FReply SwapHotkeyButtonClicked();

	/** Callback for when dock to drawer button is pressed. Hides all drawers and invokes docked browser tab. */
	FReply DockDrawerButtonClicked();

private:

	/** App Hosting this Browser, to query settings against */
	TWeakPtr<UE::Workspace::IWorkspaceEditor> WeakHostingApp = nullptr;

	/** Current Tab host type, so we can resturucture layout based on how this tab is being hosted (Sidebar / statusbar / etc). */
	ETabState::Type TabState = ETabState::ClosedTab;
};

} // namespace UE::UAF::Editor