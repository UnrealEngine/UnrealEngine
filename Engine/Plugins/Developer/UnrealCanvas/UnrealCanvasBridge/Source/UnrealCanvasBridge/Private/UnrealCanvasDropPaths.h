// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#include "UnrealCanvasDropPaths.generated.h"

/**
 * The OS paths of files dropped on the Unreal Canvas panel, for the page.
 *
 * A drop reaches the page as File objects, which carry a name and bytes but
 * no path, so the page had to copy a dropped file into its uploads folder
 * before anything could use it. For a large video that copy is the wait
 * before first playback. With the path, the page can point the node at the
 * file where it is, the punch plays it at once, and the import copies it into
 * the project in the background.
 *
 * Bound on the browser as `drop`: window.ue.drop.takedroppedfiles().
 */
UCLASS()
class UUnrealCanvasDropBinding : public UObject
{
	GENERATED_BODY()

public:
	/** JS-callable: the files of the drag that last entered the panel, as a
	 *  JSON array of absolute paths, then forgets them. "[]" when there are
	 *  none, or when they are older than a drop could be. */
	UFUNCTION()
	FString TakeDroppedFiles();

	void SetDraggedFiles(const TArray<FString>& InFiles);

private:
	TArray<FString> Files;
	double CapturedAt = 0.0;
};

/**
 * Wraps the browser to see the files of an OS drag as it enters. Slate sends
 * drag-enter to every widget the cursor moves into, so this sees the paths
 * while the browser below it still handles the drag and the drop.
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

private:
	TWeakObjectPtr<UUnrealCanvasDropBinding> Binding;
};
