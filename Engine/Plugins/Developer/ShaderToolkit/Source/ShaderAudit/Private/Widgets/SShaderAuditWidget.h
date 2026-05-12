// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

struct FShaderAuditSession;
class FTabManager;
class SDockTab;

/** Simple multicast event for "sessions changed" notification. */
DECLARE_MULTICAST_DELEGATE(FOnSessionsChanged);


/**
 * Top-level widget for the Shader Audit tab/window.
 * Hosts a local FTabManager for document tabs (session views, diffs).
 * Works in both the editor plugin and the standalone ShaderAuditViewer.
 */
class SShaderAuditWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SShaderAuditWidget) {}
		/** Optional: subscribe to this delegate to auto-refresh when sessions change. */
		SLATE_ARGUMENT(TSharedPtr<FOnSessionsChanged>, OnSessionsChangedEvent)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SShaderAuditWidget() override;

	/** Spawn a session inspect tab (deduplicates by full SHK path). */
	void SpawnSessionTab(TSharedPtr<FShaderAuditSession> Session);

	/** Spawn a diff tab comparing two sessions. */
	void SpawnDiffTab(TSharedPtr<FShaderAuditSession> SessionA, TSharedPtr<FShaderAuditSession> SessionB);

	/** Show a popup to pick two sessions and diff them. */
	void ShowDiffPicker();

	/** Show (or focus) the embedded SHK browser tab. */
	void ShowBrowserTab();

private:
	TSharedPtr<FOnSessionsChanged> SessionsChangedEvent;
	FDelegateHandle SessionsChangedHandle;
	TSharedPtr<FTabManager> TabManager;
	TSharedPtr<SDockTab> HostTab;

	// Track open session tabs to avoid duplicates (key = SessionId)
	TMap<int32, TWeakPtr<SDockTab>> OpenSessionTabs;

	// Browser tab
	TWeakPtr<SDockTab> BrowserTab;
	void SpawnBrowserTab();


	void HandleSessionsChanged();
};
