// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SAssetEditorViewport.h"
#include "SCommonEditorViewportToolbarBase.h"
#include "DataStorage/Handles.h"
#include "ToolMenuEntry.h"

class FEntityPrefabEditorViewportClient;
class FEntityPrefabToolkit;
class FEntityPrefabViewportLayout;
class FAdvancedPreviewScene;
namespace UE::Editor
{
class FViewportDropHandler;
}

class SEntityPrefabViewport;

template <>
struct TWidgetTypeTraits<SEntityPrefabViewport>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

class SEntityPrefabViewport : public SAssetEditorViewport, public ICommonEditorViewportToolbarInfoProvider
{
public:
	
	SLATE_BEGIN_ARGS(SEntityPrefabViewport)
	 : _WidgetRow(UE::Editor::DataStorage::InvalidRowHandle)
	 {}
		SLATE_ARGUMENT(TSharedPtr<FEntityPrefabToolkit>, AssetEditorToolkit)
		SLATE_ARGUMENT(FAdvancedPreviewScene*, PreviewScene)
		/**
		 * The TEDS UI widget row this viewport was created for.
		 * Left invalid when the viewport was not created through TEDS UI, in which case the viewport falls back to the toolkit above.
		 */
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, const FAssetEditorViewportConstructionArgs& InViewportConstructionArgs);
	SEntityPrefabViewport();
	virtual ~SEntityPrefabViewport() override;

	FReply ProcessCommandBindings(const FKeyEvent& InKeyEvent);
	
	/** Marks this viewport for redraw: invalidates the client's scene and makes sure Slate ticks this widget. */
	void RequestRedraw();
	/** Sets up this viewport's interaction behaviours. Called once the editor hosting the viewport has initialized. */
	void InitializeViewportInteraction();

	// ~ICommonEditorViewportToolbarInfoProvider interface
	virtual TSharedRef<class SEditorViewport> GetViewportWidget() override;
	virtual TSharedPtr<FExtender> GetExtenders() const override;
	virtual void OnFloatingButtonClicked() override;
	// ~End of ICommonEditorViewportToolbarInfoProvider interface

	virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	void SetKeyboardFocusToThisViewport();

protected:

	// ~SEditorViewport interface
	virtual void BindCommands() override;
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;
	virtual void PopulateViewportOverlays(TSharedRef<SOverlay> Overlay) override;
	virtual void OnFocusViewportToSelection() override;
	virtual TSharedPtr<IPreviewProfileController> CreatePreviewProfileController() override;
	// ~End of SEditorViewport interface

	void OnToggleMaximizeMode();
	bool CanToggleMaximizeMode() const;
	bool IsMaximized() const;

private:
	FToolMenuEntry CreateViewportSizingSubmenu();

	/** Viewport client */
	TSharedPtr<FEntityPrefabEditorViewportClient> ViewportClient;

	/* Parent layout */
	TWeakPtr<FEntityPrefabViewportLayout> ParentLayout;

	/** The preview scene that we are viewing */
	FAdvancedPreviewScene* PreviewScene = nullptr;

	/** Asset editor toolkit we are embedded in */
	TWeakPtr<FEntityPrefabToolkit> AssetEditorToolkitPtr;

	/** TEDS UI widget row for this viewport, or InvalidRowHandle when not created through a widget purpose. */
	UE::Editor::DataStorage::RowHandle WidgetRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** Editor Scope Tree row for this viewport, parented to the prefab editor scope. */
	UE::Editor::DataStorage::RowHandle ScopeRow = UE::Editor::DataStorage::InvalidRowHandle;

	TUniquePtr<UE::Editor::FViewportDropHandler> DropHandler;
};
