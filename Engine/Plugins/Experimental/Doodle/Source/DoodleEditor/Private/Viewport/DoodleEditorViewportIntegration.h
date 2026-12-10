// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FName;
class SEditorViewport;
class UUnrealEdViewportToolbarContext;
struct FToolMenuContext;

namespace UE::Doodle
{

class IEditorContext;
class SEditorOverlay;
struct FToggleOverlayButtonArgs;
struct FViewportOverlayArgs;

/** Adds the ability for the doodle editor overlay to be summoned in the editor viewport */
class FEditorViewportIntegration : public TSharedFromThis<FEditorViewportIntegration>
{
	/** Struct describing an active overlay and the viewport it lives in */
	struct FActiveOverlay
	{
		/** Viewport the overlay lives in */
		TWeakPtr<SEditorViewport> ViewportWeak;
		/** Overlay widget that is added */
		TWeakPtr<SEditorOverlay> OverlayWeak;
		/** Called after the overlay closes */
		FSimpleDelegate OnClosed;
	};

	/** Struct describing the host that a viewport opens its overlay with, in place of the viewport itself */
	struct FOverlayHost
	{
		/** Viewport the host is set for */
		TWeakPtr<SEditorViewport> ViewportWeak;
		/** Context the overlay opens with */
		TSharedRef<IEditorContext> Context;
		/** Called after an overlay opened with this host closes */
		FSimpleDelegate OnClosed;
	};

public:
	/** Starts adding the open doodle canvas entry to every viewport toolbar that is not disallowed, as they get generated */
	void Register();

	/** Stops extending viewport toolbars and removes the open doodle canvas entry from the toolbars extended so far */
	void Unregister();

	/** Close all active overlays */
	void CloseAllActiveOverlays();

	/** Finds the overlay associated with a viewport, if any. */
	TSharedPtr<SEditorOverlay> FindOverlay(TSharedPtr<const SEditorViewport> InEditorViewport) const;

	/** Sets the host that the given viewport opens its overlay with when no args are given, for example from its toolbar. Does nothing if the args have no context */
	void SetOverlayHost(TSharedPtr<SEditorViewport> InEditorViewport, FViewportOverlayArgs InArgs);

	/** Clears the host set for the given viewport */
	void ClearOverlayHost(TSharedPtr<SEditorViewport> InEditorViewport);

	/** Opens the doodle overlay in the given viewport with the host set for it, or with the viewport as the host. Returns the already open overlay, if any */
	TSharedPtr<SEditorOverlay> OpenOverlay(TSharedPtr<SEditorViewport> InEditorViewport);

	/** Opens the doodle overlay in the given viewport with the given args. Returns the already open overlay, if any, and the args are then not used */
	TSharedPtr<SEditorOverlay> OpenOverlay(TSharedPtr<SEditorViewport> InEditorViewport, FViewportOverlayArgs InArgs);

	/** Closes the doodle overlay open in the given viewport. Returns false if it is not open */
	bool CloseOverlay(TSharedPtr<SEditorViewport> InEditorViewport);

private:
	/** Called before any tool menu widget is generated. Extends the menu if it is an allowed viewport toolbar */
	void OnPreGenerateMenuWidget(const FName InMenuName, const FToolMenuContext& InMenuContext);

	/** Adds the open doodle canvas to the viewport toolbar with the given name */
	void AddExtension(FName InViewportToolbarName);

	/** Removes the open doodle canvas from the viewport toolbar with the given name */
	void RemoveExtension(FName InViewportToolbarName);

	/** Makes the args of the button toggling the doodle overlay in the viewport of the given toolbar */
	FToggleOverlayButtonArgs MakeToggleOverlayButtonArgs(UUnrealEdViewportToolbarContext* InContext);

	/** Toggle opens the doodle overlay */
	void ToggleOpenOverlay(TWeakObjectPtr<UUnrealEdViewportToolbarContext> InContextWeak);

	/** Creates the doodle overlay for the given context and adds it as a viewport overlay */
	TSharedRef<SEditorOverlay> OpenOverlay(TSharedRef<SEditorViewport> InEditorViewport, TSharedRef<IEditorContext> InContext, FSimpleDelegate InOnClosed);

	/** Finds the active doodle overlay opened in the given editor viewport */
	const FActiveOverlay* FindActiveOverlay(TSharedPtr<const SEditorViewport> InEditorViewport) const;

	/** Finds the host set for the given editor viewport */
	const FOverlayHost* FindOverlayHost(TSharedPtr<const SEditorViewport> InEditorViewport) const;

	/** Closes the active overlay (if any) in the given viewport */
	void CloseOverlay(TSharedPtr<SEditorViewport> InEditorViewport, TSharedRef<SEditorOverlay> InOverlay);

	/** Removes all the stale entries from ActiveOverlays and OverlayHosts */
	void CleanupStaleActiveOverlays();

	/** Called when the viewport overlay mode has changed. */
	void OnViewportOverlayZOrderChanged();

	/** All the active overlays in the session */
	TArray<FActiveOverlay> ActiveOverlays;

	/** The hosts set for viewports, at most one for each viewport */
	TArray<FOverlayHost> OverlayHosts;

	/** True while CloseAllActiveOverlays runs. No overlay opens then */
	bool bIsClosingAllOverlays = false;

	/** Names of the viewport toolbars that have been extended */
	TArray<FName> ExtendedToolbarNames;

	FDelegateHandle PreGenerateWidgetHandle;
	FDelegateHandle ViewportOverlayZOrderChangedHandle;
};

} // UE::Doodle
