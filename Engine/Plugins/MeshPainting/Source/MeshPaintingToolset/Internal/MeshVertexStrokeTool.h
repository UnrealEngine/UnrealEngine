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
#include "MeshPaintStrokeToolBase.h"
#include "MeshPaintToolTypes.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshVertexStrokeTool.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class IMeshPaintComponentAdapter;
class IToolsContextRenderAPI;
class UMeshComponent;
struct FToolBuilderState;

/** Builder for the stroke based vertex color paint tool. */
UCLASS(MinimalAPI)
class UMeshVertexColorStrokeToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

/** Builder for the stroke based vertex weight paint tool. */
UCLASS(MinimalAPI)
class UMeshVertexWeightStrokeToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

/**
 * Properties shared by the stroke based vertex paint tools.
 * Radius, strength and hardness come from the brush base. Strength is the opacity of a whole stroke.
 * Not abstract, though no tool uses it as it is: the settings of each class of the hierarchy are kept in an object of that class.
 */
UCLASS(MinimalAPI)
class UMeshVertexStrokeToolProperties : public UMeshPaintStrokeBrushProperties
{
	GENERATED_BODY()

public:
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

	/** When unchecked, LOD 0 is painted and each stroke is propagated to the other LODs when it ends, which overwrites colors painted on a specific LOD. Shown as the checkbox of LOD Index. */
	UPROPERTY(EditAnywhere, Category = VertexPainting, meta = (InlineEditConditionToggle, TransientToolProperty))
	bool bPaintOnSpecificLOD = false;

	/** The only LOD that is painted, and shown while the tool is active. */
	UPROPERTY(EditAnywhere, Category = VertexPainting, meta = (DisplayName = "LOD Index", UIMin = "0", ClampMin = "0", EditCondition = "bPaintOnSpecificLOD", TransientToolProperty))
	int32 LODIndex = 0;

	/** Draws a point on every vertex of the painted meshes that is within the brush radius. Shown as the checkbox of Vertex Preview Size. */
	UPROPERTY(EditAnywhere, Category = VertexPainting, meta = (InlineEditConditionToggle))
	bool bShowVertices = false;

	/** Size of the points drawn on the vertices within the brush radius. */
	UPROPERTY(EditAnywhere, Category = VertexPainting, meta = (UIMin = "0", ClampMin = "0", EditCondition = "bShowVertices"))
	float VertexPreviewSize = 6.0f;
};

/** Properties of the stroke based vertex color paint tool. */
UCLASS(MinimalAPI)
class UMeshVertexColorStrokeToolProperties : public UMeshVertexStrokeToolProperties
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
};

/** Properties of the stroke based vertex weight paint tool. */
UCLASS(MinimalAPI)
class UMeshVertexWeightStrokeToolProperties : public UMeshVertexStrokeToolProperties
{
	GENERATED_BODY()

public:
	/** How many textures the material blends, which decides the vertex color channels that hold the weights. */
	UPROPERTY(EditAnywhere, Category = WeightPainting)
	EMeshPaintWeightTypes TextureWeightType = EMeshPaintWeightTypes::AlphaLerp;

	/** Texture whose weight the brush paints. Limited to the number of textures. */
	UPROPERTY(EditAnywhere, Category = WeightPainting)
	EMeshPaintTextureIndex PaintTextureWeightIndex = EMeshPaintTextureIndex::TextureOne;

	/** Texture whose weight is painted by a stroke that starts with Shift held. Limited to the number of textures. */
	UPROPERTY(EditAnywhere, Category = WeightPainting)
	EMeshPaintTextureIndex EraseTextureWeightIndex = EMeshPaintTextureIndex::TextureTwo;
};

/**
 * Base of the stroke based vertex paint tools, which differ in the colors they paint.
 * Strokes paint the vertex colors of the selected components on the CPU: LOD 0 with the result propagated to the other
 * LODs, or one LOD only, which the components are then forced to show while the tool is active.
 */
UCLASS(MinimalAPI, Abstract)
class UMeshVertexStrokeToolBase : public UMeshPaintCoreStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshVertexStrokeToolBase();

	/** Steps the painted LOD up or down, wrapping around. Does nothing unless a specific LOD is painted. */
	UE_API void CycleMeshLODs(const int32 InDirection);

	/** Whether strokes paint one LOD only. */
	UE_API bool IsPaintingSpecificLOD() const;

	// Begin UMeshPaintStrokeToolBase Interface.
	UE_API virtual void GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const override;
	UE_API virtual bool IsValidForSelection() const override;
	// End UMeshPaintStrokeToolBase Interface.

	// Begin UMeshPaintCoreStrokeToolBase Interface.
	UE_API virtual int32 GetPaintLODIndex() const override;
	// End UMeshPaintCoreStrokeToolBase Interface.

