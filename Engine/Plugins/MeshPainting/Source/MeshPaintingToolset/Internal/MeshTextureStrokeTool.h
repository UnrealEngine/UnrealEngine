// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "InteractiveToolBuilder.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Math/Ray.h"
#include "Math/Vector.h"
#include "MeshPaintCore.h"
#include "MeshPaintDabPlacement.h"
#include "MeshPaintInteractions.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintStrokeToolBase.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshTextureStrokeTool.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class FMeshPaintNaniteFallbackOverride;
class IMeshPaintComponentAdapter;
class UMeshComponent;
class UMeshPaintingSubsystem;
class UTexture;
class UTexture2D;
enum class EToolShutdownType : uint8;
struct FToolBuilderState;

namespace UE::MeshPaintingCore
{
	class FMeshPaintSession;
}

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

	/** How much of the stroke's opacity each dab adds. Lower values build up where the stroke overlaps itself. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (ClampMin = "0", ClampMax = "1"))
	float Flow = 1.0f;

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
 * A drag is one stroke: dabs are spaced by distance along the surface, the stroke is shown while it is painted
 * and it is committed as one undo step when the drag ends.
 */
UCLASS(MinimalAPI, Abstract)
class UMeshTextureStrokeToolBase : public UMeshPaintStrokeToolBase, public IMeshPaintSelectionInterface
{
	GENERATED_BODY()

public:
	UE_API UMeshTextureStrokeToolBase();

	/** Appends the mesh paint textures of the selection that have unsaved changes, for the Save action. */
	UE_API virtual void GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const;

	/** Swaps the paint color and the erase color. */
	UE_API void SwapColors();

	/** Fills the painted textures of the selection with the paint color at the brush strength, as one undo step. Does nothing during a drag. */
	UE_API void FillSelection();

protected:
	/**
	 * Starts the stroke of a drag or a fill on the tool's kind of target. Null when there is nothing to paint.
	 * An override may cancel the running stroke and release a preview, so callers must not hold a stroke across the call.
	 */
	UE_API virtual TPimplPtr<FMeshPaintStroke> MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription);

	/** Whether a paintable component of the selection is a target of the tool. */
	UE_API virtual bool IsTargetComponent(UMeshComponent* InComponent, TSharedPtr<IMeshPaintComponentAdapter> const& InAdapter) const;

	/** Called after the targets were rebuilt from the selection. */
	UE_API virtual void OnTargetsRecached();

	/** Shown when the tool starts. */
	UE_API virtual FText GetStartMessage() const;

	TArray<UMeshComponent*> GetTargetComponents() const;
	/** Drops the paint of the running stroke, if there is one. */
	void CancelStroke();

	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	UE_API virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void OnTick(float DeltaTime) override;
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	// End UInteractiveTool Interface.

	// Begin UMeshPaintStrokeToolBase Interface.
	UE_API virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) override;
	UE_API virtual void OnBeginDrag(const FRay& Ray) override;
	UE_API virtual void OnUpdateDrag(const FRay& Ray) override;
	UE_API virtual void OnEndDrag(const FRay& Ray) override;
	UE_API virtual void OnCancelDrag() override;
	UE_API virtual void OnUpdateModifierState(int ModifierID, bool bIsOn) override;
	UE_API virtual bool HitTest(const FRay& Ray, FHitResult& OutHit) override;
	UE_API virtual double EstimateMaximumTargetDimension() override;
	// End UMeshPaintStrokeToolBase Interface.

	// Begin IMeshPaintSelectionInterface Interface.
	UE_API virtual bool IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const override;
	virtual bool AllowsMultiselect() const override { return true; }
	// End IMeshPaintSelectionInterface Interface.

	UPROPERTY(Transient)
	TObjectPtr<UMeshTextureStrokeToolProperties> StrokeProperties;

	/** Paint adapters and preview state shared by the strokes and the hover trace. Lives from Setup to Shutdown. */
	TPimplPtr<UE::MeshPaintingCore::FMeshPaintSession> Session;

	/** The stroke of the current drag. */
	TPimplPtr<FMeshPaintStroke> Stroke;

	/** Components of the selection that can be painted by the tool. */
	TArray<TWeakObjectPtr<UMeshComponent>> TargetComponents;

private:
	/** Rebuilds the list of paint targets from the selection and drops the paint geometry built for the old one. */
	void RecacheTargets(UMeshPaintingSubsystem& InOutSubsystem);

	FMeshPaintBrush MakeBrush() const;
	double GetDabSpacing() const;
	/** Reads the view up from the current view state, so it follows the camera during a drag. */
	UE::MeshPaintingToolset::FMeshPaintDabOrientation GetDabOrientation() const;

	/** Traces the rays against the paint targets. Returns one hit per ray. */
	TArray<FMeshPaintTraceHit> TraceRays(TConstArrayView<FRay> InRays);

	/** Turns the cursor move since the last call into dabs of the running stroke. At the end of the stroke the dab still waiting for a direction is applied too. */
	void ApplyPendingInput(const bool bInEndOfStroke = false);
	void EndStroke();
	void NotifyIfPaintedWithoutPreview(TConstArrayView<FMeshPaintTraceHit> InHits);
	/** Traces a new cursor ray of the drag, and the rays between the last one and it, and appends the hits in drag order. */
	void TraceTowardRay(FRay const& InNewRay, const double InSpacing, TArray<FMeshPaintTraceHit>& InOutHits);

	/** Full detail duplicates of the selected Nanite meshes, see bUseFullDetailNaniteFallback. */
	TPimplPtr<FMeshPaintNaniteFallbackOverride> NaniteFallbackOverride;

	UE::MeshPaintingToolset::FMeshPaintDabPlacer DabPlacer;

	/** Newest cursor ray of the drag that is not turned into dabs yet. */
	/** Cursor rays of the drag since the last tick, in order. Using all of them keeps the stroke on the path of the cursor at any frame rate. */
	TArray<FRay> PendingRays;
	/** Cursor ray the dabs were placed up to. */
	FRay LastRay;
	FVector LastHitLocation = FVector::ZeroVector;
	/** Distance along the cursor ray of the last surface hit of the drag. Estimates how far the cursor moved while it is off the mesh. */
	double LastHitDistance = 0.0;
	bool bHasLastRay = false;
	bool bLastRayHit = false;
	/** A drag is running, even after Escape dropped its stroke. Escape is captured while this is set. */
	bool bInDrag = false;
	/** Shift was held when the drag started. */
	bool bStrokeErases = false;
	/** The cursor is over a paint target. */
	bool bBrushOnSurface = false;
	bool bNotifiedPaintWithoutPreview = false;
};

/** Paints the mesh paint textures of the selected components through the paint core. */
UCLASS(MinimalAPI)
class UMeshTextureStrokeTool : public UMeshTextureStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshTextureStrokeTool();
};

#undef UE_API
