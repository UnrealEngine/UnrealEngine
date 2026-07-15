// Copyright Epic Games, Inc. All Rights Reserved.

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
	
	SLATE_BEGIN_ARGS(SEntityPrefabViewport) {}
		SLATE_ARGUMENT(TSharedPtr<FEntityPrefabToolkit>, AssetEditorToolkit)
		SLATE_ARGUMENT(FAdvancedPreviewScene*, PreviewScene)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, const FAssetEditorViewportConstructionArgs& InViewportConstructionArgs);
	SEntityPrefabViewport();
	virtual ~SEntityPrefabViewport() override;

	FReply ProcessCommandBindings(const FKeyEvent& InKeyEvent);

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

	/** Editor Scope Tree row for this viewport, parented to the prefab editor scope. */
	UE::Editor::DataStorage::RowHandle ScopeRow = UE::Editor::DataStorage::InvalidRowHandle;

	TUniquePtr<UE::Editor::FViewportDropHandler> DropHandler;
};
