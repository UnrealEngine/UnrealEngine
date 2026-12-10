// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "VisualizerViewportOverlayContext.h"

#include "VisualizerViewportOverlayContextImpl.generated.h"

class FEditorModeTools;
class SEditorViewport;
class SWidget;

/**
 * Hosts visualizer overlay widgets on viewports
 */
UCLASS(Transient)
class UVisualizerViewportOverlayContextImpl : public UVisualizerViewportOverlayContext
{
	GENERATED_BODY()

public:
	void SetModeManager(FEditorModeTools* InModeManager);

	/** For a host tearing down while widgets may still be registered. */
	void RemoveAllOverlayWidgets();

	void UpdateHostViewports();

	//~ Begin UVisualizerViewportOverlayContext Interface
	virtual void AddOverlayWidget(const TSharedRef<SWidget>& InWidget, int32 InZOrder = INDEX_NONE, EVisualizerOverlayHostPolicy InPolicy = EVisualizerOverlayHostPolicy::Pinned) override;
	virtual void RemoveOverlayWidget(const TSharedRef<SWidget>& InWidget) override;
	//~ End UVisualizerViewportOverlayContext Interface

private:
	struct FOverlayWidgetEntry
	{
		TSharedRef<SWidget> Widget;
		int32 ZOrder = INDEX_NONE;
		EVisualizerOverlayHostPolicy Policy = EVisualizerOverlayHostPolicy::Pinned;

		/** Null before a first host and after one dies. */
		TWeakPtr<SEditorViewport> Host;

		/** Pinned widget waits for a first host, but is dropped once it loses one. */
		bool bWasHosted = false;
	};

	/** Hovered viewport, falling back to the focused one so a widget added off-viewport still lands. */
	TSharedPtr<SEditorViewport> ResolveHostViewport() const;

	/** Parents the entry to InViewport, detaching any previous host. A null viewport only detaches. */
	void SetEntryHost(FOverlayWidgetEntry& InOutEntry, const TSharedPtr<SEditorViewport>& InViewport);

	TArray<FOverlayWidgetEntry> OverlayWidgets;

	FEditorModeTools* ModeManager = nullptr;
};