protected:
	/** Sets the paint color, the erase color and the channels of a brush from the tool's settings. */
	virtual void SetBrushColors(FMeshPaintBrush& InOutBrush) const PURE_VIRTUAL(UMeshVertexStrokeToolBase::SetBrushColors, );

	// Begin UMeshPaintCoreStrokeToolBase Interface.
	UE_API virtual TPimplPtr<FMeshPaintStroke> MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription) override;
	UE_API virtual FMeshPaintBrush MakeBrush() const override;
	UE_API virtual float GetDabSpacingFraction() const override;
	UE_API virtual bool IsAirbrushEnabled() const override;
	UE_API virtual bool TickTargets() override;
	UE_API virtual void OnTargetsRecached() override;
	UE_API virtual void OnSessionReleased() override;
	// End UMeshPaintCoreStrokeToolBase Interface.

	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	UE_API virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	// End UInteractiveTool Interface.

	// Begin IMeshPaintSelectionInterface Interface.
	UE_API virtual bool IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const override;
	// End IMeshPaintSelectionInterface Interface.

	UPROPERTY(Transient)
	TObjectPtr<UMeshVertexStrokeToolProperties> VertexProperties;

private:
	/** A component the tool forced to show the painted LOD at some point, with what it was forced to before. Kept until the tool ends. */
	struct FForcedComponent
	{
		TWeakObjectPtr<UMeshComponent> Component;
		int32 PreviousForcedLOD = 0;
	};

	/** Highest LOD every selected component has. */
	int32 GetMaxLODIndexToPaint() const;

	/**
	 * Makes the targets show the painted LOD when a specific LOD is painted, and gives back the LOD choice of every other component the tool forced.
	 * Run on every tick: the undo of a stroke also brings back the forced LOD the component had when the stroke was recorded.
	 */
	void UpdateForcedLODs();

	TArray<FForcedComponent> ForcedComponents;

	/** The LOD settings the strokes, the trace and the forced display currently follow. A change of the properties is taken on the next tick. */
	int32 PaintLODIndex = 0;
	bool bPaintSpecificLOD = false;
};

/** Paints the vertex colors of the selected components through the paint core. */
UCLASS(MinimalAPI)
class UMeshVertexColorStrokeTool : public UMeshVertexStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshVertexColorStrokeTool();

	// Begin UMeshPaintCoreStrokeToolBase Interface.
	UE_API virtual void SwapColors() override;
	// End UMeshPaintCoreStrokeToolBase Interface.

protected:
	// Begin UMeshVertexStrokeToolBase Interface.
	UE_API virtual void SetBrushColors(FMeshPaintBrush& InOutBrush) const override;
	// End UMeshVertexStrokeToolBase Interface.

	// Begin UMeshPaintCoreStrokeToolBase Interface.
	UE_API virtual FText GetStartMessage() const override;
	UE_API virtual FText GetStrokeDescription() const override;
	UE_API virtual FText GetFillDescription() const override;
	// End UMeshPaintCoreStrokeToolBase Interface.

	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	// End UInteractiveTool Interface.

	UPROPERTY(Transient)
	TObjectPtr<UMeshVertexColorStrokeToolProperties> ColorProperties;
};

/**
 * Paints texture blend weights into the vertex colors of the selected components through the paint core.
 * A stroke moves the weights toward the painted texture having all the weight, in the channels that hold weights.
 */
UCLASS(MinimalAPI)
class UMeshVertexWeightStrokeTool : public UMeshVertexStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshVertexWeightStrokeTool();

	// Begin UMeshPaintCoreStrokeToolBase Interface.
	/** Swaps the painted texture and the erased texture. */
	UE_API virtual void SwapColors() override;
	// End UMeshPaintCoreStrokeToolBase Interface.

protected:
	// Begin UMeshVertexStrokeToolBase Interface.
	UE_API virtual void SetBrushColors(FMeshPaintBrush& InOutBrush) const override;
	// End UMeshVertexStrokeToolBase Interface.

	// Begin UMeshPaintCoreStrokeToolBase Interface.
	UE_API virtual FText GetStartMessage() const override;
	UE_API virtual FText GetStrokeDescription() const override;
	UE_API virtual FText GetFillDescription() const override;
	// End UMeshPaintCoreStrokeToolBase Interface.

	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	// End UInteractiveTool Interface.

	UPROPERTY(Transient)
	TObjectPtr<UMeshVertexWeightStrokeToolProperties> WeightProperties;
};

#undef UE_API
