// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <EntityPrefab.h>

#include "DataStorage/Handles.h"
#include "EditorViewportClient.h"
#include "EntityPrefabEditorMenuContext.h"

class FEntityPrefabToolkit;
class FEntityPrefabViewportLayout;
class FPreviewScene;
class SEditorViewport;
class AActor;
class FScopedTransaction;
class AEntityProxyActor;
namespace UE::EntityPrefab::Editor
{
	struct FSelectedItem;
};

class FEntityPrefabEditorViewportClient	: public FEditorViewportClient
{
public:
	explicit FEntityPrefabEditorViewportClient(const TSharedRef<FEntityPrefabToolkit>& InAssetEditorToolkit, FPreviewScene* InPreviewScene = nullptr, const TWeakPtr<SEditorViewport>& InEditorViewportWidget = nullptr);
	virtual ~FEntityPrefabEditorViewportClient() override;

	// Begin: FEditorViewportClient interface
	virtual void Draw(FViewport* Viewport, FCanvas* Canvas) override;
	virtual FSceneView* CalcSceneView(FSceneViewFamily* ViewFamily, const int32 StereoViewIndex) override;
	virtual const FEditorViewportCameraSpeedSettings& GetCameraSpeedSettings() const override;
	virtual void SetCameraSpeedSettings(const FEditorViewportCameraSpeedSettings& InCameraSpeedSettings) override;
	virtual void SummonContextMenu(const FTypedElementHandle& HitProxyElement = FTypedElementHandle()) override;

	/** Hides the gizmo entirely when the toolkit isn't open for editing, so View Only prefab selection can't be dragged and modified. */
	virtual bool CanSetWidgetMode(UE::Widget::EWidgetMode NewMode) const override;
	virtual UE::Widget::EWidgetMode GetWidgetMode() const override;
	virtual void SetWidgetMode(UE::Widget::EWidgetMode NewMode) override;
	// End: FEditorViewportClient interface

	// Need this setter because our viewport widget actually gets constructed after we do,
	// so it can't be passed into constructor.
	void SetViewportWidget(TSharedPtr<SEditorViewport> ViewportWidget) { EditorViewportWidget = ViewportWidget; }

	/**
	 * Provide the TEDS row that corresponds to this viewport client. Needs a setter for the same reason as SetViewportWidget above.
	 */
	void SetWidgetRow(UE::Editor::DataStorage::RowHandle InWidgetRow)
	{
		WidgetRow = InWidgetRow;
	}

	void InitializeViewportInteraction();

	TSharedPtr<FEntityPrefabToolkit> GetToolkit() const { return AssetEditorToolkit.Pin(); }
	
protected:
	virtual void ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY) override;
	virtual void TrackingStarted(const struct FInputEventState& InInputState, bool bIsDraggingWidget, bool bNudge) override;
	virtual void TrackingStopped() override;
	virtual bool InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale) override;
	virtual bool BeginTransform(const FGizmoState& InState) override;
	virtual bool EndTransform(const FGizmoState& InState) override;

	virtual void RedrawAllViewportsIntoThisScene() override;

private:

	void BeginTransaction(FText Text);
	void EndTransaction();

	/** False when the toolkit is invalid or opened in View Only, in which case nothing may be modified from the viewport. */
	bool IsToolkitEditingEnabled() const;

	/** Weak pointer back to asset editor we are embedded in */
	TWeakPtr<FEntityPrefabToolkit> AssetEditorToolkit;

	/** This client's TEDS UI widget row. */
	UE::Editor::DataStorage::RowHandle WidgetRow = UE::Editor::DataStorage::InvalidRowHandle;
	
	TSharedPtr<UEntityPrefabEditorMenuContext::FViewportClickInformation> LastClickInfo;

	/** Pointer to currently active transaction */
	FScopedTransaction* ScopedTransaction = nullptr;

	/** True if currently using the transform widget */
	bool bIsManipulating = false;

	/** True if the gizmo applied a non-zero delta since gizmo manipulation began. */
	bool bHasAppliedGizmoDelta = false;
};
