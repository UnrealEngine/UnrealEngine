// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SlateIMInGameWidgetBase.h"

#include "SlateIMInGameNomadTab.generated.h"

#define UE_API SLATEIMINGAME_API

/**
 * In-game widget drawn in a nomad tab it registers while it runs. When a FSlateIMInGameDockTab is registered for its class,
 * the widget draws into that tab instead, which keeps its dock slot across PIE sessions.
 */
UCLASS(MinimalAPI)
class ASlateIMInGameNomadTab : public ASlateIMInGameWidgetBase
{
	GENERATED_BODY()

public:
	/** Tab name, title and icon passed to Init(). */
	FName GetTabName() const { return TabName; }
	const FText& GetTabTitle() const { return TabTitle; }
	const FSlateIcon& GetTabIcon() const { return TabIcon; }

	/** Draws the widget UI into the current SlateIM root. Used by a FSlateIMInGameDockTab hosting this widget. */
	void DrawHostedContent(const float DeltaTime) { DrawContent(DeltaTime); }

	/** Asks the server to destroy this widget, once. Same as closing its tab. */
	UE_API void RequestDestroy();

protected:
	UE_API void Init(const FName& InTabName, const FStringView& InTabTitle, const FSlateIcon& InTabIcon);
	virtual void DrawContent(const float DeltaTime) {};
	UE_API virtual void OnWidgetStarted() override;
	UE_API virtual void OnWidgetStopped() override;

private:
	UE_API virtual void DrawWidget(const float DeltaTime) override;

	void OnTabActivated();
	void OnTabDeactivated();

	FName TabName;
	FText TabTitle;
	FSlateIcon TabIcon;
	TWeakPtr<SDockTab> RootTab;
	TWeakPtr<SWidget> TabContent;
	bool bDestroyRequested = false;

	/** True while a FSlateIMInGameDockTab owns the tab and draws this widget's content. */
	bool bHostedByDockTab = false;
};

#undef UE_API
