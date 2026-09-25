// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"

class FName;
class FUICommandList;
class SEditorViewport;
class UUnrealEdViewportToolbarContext;
struct FToolMenuContext;

namespace UE::Doodle
{

class SEditorCanvas;

/** Adds the ability for the doodle editor canvas to be summoned as an overlay in the editor viewport */
class FEditorViewportIntegration : public TSharedFromThis<FEditorViewportIntegration>, public FGCObject
{
	/** Struct describing an active canvas and the viewport it lives in */
	struct FActiveCanvas
	{
		/** Viewport the canvas lives in */
		TWeakPtr<SEditorViewport> ViewportWeak;
		/** Canvas widget that is added */
		TWeakPtr<SEditorCanvas> CanvasWeak;
	};

public:
	/** Starts adding the open doodle canvas entry to every viewport toolbar that is not disallowed, as they get generated */
	void Register();

	/** Stops extending viewport toolbars and removes the open doodle canvas entry from the toolbars extended so far */
	void Unregister();

	/** Close all active canvases */
	void CloseAllActiveCanvases();

	/** Finds the canvas associated with a viewport, if any. */
	TSharedPtr<SEditorCanvas> FindCanvas(TSharedPtr<const SEditorViewport> InEditorViewport) const;

	/** Opens the doodle canvas in the given viewport. Returns the already open canvas, if any */
	TSharedPtr<SEditorCanvas> OpenCanvas(TSharedPtr<SEditorViewport> InEditorViewport);

	//~ Begin FGCObject
	virtual FString GetReferencerName() const override;
	virtual void AddReferencedObjects(FReferenceCollector& InCollector) override;
	//~ End FGCObject

private:
	/** Called before any tool menu widget is generated. Extends the menu if it is an allowed viewport toolbar */
	void OnPreGenerateMenuWidget(const FName InMenuName, const FToolMenuContext& InMenuContext);

	/** Adds the open doodle canvas to the viewport toolbar with the given name */
	void AddExtension(FName InViewportToolbarName);

	/** Removes the open doodle canvas from the viewport toolbar with the given name */
	void RemoveExtension(FName InViewportToolbarName);

	/** Makes context-sensitive command list for the open doodle canvas command */
	TSharedRef<FUICommandList> MakeCommandList(UUnrealEdViewportToolbarContext* InContext);

	/** Toggle opens the doodle canvas */
	void ToggleOpenCanvas(TWeakObjectPtr<UUnrealEdViewportToolbarContext> InContextWeak);

	/** Creates the doodle canvas for the given context and adds it as a viewport overlay */
	TSharedRef<SEditorCanvas> OpenCanvas(TSharedRef<SEditorViewport> InEditorViewport, UUnrealEdViewportToolbarContext* InContext);

	/** Finds the active doodle canvas opened in the given editor viewport */
	const FActiveCanvas* FindActiveCanvas(TSharedPtr<const SEditorViewport> InEditorViewport) const;

	/** Closes the active canvas (if any) in the given viewport */
	void CloseCanvas(TSharedPtr<SEditorViewport> InEditorViewport, TSharedRef<SEditorCanvas> InCanvas);

	/** Removes all the stale entries from ActiveCanvases */
	void CleanupStaleActiveCanvases();

	/** Stops referencing the owned contexts that no longer belong to an active canvas */
	void RemoveUnreferencedOwnedContexts();

	/** All the active canvases in the session */
	TArray<FActiveCanvas> ActiveCanvases;

	/** Contexts we created ourselves. Referenced here to keep them from being collected */
	TArray<TObjectPtr<UUnrealEdViewportToolbarContext>> OwnedContexts;

	/** Names of the viewport toolbars that have been extended */
	TArray<FName> ExtendedToolbarNames;

	FDelegateHandle PreGenerateWidgetHandle;
};

} // UE::Doodle
