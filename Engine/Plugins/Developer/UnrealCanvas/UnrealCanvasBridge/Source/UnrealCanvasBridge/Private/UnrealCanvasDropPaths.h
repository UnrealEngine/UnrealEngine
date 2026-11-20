// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "Containers/Ticker.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#include "UnrealCanvasDropPaths.generated.h"

class AActor;
class FDragDropOperation;
class SUnrealCanvasDropPathTap;
class SWebBrowser;
class SWindow;

/**
 * Drags between the Unreal Canvas panel and the rest of the editor.
 *
 * Into the page: the OS paths of files dropped on the panel. A drop reaches the page as File objects, which carry a
 * name and bytes but no path, so the page had to copy a dropped file into its uploads folder before anything could use
 * it. For a large video that copy is the wait before first playback. With the path, the page can point the node at the
 * file where it is, the punch plays it at once, and the import copies it into the project in the background.
 *
 * Out of the page: a drag the page started, handed to Unreal as a drag of the files it prepared (BeginDragOut).
 *
 * Bound on the browser as `drop`: window.ue.drop.takedroppedfiles(), window.ue.drop.begindragout(request).
 */
UCLASS()
class UUnrealCanvasDropBinding : public UObject
{
	GENERATED_BODY()

public:
	virtual void BeginDestroy() override;

	/** JS-callable: the files of the drag that last entered the panel, as a
	 *  JSON array of absolute paths, then forgets them. "[]" when there are
	 *  none, or when they are older than a drop could be. */
	UFUNCTION()
	FString TakeDroppedFiles();

	/**
	 * JS-callable: carries on the user's drag in the page as a Slate drag of files, which the rest of the editor takes as
	 * it takes files dragged from the desktop. The Content Browser imports them into the folder they are dropped on. The
	 * level viewport has them imported into the request's folder and places what that made where they are dropped; an
	 * import it made for a drag that then ended elsewhere is deleted.
	 *
	 * Request is JSON: {"files": [absolute paths], "folder": "/Game/...", "label": "what the cursor shows"}.
	 * Refused unless the left mouse button is down: the page asks in the middle of the user's own drag. The page hears
	 * `ue:drag-out-end` once the drag is over, whatever took it.
	 *
	 * @return Whether the drag started.
	 */
	UFUNCTION()
	bool BeginDragOut(const FString& Request);

	void SetDraggedFiles(const TArray<FString>& InFiles);

	/** The panel showing this binding's page: a drag the page hands over starts from it. */
	void SetPanel(const TSharedRef<SUnrealCanvasDropPathTap>& InPanel);

private:
	void ExtractAssetsFromFiles(const TArray<FString>& InFiles, TArray<FAssetData>& OutAssets);
	void HandleLevelActorAdded(AActor* Actor);
	bool TickDragOut(float DeltaTime);
	void EndDragOut();

	TArray<FString> Files;
	double CapturedAt = 0.0;

	TWeakPtr<SUnrealCanvasDropPathTap> Panel;

	/** The drag BeginDragOut started, while it lasts. */
	TWeakPtr<FDragDropOperation> DragOut;
	TArray<FString> DragOutFiles;
	FString DragOutFolder;
	/** What the level viewport was given for DragOutFiles: imported on its first ask, given again on every later one. */
	TArray<FAssetData> DragOutAssets;
	/** Every object those imports made, deleted at the end unless the drag placed an actor. */
	TArray<TWeakObjectPtr<UObject>> DragOutImported;
	/** What an import with nothing a level places made: never given to the level, deleted at the end. */
	TArray<TWeakObjectPtr<UObject>> DragOutUnplaceable;
	bool bDragOutImportTried = false;
	bool bDragOutPlacedActor = false;
	TSharedPtr<SWindow> DragOutDecorator;
	FTSTicker::FDelegateHandle DragOutTicker;
	FDelegateHandle ExtractAssetHandle;
	FDelegateHandle ActorAddedHandle;
};

/**
 * Wraps the browser. Sees the files of an OS drag as it enters: Slate sends drag-enter to every widget the cursor
 * moves into, so this sees the paths while the browser below it still handles the drag and the drop.
 *
 * Takes asset drags (the Content Browser's) for the page. The browser takes only OS drags and leaves any other to
 * bubble up to here; their drop is sent to the page as the `ue:asset-drop` event.
 */
class SUnrealCanvasDropPathTap : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SUnrealCanvasDropPathTap) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UUnrealCanvasDropBinding>, Binding)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	/** Dispatches the window CustomEvent EventName with Detail (a JSON value) on the page, when there is one. */
	void DispatchPageEvent(const TCHAR* EventName, const FString& Detail) const;

private:
	TWeakObjectPtr<UUnrealCanvasDropBinding> Binding;
	TWeakPtr<SWebBrowser> Browser;
};
