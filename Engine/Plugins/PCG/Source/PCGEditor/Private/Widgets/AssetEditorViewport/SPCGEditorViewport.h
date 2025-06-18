// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGDataVisualization.h"

#include "SAssetEditorViewport.h"
#include "SCommonEditorViewportToolbarBase.h"

class FAdvancedPreviewScene;
class FPCGEditorViewportClient;

class SPCGEditorViewport : public SAssetEditorViewport, public ICommonEditorViewportToolbarInfoProvider
{
public:
	SLATE_BEGIN_ARGS(SPCGEditorViewport) {}
	SLATE_END_ARGS()

	SPCGEditorViewport();
	virtual ~SPCGEditorViewport();

	void Construct(const FArguments& InArgs);

	//~ Begin ICommonEditorViewportToolbarInfoProvider Interface
	virtual TSharedRef<class SEditorViewport> GetViewportWidget() override;
	virtual TSharedPtr<FExtender> GetExtenders() const override;
	virtual void OnFloatingButtonClicked() override {}
	//~ End ICommonEditorViewportToolbarInfoProvider Interface

	/** Rebuilds the scene using the provided resources and setup callback. */
	void SetupScene(const TArray<UObject*>& InResources, const FPCGSetupSceneFunc& SetupFunc);
	void ResetScene();
	FAdvancedPreviewScene* GetAdvancedPreviewScene() { return AdvancedPreviewScene.Get(); }

	/** Add UObject references for GC. */
	void AddReferencedObjects(FReferenceCollector& Collector);

protected:
	//~ Begin SEditorViewport Interface
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;
	virtual TSharedPtr<IPreviewProfileController> CreatePreviewProfileController() override;
	virtual void BindCommands() override;
	virtual void OnFocusViewportToSelection() override;
	//~ End SEditorViewport Interface

	void ReleaseManagedResources();

	void ToggleAutoFocusViewport();
	bool IsAutoFocusViewportChecked() const;

protected:
	TSharedPtr<FPCGEditorViewportClient> EditorViewportClient = nullptr;
	TSharedPtr<FAdvancedPreviewScene> AdvancedPreviewScene = nullptr;

	/** Objects used by the scene. Must be managed for GC. */
	TArray<TObjectPtr<UObject>> ManagedResources;

	/** Used when focusing the data viewport to the visualization. */
	FBoxSphereBounds FocusBounds = FBoxSphereBounds(EForceInit::ForceInit);

	/** Used when focusing the data viewport to the visualization for orthographic views. */
	float FocusOrthoZoom = DEFAULT_ORTHOZOOM;
};
