// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SAssetEditorViewport.h"

#include "Framework/SlateDelegates.h"
#include "MetaHumanCharacterViewport.h"
#include "Slate/SceneViewport.h"
#include "SMetaHumanOverlayWidget.h"
#include "STrackerImageViewer.h"

struct FSlateBrush;

class SMetaHumanCharacterEditorViewport : public SAssetEditorViewport
{
public:

	/* Constructor */
	void Construct(const FArguments& InArgs, const FAssetEditorViewportConstructionArgs& InViewportConstructionArgs);

	/** Returns a reference to the viewport client that controls this viewport */
	TSharedRef<class FMetaHumanCharacterViewportClient> GetMetaHumanCharacterEditorViewportClient() const;

	/** Returns a reference to the STrackerImageViewer we are controlling */
	TSharedRef<SMetaHumanOverlayWidget<STrackerImageViewer>> GetTrackerImageViewer() const;

	/** Sets the texture to be displayed in the tracker image viewer overlay */
	void SetTrackerImageTexture(UTexture* InTexture, const FIntPoint& InImageSize);

	/** Returns the current geometry of the viewport widget */
	FGeometry GetCurrentViewportGeometry() const { return CurrentViewportGeometry; }

	/** Sets the visibility of the viewport mode toolbar buttons */
	void SetViewportModeVisible(TAttribute<bool> IsVisible) { IsViewportModeVisibleAttribute = IsVisible; }

	/** True if the viewport mode toolbar buttons are visible */
	bool IsViewportModeVisible() const;

	/** Toggles the visibility state of the 2D View Overlay widget */
	void Toggle2DViewOverlay() { bIs2DViewOverlayEnabled = !bIs2DViewOverlayEnabled; }

	/** Gets the visibility state of the 2D View Overlay widget */
	bool Is2DViewOverlayEnabled() const { return bIs2DViewOverlayEnabled; }

	//~Begin SAssetEditorViewport interface
	virtual void Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime);
	virtual void PopulateViewportOverlays(TSharedRef<SOverlay> InOverlay) override;
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;
	virtual void BindCommands() override;
	//~End SAssetEditorViewport interface

	/** Delegate used to trigger when the viewport size changes, which is used to update the tracker image viewer */
	FOnSceneViewportResize OnViewportSizeChangedDelegate;

	/** Delegate used to determine whether or not to draw the tracking points overlay */
	FIsSelected OnShouldDrawTrackingPointsDelegate;

	/** Delegate used to trigger when the visibility of the tracker image viewer changes, which is used to update the tracker image viewer */
	FOnBooleanValueChanged OnTrackerImageVisibilityChangedDelegate;

	TSharedPtr<class SComboButton> CustomEnvironmentSelectionBox;

private:

	const FSlateBrush* GetTrackerImageBrush() const;

	EVisibility	Get2DViewportModeOverlayVisibility() const;

	FReply On2DViewportModeOverlayClicked(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) const;

	void FocusOnFrame(EMetaHumanCharacterCameraFrame FrameToFocus);

	bool IsCameraFrameChecked(EMetaHumanCharacterCameraFrame Frame) const;

	bool ShouldDrawTrackingPoints() const;

	/** A reference to the tracker image viewer overlay */
	TSharedPtr<SMetaHumanOverlayWidget<STrackerImageViewer>> TrackerImageViewer;

	/** The brush used to draw the tracker image viewer overlay */
	TSharedPtr<FSlateBrush> TrackerImageViewerBrush;

	/** An attribute used to determine the visibility of the viewport mode toolbar buttons */
	TAttribute<bool> IsViewportModeVisibleAttribute;

	/** Holds the current geometry of the widget. Used to trigger the ViewportSizeChangedDelegate if the size changes */
	FGeometry CurrentViewportGeometry;

	/** True if the 2D View Overlay widget is enabled */
	bool bIs2DViewOverlayEnabled = true;
};