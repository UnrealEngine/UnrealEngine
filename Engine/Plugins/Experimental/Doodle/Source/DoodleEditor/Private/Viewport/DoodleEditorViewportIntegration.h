// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"

class FName;
class FUICommandList;
class SEditorViewport;
class UUnrealEdViewportToolbarContext;

namespace UE::Doodle
{

class SEditorCanvas;

/** Adds the ability for the doodle editor canvas to be summoned as an overlay in the editor viewport */
class FEditorViewportIntegration : public TSharedFromThis<FEditorViewportIntegration>
{
	/** Struct describing an active canvas and its context viewport */
	struct FActiveCanvas
	{
		/** Context object for the viewport */
		FObjectKey ViewportContext;
		/** Viewport the canvas lives in */
		TWeakPtr<SEditorViewport> ViewportWeak;
		/** Canvas widget that is added */
		TWeakPtr<SEditorCanvas> CanvasWeak;
	};

public:
	/** Adds the open doodle canvas to the viewport toolbar with the given name */
	void AddExtension(FName InViewportToolbarName);

	/** Removes the open doodle canvas from the viewport toolbar with the given name */
	void RemoveExtension(FName InViewportToolbarName);

	/** Close all active canvases */
	void CloseAllActiveCanvases();

private:
	/** Makes context-sensitive command list for the open doodle canvas command */
	TSharedRef<FUICommandList> MakeCommandList(UUnrealEdViewportToolbarContext* InContext);

	/** Toggle opens the doodle canvas */
	void ToggleOpenCanvas(TWeakObjectPtr<UUnrealEdViewportToolbarContext> InContextWeak);

	/** Finds the active doodle canvas opened in the given context */
	const FActiveCanvas* FindActiveCanvas(FObjectKey InContext) const;

	/** Closes the canvas in the given context. Needs to match the active canvas */
	void CloseCanvas(FObjectKey InContext, TSharedRef<SEditorCanvas> InCanvas);

	/** Removes all the stale entries from ActiveCanvases */
	void CleanupStaleActiveCanvases();

	/** All the active canvases in the session */
	TArray<FActiveCanvas> ActiveCanvases;
};

} // UE::Doodle
