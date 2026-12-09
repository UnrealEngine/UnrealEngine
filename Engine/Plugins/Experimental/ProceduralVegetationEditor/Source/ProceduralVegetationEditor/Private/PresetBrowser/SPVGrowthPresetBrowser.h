// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "UObject/GCObject.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STileView.h"

class FAssetThumbnailPool;
class IDetailsView;
class SHorizontalBox;
class SPVGrowthPresetViewport;
class STextBlock;
class UProceduralVegetationGrowerPreset;
struct FPropertyAndParent;

/**
 * Root widget of the Growth Preset Browser tab: a grid of every UProceduralVegetationGrowerPreset in the
 * project (each a live-rendered skeleton/mesh thumbnail), a live orbitable preview of the selection, and a
 * parameter panel that can show all parameters or only the ones changed from default.
 *
 * Selecting several presets (Ctrl/Shift+click) compares them: one preview pane per preset, side by side with
 * synced cameras and a shared framing so relative sizes read correctly, and the parameter panel merges the
 * selection ("Multiple Values" marks parameters that differ between the compared presets).
 */
class SPVGrowthPresetBrowser : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SPVGrowthPresetBrowser) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SPVGrowthPresetBrowser() override;

	/** Selects (and scrolls to) the given preset in the grid, e.g. when opened by double-clicking the asset. */
	void SelectPreset(const FSoftObjectPath& PresetPath);

	//~ Begin FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("SPVGrowthPresetBrowser"); }
	//~ End FGCObject

	//~ Begin SWidget
	// Hands keyboard focus straight to the tile grid on tab open/focus, so arrow-key browsing works immediately.
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget

private:
	using FPresetAssetPtr = TSharedPtr<FAssetData>;

	/**
	 * One slot of the preview strip: a pooled viewport (each owns a full preview scene, so panes are reused
	 * across selection changes rather than recreated) plus its name label, shown only while comparing.
	 */
	struct FComparePane
	{
		TSharedPtr<SWidget> Wrapper;
		TSharedPtr<STextBlock> Label;
		TSharedPtr<SPVGrowthPresetViewport> Viewport;

		/** Camera transform recorded last tick, used to detect which pane the user is driving. */
		FVector LastCameraLocation = FVector::ZeroVector;
		FRotator LastCameraRotation = FRotator::ZeroRotator;
	};

	TSharedRef<SWidget> BuildToolbar();
	TSharedRef<ITableRow> OnGenerateTile(FPresetAssetPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnSelectionChanged(FPresetAssetPtr Item, ESelectInfo::Type SelectInfo);

	void RefreshPresetList();
	void RefreshThumbnails();

	/** Re-selects SelectedPaths if the grid dropped them during a rescan; does nothing while the selection is intact. */
	void RestoreSelection(const TSet<FSoftObjectPath>& SelectedPaths);

	void SetMeshPreviewEnabled(bool bEnabled);
	bool IsMeshPreviewEnabled() const;

	/** Keeps the grid in step with the asset registry: new, deleted and renamed presets, plus the initial scan finishing. */
	void BindAssetRegistryDelegates();
	void UnbindAssetRegistryDelegates();
	void OnPresetAssetChanged(const FAssetData& AssetData);
	void OnPresetAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath);

	/** Re-drives one pane per selected preset (regrowing as needed), collapses unused panes, and re-frames. */
	void UpdateViewportPanes();

	/** Frames every in-use pane on the union of their preview bounds, so relative tree sizes read correctly. */
	void ReframeAllPanes();

	/** Mirrors the camera of whichever pane the user moved since last tick onto every other visible pane. */
	void SyncPaneCameras();

	/** Visibility filter for the details panel: with Changed from Default active, hides every row whose value equals the class default in ALL selected presets. */
	bool IsParameterRowVisible(const FPropertyAndParent& PropertyAndParent) const;

	TSharedPtr<FAssetThumbnailPool> ThumbnailPool;
	TArray<FPresetAssetPtr> PresetAssets;
	TSharedPtr<STileView<FPresetAssetPtr>> TileView;

	TSharedPtr<SHorizontalBox> ViewportPaneBox;
	TArray<FComparePane> ViewportPanes;
	TSharedPtr<IDetailsView> DetailsView;

	/**
	 * Current selection in grid order; pane N previews preset N. Capped at MaxComparePanes: every pane owns
	 * a full preview scene and a grown skeleton, so an uncapped Ctrl+A would grow the whole project at once.
	 */
	TArray<TObjectPtr<UProceduralVegetationGrowerPreset>> SelectedPresets;

	FDelegateHandle OnAssetAddedHandle;
	FDelegateHandle OnAssetRemovedHandle;
	FDelegateHandle OnAssetRenamedHandle;
	FDelegateHandle OnFilesLoadedHandle;

	bool bUseMeshPreview = false;
	bool bShowChangedOnly = false;
};
