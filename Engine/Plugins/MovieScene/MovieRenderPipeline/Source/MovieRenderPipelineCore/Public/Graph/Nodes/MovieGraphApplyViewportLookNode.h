// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/MovieGraphNode.h"
#include "ShowFlags.h"

#include "MovieGraphApplyViewportLookNode.generated.h"

class FEditorViewportClient;
class FSceneView;

/** A node which applies the look of the viewport to the render (show flags, view mode, OCIO, etc). */
UCLASS()
class MOVIERENDERPIPELINECORE_API UMovieGraphApplyViewportLookNode : public UMovieGraphSettingNode
{
	GENERATED_BODY()

public:
	UMovieGraphApplyViewportLookNode() = default;

	//~ Begin UMovieGraphNode interface (not editor-only)
	virtual EMovieGraphBranchRestriction GetBranchRestriction() const override;
	//~ End UMovieGraphNode interface

	// TODO: Expose a property which allows a selection of the following to be applied: OCIO, Show Flags, View Mode

#if WITH_EDITOR
	/** Gets the viewport client for the currently active viewport. */
	static FEditorViewportClient* GetViewportClient();
	
	/** Gets the show flags and view mode index for the currently active viewport. */
	bool GetViewportInfo(FEngineShowFlags& OutShowFlags, EViewModeIndex& OutViewModeIndex) const;

	/** Updates the given scene view to be like the current viewport's scene view. */
	void UpdateSceneView(FSceneView* InSceneView) const;

	//~ Begin UMovieGraphNode interface (editor-only)
	virtual FText GetNodeTitle(const bool bGetDescriptive = false) const override;
	virtual FText GetMenuCategory() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
	//~ End UMovieGraphNode interface
#endif
};