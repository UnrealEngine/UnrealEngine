// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "Styling/SlateBrush.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FCharacterTattooBuilderThumbnailCache;
class FCharacterTattooBuilderViewModel;
class SExpandableArea;
class SVerticalBox;
class UCharacterEditTattooBuilderTool;
class UTexture;
class UTexture2D;
struct FAssetData;
struct FStreamableHandle;

/**
 * The tattoo library (replaces the earlier preset strip). Built only from the model (UCharacterEditTattooBuilderTool) and the
 * view-model:
 * - "Tattoo Library" header with the "UV (2D) Placement" / "Viewport (3D) Placement" cards (view-model placement mode);
 * - "Search decals" (case-insensitive substring over name, tag and asset name);
 * - one collapsible folder per config tag in config order, "<DisplayName> (N)";
 * - tiles: thumbnail (authored Preset.Thumbnail, else the thumbnail cache), name and badge; click / Enter / Space adds a UV layer at the
 *   canvas centre (UV mode) or arms the artwork for stamping (Viewport mode); a drag with Input.SelectButton starts the artwork drag op;
 * - "Use project texture…" (any project texture as a UV layer).
 * Rebuilds on filter and placement changes, never during a drag (deferred to the next tick).
 */
class SCharacterTattooBuilderGallery : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCharacterTattooBuilderGallery) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UCharacterEditTattooBuilderTool>, Model)
		SLATE_ARGUMENT(TSharedPtr<FCharacterTattooBuilderViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SCharacterTattooBuilderGallery() override;

	/** The collapsible "Tattoo Library" section. */
	TSharedPtr<SExpandableArea> GetExpandableArea() const;

	// ---------------- Actions (tile clicks, buttons; tests call them directly) ----------------

	/** A preset tile's click: UV mode → AddPresetLayer at the canvas centre (selected); Viewport mode → arm. Returns the new layer (UV mode). */
	FGuid ActivatePreset(FName InPreset);
	/** "Use project texture…": AddUVLayer(InTexture, {ActiveSurface, (.5, .5), (.15, aspect)}, true). */
	FGuid AddTexture(UTexture2D* InTexture);

	void SetFilterText(const FString& InFilter);
	/** Preset ids shown with the current filter, in display order. */
	const TArray<FName>& GetVisiblePresets() const;
	/** Folder header texts in display order ("Tattoo (3)"). */
	const TArray<FText>& GetFolderHeaders() const;

	/** The tile widget of a preset (Slate event tests); null when it isn't shown. */
	TSharedPtr<SWidget> FindPresetTile(FName InPreset) const;
	/** The brush of a preset tile (thumbnail once loaded). */
	const FSlateBrush* GetPresetBrush(FName InPreset);
	/** Makes every pending tile thumbnail now (loads and thumbnail cache), instead of a few per tick. */
	void FlushThumbnails();
	/** Number of gallery rebuilds so far (rebuild-deferral tests). */
	int32 GetRebuildCount() const;
	/** The thumbnail cache of this gallery. */
	FCharacterTattooBuilderThumbnailCache& GetThumbnailCache() const;

	/** The artwork of a preset (loaded synchronously; drag start and tests). */
	UTexture2D* LoadPresetArtwork(FName InPreset) const;

	//~Begin SWidget interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~End SWidget interface

private:
	void RequestRebuild();
	void Rebuild();
	TSharedRef<SWidget> MakeTile(FName InPresetId, const FText& InName, const FText& InBadge, const FSlateBrush* InBrush);
	TSharedRef<SWidget> MakePlacementCard(int32 InMode, const FText& InTitle, const FText& InDescription, const FText& InToolTip) const;
	FSlateBrush& FindOrAddBrush(FName InPreset);
	void ProcessThumbnails(int32 InMaxCount);
	void SetBrushTexture(FName InPreset, UTexture* InTexture, bool bInRetainTexture);
	void ClearBrushTexture(FName InPreset);
	void PruneCachedThumbnails();
	void HandleAssetPicked(const FAssetData& InAsset);
	bool IsGalleryDragActive() const;
	FText GetViewportCardToolTip() const;

	TSharedPtr<SExpandableArea> ExpandableArea;
	TWeakObjectPtr<UCharacterEditTattooBuilderTool> Model;
	TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
	TSharedPtr<SVerticalBox> Folders;
	TSharedPtr<FCharacterTattooBuilderThumbnailCache> ThumbnailCache;
	FString Filter;
	TArray<FName> VisiblePresets;
	TArray<FText> FolderHeaders;
	TMap<FName, TArray<TWeakPtr<SWidget>>> PresetTiles;
	/** Heap brushes by preset: tiles keep pointers, so they must not move when the map grows. */
	TMap<FName, TSharedRef<FSlateBrush>> Brushes;
	/** Authored brush resources held for the gallery's lifetime. Cached thumbnails are owned by ThumbnailCache. */
	TMap<FName, TStrongObjectPtr<UTexture>> BrushTextures;
	/** Artwork used to create each generated brush thumbnail; weak references let cache eviction be observed. */
	TMap<FName, TWeakObjectPtr<UTexture2D>> CachedThumbnailArtworks;
	/** Presets whose thumbnail the cache still has to make (a few per tick). */
	TArray<FName> PendingThumbnails;
	TSet<FName> RequestedThumbnails;
	TArray<TSharedPtr<FStreamableHandle>> ThumbnailLoads;
	bool bRebuildPending = false;
	int32 RebuildCount = 0;
};
