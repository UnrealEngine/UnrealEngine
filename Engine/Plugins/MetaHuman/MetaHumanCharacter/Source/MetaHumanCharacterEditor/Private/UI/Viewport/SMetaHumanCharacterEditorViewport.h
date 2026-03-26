// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SAssetEditorViewport.h"

#include "Framework/SlateDelegates.h"
#include "MetaHumanCharacterViewport.h"
#include "Slate/SceneViewport.h"
#include "SMetaHumanOverlayWidget.h"
#include "STrackerImageViewer.h"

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
	void SetTrackerImageTexture(class UTextureRenderTarget2D* InTexture);
	
	FGeometry GetCurrentViewportGeometry() const { return CurrentViewportGeometry; }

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

	TSharedPtr<class SComboButton> CustomEnvironmentSelectionBox;

private:

	void FocusOnFrame(EMetaHumanCharacterCameraFrame FrameToFocus);

	bool IsCameraFrameChecked(EMetaHumanCharacterCameraFrame Frame) const;

	bool ShouldDrawTrackingPoints() const;

	/** A reference to the tracker image viewer overlay */
	TSharedPtr<SMetaHumanOverlayWidget<STrackerImageViewer>> TrackerImageViewer;

	/** Holds the current geometry of the widget. Used to trigger the ViewportSizeChangedDelegate if the size changes */
	FGeometry CurrentViewportGeometry;
};