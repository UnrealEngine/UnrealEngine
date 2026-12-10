// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "InteractiveToolBuilder.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "MeshPaintCore.h"
#include "MeshPaintCoreStrokeTool.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintStrokeToolBase.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"

#include "MeshTextureStrokeTool.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class FMeshPaintNaniteFallbackOverride;
class IMeshPaintComponentAdapter;
class UMeshComponent;
namespace UE::MeshPaintingToolset { class FMeshPaintSelection; }
class UTexture;
class UTexture2D;
struct FToolBuilderState;

/**
 * Builder for the stroke based texture color paint tool.
 * The tool needs a registered paint backend, because only those can show a stroke while it is painted.
 */
UCLASS(MinimalAPI)
class UMeshTextureStrokeToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

/**
 * Properties of the stroke based texture color paint tool.
 * Radius, strength and hardness come from the brush base. Strength is the opacity of a whole stroke.
 */
UCLASS(MinimalAPI)
class UMeshTextureStrokeToolProperties : public UMeshPaintStrokeBrushProperties
{
	GENERATED_BODY()

public:
	/** Color painted by the brush. */
	UPROPERTY(EditAnywhere, Category = ColorPainting)
	FLinearColor PaintColor = FLinearColor::White;

	/** Color painted by a stroke that starts with Shift held. */
	UPROPERTY(EditAnywhere, Category = ColorPainting)
	FLinearColor EraseColor = FLinearColor::Transparent;

	/** Copies the painted texture into the vertex colors of every LOD after each stroke, for platforms whose materials read vertex color. Static meshes only. */
	UPROPERTY(EditAnywhere, Category = ColorPainting)
	bool bPropagateToVertexColor = false;

	/** Whether strokes write the red channel. */
	UPROPERTY(EditAnywhere, Category = ColorPainting, meta = (DisplayName = "Red"))
	bool bWriteRed = true;

	/** Whether strokes write the green channel. */
	UPROPERTY(EditAnywhere, Category = ColorPainting, meta = (DisplayName = "Green"))
	bool bWriteGreen = true;

	/** Whether strokes write the blue channel. */
	UPROPERTY(EditAnywhere, Category = ColorPainting, meta = (DisplayName = "Blue"))
	bool bWriteBlue = true;

	/** Whether strokes write the alpha channel. */
	UPROPERTY(EditAnywhere, Category = ColorPainting, meta = (DisplayName = "Alpha"))
	bool bWriteAlpha = false;

	/** Keeps adding paint while the brush is held still, as if it moved slowly over the spot. Flow and Strength apply as when moving, a lower Flow (about 0.2) gives a gradual build-up. */
	UPROPERTY(EditAnywhere, Category = Brush)
	bool bAirbrush = false;

	/** How much of the stroke's opacity each dab adds. Lower values build up where the stroke overlaps itself. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (ClampMin = "0", ClampMax = "1"))
	float Flow = 0.5f;

	/** Distance between two dabs of a stroke, as a fraction of the brush radius. Lower values give a smoother stroke and cost more. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (DisplayName = "Spacing", UIMin = "0.05", UIMax = "2.0", ClampMin = "0.05", ClampMax = "2.0"))
	float DabSpacing = 0.25f;

	/** Only paint surfaces that face the same way as the surface under the brush. Shown as the checkbox of Backface Culling. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (InlineEditConditionToggle))
	bool bOnlyFrontFacing = true;

	/** When checked, surfaces turned further than this angle from the surface under the brush take no paint. Stops paint bleeding through thin geometry. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (DisplayName = "Backface Culling", ClampMin = "1", ClampMax = "180", EditCondition = "bOnlyFrontFacing"))
	float BackfaceAngle = 90.0f;

	/** Optional grayscale texture that shapes the brush. Hardness has no effect with one. */
	UPROPERTY(EditAnywhere, Category = TexturePainting, meta = (DisplayName = "Brush Alpha", TransientToolProperty))
	TObjectPtr<UTexture2D> Alpha = nullptr;

