// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGGraphExecutionStateInterface.h"

#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakInterfacePtr.h"

class SLevelViewport;
class SPCGManualEditPanel;
class UPCGGraph;
class SWidget;
class UObject;

/**
 * Manages the lifecycle of the manual edit panel viewport overlay, including selection tracking, panel
 * creation/destruction, delegates, etc.
 */
class FPCGManualEditPanelManager
{
public:
	FPCGManualEditPanelManager();
	~FPCGManualEditPanelManager();

	FPCGManualEditPanelManager(const FPCGManualEditPanelManager&) = delete;
	FPCGManualEditPanelManager& operator=(const FPCGManualEditPanelManager&) = delete;

	/** Returns the manual edit panel if one is currently active. */
	TSharedPtr<SPCGManualEditPanel> GetManualEditPanel() const { return ManualEditPanel; }

	/** Checks the tracked source and shows/hides the panel as needed. */
	void UpdateManualEditPanelVisibility();

	/** Tracks a source selected outside the actor selection, such as a Scene Graph entity. A selected PCG actor takes priority. */
	void SetExternalSource(IPCGGraphExecutionSource* InSource);

	/** Stops tracking InSource if it is the external source, or the external source if it is no longer valid. */
	void ClearExternalSource(const IPCGGraphExecutionSource* InSource);

	IPCGGraphExecutionSource* GetTrackedSource() const { return TrackedSource.Get(); }

private:
	void OnEditorSelectionChanged(UObject* Object);

	/** Tracks the PCG component of the selected actors, or the external source when no selected actor has one. */
	void RefreshTrackedSource();

	void ShowManualEditPanel(UPCGGraph* InGraph);
	void HideManualEditPanel();

	/** Removes the panel overlay and clears transient editing flags, but preserves TrackedSource so the panel can reappear if a new node is marked. */
	void DismissManualEditPanel();

	TSharedPtr<SPCGManualEditPanel> ManualEditPanel;
	TSharedPtr<SWidget> ManualEditOverlayWidget;
	TWeakPtr<SLevelViewport> OverlayViewport;
	FDelegateHandle SelectionChangedDelegateHandle;
	TWeakInterfacePtr<IPCGGraphExecutionSource> TrackedSource;
	TWeakInterfacePtr<IPCGGraphExecutionSource> ExternalSource;
};
