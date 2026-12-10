// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "Internationalization/Text.h"
#include "SlateFwd.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API SLATEIMINGAME_API

class AGameModeBase;
class APlayerController;
class ASlateIMInGameNomadTab;
class FSlateIMInGameDockTab;
class FTabManager;
class SDockTab;
class SWidget;

struct FSlateIMInGameDockTabArgs
{
	/** Tab id, also the key the per-user settings are saved under. Defaults to the tab name the widget passes to Init(). */
	FName TabId;

	/** Default to the title and icon the widget passes to Init(). */
	FText DisplayName;
	FSlateIcon Icon;

	FText Tooltip;
};

/** Places dock tabs in its own tab manager instead of global nomad tabs. SlateIMInGameEditor uses the level editor. */
class ISlateIMInGameDockTabHost
{
public:
	virtual ~ISlateIMInGameDockTabHost() = default;

	/** Registers the tab's spawner (spawning with FSlateIMInGameDockTab::SpawnTab) and calls SetSpawnerTabManager. */
	virtual void RegisterDockTab(FSlateIMInGameDockTab& DockTab) = 0;
	virtual void UnregisterDockTab(FSlateIMInGameDockTab& DockTab) = 0;
};

/**
 * Dockable tab hosting an ASlateIMInGameNomadTab class, owned by the FSlateIMInGameWidgetModularFeature that opts into it.
 * Live widgets of that class draw into it instead of registering their own nomad tab.
 *
 * The tab is registered with the ISlateIMInGameDockTabHost when there is one (in the editor, a level editor panel with a
 * single remembered dock slot), otherwise as a global nomad tab.
 *
 * The feature is created at module startup, not when a widget starts: spawners that don't exist when the editor restores its layout
 * are skipped, which loses the slot. The tab shows a "start automatically when PIE starts" checkbox and a Start/Stop
 * button, then the content of the first live widget for the local player, or a placeholder.
 */
class FSlateIMInGameDockTab
{
public:
	/**
	 * InWidgetClass is spawned by the Start button and by auto-start, and its live instances draw into the tab.
	 * Returns null when there is no Slate UI (dedicated server, commandlets).
	 */
	static TUniquePtr<FSlateIMInGameDockTab> Create(const TSubclassOf<ASlateIMInGameNomadTab>& InWidgetClass, const FSlateIMInGameDockTabArgs& InArgs);

	/** Dock tab registered for the widget's class, if any. */
	static FSlateIMInGameDockTab* FindForWidget(const ASlateIMInGameNomadTab& Widget);

	/** Moves every dock tab, existing and future, to the host. Null puts them back in global nomad tabs. */
	static UE_API void SetHost(ISlateIMInGameDockTabHost* InHost);

	~FSlateIMInGameDockTab();

	UE_NONCOPYABLE(FSlateIMInGameDockTab);

	/** True while the dock tab exists (opened from the menu, restored from layout, or opened by a widget starting). */
	bool IsTabOpen() const;

	/** Called by the widget when it starts drawing for a local player. Opens the tab if it is closed. */
	void RegisterLiveWidget(ASlateIMInGameNomadTab& Widget);

	/** Called by the widget when it stops. The tab stays open and falls back to the placeholder. */
	void UnregisterLiveWidget(ASlateIMInGameNomadTab& Widget);

	const FSlateIMInGameDockTabArgs& GetArgs() const { return Args; }

	/** Creates the tab. Called by the spawner registered on the tab manager. */
	UE_API TSharedRef<SDockTab> SpawnTab(const ETabRole Role);

	/** Tab manager the spawner is registered on. Programmatic opens invoke the tab there so it restores the same slot as the menu. */
	UE_API void SetSpawnerTabManager(const TSharedPtr<FTabManager>& InTabManager);

private:
	FSlateIMInGameDockTab(const TSubclassOf<ASlateIMInGameNomadTab>& InWidgetClass, const FSlateIMInGameDockTabArgs& InArgs);

	void RegisterNomadTabSpawner();
	void UnregisterNomadTabSpawner();

#if WITH_EDITOR
	/** Auto-starts the widget for a player joining a PIE session, but only while the tab is open. */
	void HandleGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);
#endif // WITH_EDITOR

	void Tick(const float DeltaTime);
	void DrawControls(APlayerController* const LocalPlayer);
	void DrawPlaceholder(const bool bHasPlayer) const;
	void OpenTab();
	void HandleTabClosed();

	/** Starts the widget for the local player when none is live, otherwise stops them. */
	void ToggleWidget(APlayerController& LocalPlayer);
	void StartWidget(APlayerController& LocalPlayer);
	void StopAllLiveWidgets();

	/** A widget class that doesn't replicate is spawned by the local player itself, on clients too. */
	bool IsWidgetReplicated() const;

	/** Local player controller of the running PIE/game world, or null when nothing is running. */
	static APlayerController* FindLocalPlayerController();

	FString GetConfigSection() const;
	void LoadSettings();
	void SaveSettings() const;

	static TArray<FSlateIMInGameDockTab*> Instances;
	static ISlateIMInGameDockTabHost* Host;

	TSubclassOf<ASlateIMInGameNomadTab> WidgetClass;
	FSlateIMInGameDockTabArgs Args;

	FDelegateHandle TickHandle;

#if WITH_EDITOR
	FDelegateHandle PostLoginHandle;
#endif // WITH_EDITOR

	/** Tab manager the spawner is registered on: the host's, or the global one for the nomad fallback. */
	TWeakPtr<FTabManager> SpawnerTabManager;

	bool bNomadSpawnerRegistered = false;

	TWeakPtr<SDockTab> RootTab;
	TWeakPtr<SWidget> TabContent;

	/** Live widgets, one per local player controller. The first valid entry is the one displayed. */
	TArray<TWeakObjectPtr<ASlateIMInGameNomadTab>> LiveWidgets;

	/** Set when a widget starts while the tab is closed. Consumed in Tick so the tab isn't invoked mid-BeginPlay. */
	bool bOpenRequested = false;

	/** Persisted per user. Only applies while the tab is open: to players joining PIE, and to the tab opening mid-session. */
	bool bAutoStart = false;

	/** Set when the spawner creates the tab. Consumed in Tick to apply auto-start for a tab opened mid-session. */
	bool bTabJustOpened = false;
};

#undef UE_API
