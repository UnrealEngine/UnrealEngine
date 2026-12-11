// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/GCObject.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class FUICommandList;
class UCharacterEditTattooBuilderTool;
class UCharacterTattooBuilderSurfaceData;
class UTexture2D;
struct FInputEvent;

/**
 * Shared, per-tool-session UI state that is not part of the model: canvas zoom/pan per surface, guide toggles, hover,
 * the drag-in-progress flag and the last refused edit. Every tattoo widget (canvas, stack, presets, panel) reads it, so
 * they stay consistent wherever they are hosted. Nothing here enters the recipe or the undo buffer.
 *
 * The view-model subscribes to the model's OnSelectionChangedNative and re-broadcasts selection / active-surface changes
 * through OnModelSelectionChanged (no per-tick poll). SyncFromModel stays for callers that want an explicit check.
 *
 * It also holds the editor-only assets the canvas draws (guide textures, surface data) strongly, loaded once per surface/body
 * outside OnPaint.
 */
class FCharacterTattooBuilderViewModel
	: public TSharedFromThis<FCharacterTattooBuilderViewModel>
	, public FGCObject
{
public:
	/** Canvas navigation of one surface. Zoom 1 = the atlas fits the canvas (16 px margin); Pan in local Slate units. */
	struct FCanvasView
	{
		FVector2D Pan = FVector2D::ZeroVector;
		float Zoom = 1.f;

		bool operator==(const FCanvasView&) const = default;
	};

	UE_API explicit FCharacterTattooBuilderViewModel(TNotNull<UCharacterEditTattooBuilderTool*> InModel);
	UE_API virtual ~FCharacterTattooBuilderViewModel() override;

	/** Places an artwork at a screen position (bInCommit false = hover feedback only); true when it landed on the skin. */
	using FViewportDropHandler = TFunction<bool(const FVector2D& /*ScreenPosition*/, UTexture2D* /*Artwork*/, FName /*PresetId*/, bool /*bInCommit*/)>;
	using FOnModelSelectionChanged = TMulticastDelegate<void(const FGuid& /*LayerId*/, FName /*ActiveSurface*/)>;

	UE_API UCharacterEditTattooBuilderTool* GetModel() const;

	UE_API FCanvasView GetView(FName InSurface) const;
	UE_API void SetView(FName InSurface, const FCanvasView& InView);
	/** Resets InSurface to {Zoom 1, Pan 0} (canvas F / Fit). */
	UE_API void ResetView(FName InSurface);
	/**
	 * Canvas gesture input (buttons, held keys, modifiers, steps): the model config's Input, or the struct defaults when
	 * there is no config or its values are unusable. Widgets read input only through here and the commands.
	 */
	UE_API const FCharacterTattooBuilderInputSettings& GetInputSettings() const;
	/** Zoom range and wheel step (Input.CanvasZoomRange / CanvasZoomStep). */
	UE_API FVector2D GetZoomRange() const;
	UE_API double GetZoomStep() const;
	/** Rotate snap step in degrees (Input.RotateSnapDegrees). */
	UE_API double GetRotateSnapDegrees() const;
	/** Input.RotateSnapModifier / AspectLockInvertModifier is held in InEvent. */
	UE_API bool IsRotateSnapDown(const FInputEvent& InEvent) const;
	UE_API bool IsAspectLockInvertDown(const FInputEvent& InEvent) const;
	UE_API static bool IsModifierDown(ECharacterTattooBuilderModifierKey InModifier, const FInputEvent& InEvent);
	UE_API static FText GetModifierDisplayName(ECharacterTattooBuilderModifierKey InModifier);
	/** The canvas hint, spelled from the current input settings (e.g. "... · Shift flips lock / snaps · Space + drag to pan"). */
	UE_API FText GetCanvasHint() const;

	/**
	 * Maps FCharacterTattooBuilderCommands::DeleteLayer / DuplicateLayer onto InCommandList (selected layer of the model).
	 * Every widget that takes the layer keys (canvas, stack, panel) maps them here, so the user's chords apply everywhere.
	 */
	UE_API void MapLayerCommands(const TSharedRef<FUICommandList>& InCommandList);
	/** Layer commands run for a selected layer unless a gesture is live or an editable text has keyboard focus. */
	UE_API bool CanRunLayerCommands() const;
	UE_API void DeleteSelectedLayer();
	/** Duplicates the selection and selects the copy. */
	UE_API void DuplicateSelectedLayer();

	// ---------------- Placement (viewport and gallery) ----------------

	/** Gallery click/drag target: atlas canvas or 3D viewport placement cards. */
	enum class EPlacementMode : uint8 { UV, Viewport };
	/** Switches the placement mode; leaving Viewport disarms the armed artwork. Fires OnPlacementChanged when it changed. */
	UE_API void SetPlacementMode(EPlacementMode InMode);
	UE_API EPlacementMode GetPlacementMode() const;
	/** Artwork armed for viewport stamping (hover ghost, click to place); null disarms. Repeated clicks stamp again. Fires OnPlacementChanged. */
	UE_API void SetArmedArtwork(UTexture2D* InArtwork, FName InPresetId);
	UE_API UTexture2D* GetArmedArtwork() const;
	UE_API FName GetArmedPreset() const;
	/** Stamp footprints on the canvases ("Footprints" toggle, ToggleFootprints command). Setting fires OnViewChanged when it changed. */
	UE_API bool IsFootprintsShown() const;
	UE_API void SetFootprintsShown(bool bInShown);
	/** Set by the ITF tool while it runs (null otherwise); viewport drops of library tiles go through it. */
	UE_API const FViewportDropHandler& GetViewportDropHandler() const;
	UE_API void SetViewportDropHandler(FViewportDropHandler InHandler);
	/** Maps GrowLayer/ShrinkLayer/RotateLayerLeft/RotateLayerRight (selected layer) and ToggleHideOutfit/ToggleFootprints. */
	UE_API void MapTransformCommands(const TSharedRef<FUICommandList>& InCommandList);
	/** Maps MoveLayerUp/Down/Left/Right (selected layer). Kept apart from the transforms: list widgets keep their own arrow keys. */
	UE_API void MapMoveCommands(const TSharedRef<FUICommandList>& InCommandList);
	/** Placement mode or armed artwork changed. */
	UE_API FSimpleMulticastDelegate& OnPlacementChanged();

	/** Canvas background: the surface's guide texture ("Body texture"/"Face texture"), else a checkerboard. Setting fires OnViewChanged when it changed. */
	UE_API bool AreGuidesShown() const;
	UE_API void SetGuidesShown(bool bInShown);
	/** Body guide edges from the surface data ("Islands"). Setting fires OnViewChanged when it changed. */
	UE_API bool IsUVWireframeShown() const;
	UE_API void SetUVWireframeShown(bool bInShown);

	/** Per-project editor setting section of the canvas toggles (shared with the panel's Auto update). */
	static UE_API const TCHAR* GetSettingsSection();
	/** "Labels": the surface config's CanvasLabels on InSurface's canvas (default on). Saved per surface in the per-project editor settings. */
	UE_API bool IsLabelsShown(FName InSurface) const;
	UE_API void SetLabelsShown(FName InSurface, bool bInShown);
	/** "Mesh": the authoring-UV triangle wireframe of InSurface (default off). Saved like the labels. */
	UE_API bool IsMeshShown(FName InSurface) const;
	UE_API void SetMeshShown(FName InSurface, bool bInShown);

	/** The model's body id (selects the surface data); NAME_None without a model. */
	UE_API FName GetBodyId() const;
	/**
	 * InSurface's surface data for the model's body (key "" = any body, else the first entry for layout-wide data such as guide
	 * edges), loaded once and held by the view-model. Null when the surface has none.
	 */
	UE_API const UCharacterTattooBuilderSurfaceData* GetSurfaceData(FName InSurface) const;
	/** InSurface's surface data for exactly the model's body (or the "" entry); null when there is none (ambiguous-region overlay). */
	UE_API const UCharacterTattooBuilderSurfaceData* GetBodySurfaceData(FName InSurface) const;
	/** InSurface's guide texture, loaded once and held; null when the config has none. */
	UE_API UTexture2D* GetGuideTexture(FName InSurface) const;

	/** Why InLayerId is kept but not rendered on the current body (the model's layer issue); empty when it renders. */
	UE_API FText GetLayerIssueText(const FGuid& InLayerId) const;
	/** "N layer(s) not shown on body '<id>' (see layer warnings)", or empty when every layer renders. */
	UE_API FText GetLayerIssuesStatusText() const;

	/** A canvas or stack gesture is live (surface tabs are disabled meanwhile). */
	UE_API void SetDragging(bool bInDragging);
	UE_API bool IsDragging() const;

	/** Last refused edit (status line). Empty clears. */
	UE_API void ReportError(const FText& InError);
	UE_API const FText& GetLastError() const;

	/** Checks the model now: fires OnModelSelectionChanged when the selection or active surface changed since the last notification. */
	UE_API void SyncFromModel();

	/** Zoom/pan/canvas toggles changed. */
	UE_API FSimpleMulticastDelegate& OnViewChanged();
	/** The model's selected layer or active surface changed (native mirror of the model's dynamic delegate). */
	UE_API FOnModelSelectionChanged& OnModelSelectionChanged();

	//~Begin FGCObject interface
	UE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	UE_API virtual FString GetReferencerName() const override;
	//~End FGCObject interface

private:
	void HandleModelSelectionChanged(const FGuid& InLayerId, FName InActiveSurface);
	/** InSurface's surface data entry InBodyKey of the config (null when there is none). */
	const UCharacterTattooBuilderSurfaceData* FindSurfaceData(FName InSurface, FName InBodyKey) const;
	bool GetToggle(const TCHAR* InPrefix, FName InSurface, bool bInDefault) const;
	void SetToggle(const TCHAR* InPrefix, FName InSurface, bool bInValue);
	/** Sets a session canvas toggle, firing OnViewChanged when it changed. */
	void SetSessionToggle(bool& InOutToggle, bool bInValue);

	TWeakObjectPtr<UCharacterEditTattooBuilderTool> Model;
	FDelegateHandle SelectionChangedHandle;
	TMap<FName, FCanvasView> Views;
	/** Canvas toggles by "<prefix>.<surface>" (mirrors of the per-project settings). */
	mutable TMap<FString, bool> Toggles;
	mutable TMap<FName, TObjectPtr<UTexture2D>> GuideTextures;
	FGuid LastSelection;
	FName LastActiveSurface;
	FText LastError;
	bool bDragging = false;
	EPlacementMode PlacementMode = EPlacementMode::UV;
	TObjectPtr<UTexture2D> ArmedArtwork;
	FName ArmedPreset;
	FViewportDropHandler ViewportDropHandler;
	FSimpleMulticastDelegate PlacementChangedDelegate;
	FSimpleMulticastDelegate ViewChangedDelegate;
	FOnModelSelectionChanged ModelSelectionChangedDelegate;
	bool bShowFootprints = true;
	bool bShowGuides = true;
	bool bShowUVWireframe = true;
};

#undef UE_API