	/** Rotation of the brush alpha. */
	UPROPERTY(EditAnywhere, Category = TexturePainting, meta = (DisplayName = "Angle", ClampMin = "0", ClampMax = "360"))
	float AlphaAngle = 0.0f;

	/** Turns the brush alpha to follow the direction of the stroke. */
	UPROPERTY(EditAnywhere, Category = TexturePainting, meta = (DisplayName = "Follow Path"))
	bool bFollowPath = false;

	/** Texels painted past the edge of each UV island, to hide seams. */
	UPROPERTY(EditAnywhere, Category = TexturePainting, meta = (DisplayName = "Seam Gutter", ClampMin = "0", ClampMax = "2", UIMin = "0", UIMax = "2"))
	int32 SeamGutter = UE::MeshPaintingCore::GDefaultSeamGutterTexels;

	/**
	 * Paint selected Nanite meshes against a temporary full detail copy.
	 * Otherwise the fallback mesh is used which may miss some details for painting.
	 * Note that the first use for each mesh will be slow.
	 */
	UPROPERTY(EditAnywhere, Category = TexturePainting, meta = (TransientToolProperty))
	bool bUseFullDetailNaniteFallback = false;
};

/**
 * Base of the stroke based texture color paint tools, which differ only in the texture they paint.
 * The drag, the stroke and the fill are those of the base, this class adds what a texture stroke needs.
 */
UCLASS(MinimalAPI, Abstract)
class UMeshTextureStrokeToolBase : public UMeshPaintCoreStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshTextureStrokeToolBase();

	// Begin UMeshPaintStrokeToolBase Interface.
	/** Appends the mesh paint textures of the selection that have unsaved changes. */
	UE_API virtual void GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const override;
	UE_API virtual void SwapColors() override;
	// End UMeshPaintStrokeToolBase Interface.

protected:
	// Begin UMeshPaintCoreStrokeToolBase Interface.
	UE_API virtual TPimplPtr<FMeshPaintStroke> MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription) override;
	UE_API virtual FMeshPaintBrush MakeBrush() const override;
	UE_API virtual float GetDabSpacingFraction() const override;
	UE_API virtual bool IsAirbrushEnabled() const override;
	UE_API virtual bool ShouldFollowPath() const override;
	UE_API virtual bool TickTargets() override;
	UE_API virtual void OnTargetsRecaching(UE::MeshPaintingToolset::FMeshPaintSelection& InOutSelection) override;
	UE_API virtual void OnStrokeStarting() override;
	UE_API virtual void OnDabsApplied(TConstArrayView<FMeshPaintTraceHit> InHits) override;
	UE_API virtual void OnSessionReleased() override;
	UE_API virtual FText GetStartMessage() const override;
	UE_API virtual FText GetStrokeDescription() const override;
	UE_API virtual FText GetFillDescription() const override;
	// End UMeshPaintCoreStrokeToolBase Interface.

	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	// End UInteractiveTool Interface.

	// Begin IMeshPaintSelectionInterface Interface.
	UE_API virtual bool IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const override;
	// End IMeshPaintSelectionInterface Interface.

	UPROPERTY(Transient)
	TObjectPtr<UMeshTextureStrokeToolProperties> StrokeProperties;

private:
	/** Full detail duplicates of the selected Nanite meshes, see bUseFullDetailNaniteFallback. */
	TPimplPtr<FMeshPaintNaniteFallbackOverride> NaniteFallbackOverride;

	bool bNotifiedPaintWithoutPreview = false;
};

/** Paints the mesh paint textures of the selected components through the paint core. */
UCLASS(MinimalAPI)
class UMeshTextureStrokeTool : public UMeshTextureStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshTextureStrokeTool();

	// Begin UMeshPaintStrokeToolBase Interface.
	UE_API virtual void GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const override;
	UE_API virtual bool IsValidForSelection() const override;
	// End UMeshPaintStrokeToolBase Interface.

protected:
	UE_API virtual FMeshPaintCommitAction MakeCommitAction() const override;
};

#undef UE_API
