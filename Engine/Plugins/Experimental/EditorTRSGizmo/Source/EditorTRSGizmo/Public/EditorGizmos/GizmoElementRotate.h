// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorGizmoElementShared.h"
#include "EditorGizmos/TransformGizmo.h"

#include "GizmoElementRotate.generated.h"

#define UE_API EDITORTRSGIZMO_API

UENUM(meta = (Bitflags, ShowFlags))
enum class EGizmoElementRotateShowFlags : uint32
{
	None = 0 UMETA(Hidden),
	DeltaArc = 1 << 0,
	DeltaLabel = 1 << 1,

	All = DeltaArc | DeltaLabel
};
ENUM_CLASS_FLAGS(EGizmoElementRotateShowFlags);

USTRUCT(MinimalAPI)
struct FGizmoElementRotateAxisStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementRotateAxisStyle();

	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (Bitmask))
	EGizmoElementRotateShowFlags ShowFlags = EGizmoElementRotateShowFlags::All;

	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 1.0f))
	float Radius = 70.0f;

	UPROPERTY()
	float RadiusMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.1f))
	float LineThickness = 0.625f;

	/** Origin Sphere radius. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.1f))
	float OriginRadius = 3.0f;

	/** Origin Sphere outline thickness. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.1f))
	float OriginLineThickness = 0.25f;

	/** Thickness of the line connecting the Origin to cursor location. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.1f))
	float OriginToCursorLineThickness = 0.25f;

	/** Dash length of the line connecting the Origin to cursor location. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.1f))
	float OriginToCursorLineDashSpacing = 2.0f;

	/** Dash gap length of the line connecting the Origin to cursor location. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.1f))
	float OriginToCursorLineDashGapSpacing = 2.0f;

	/** Color of the line connecting the Origin to cursor location. */
	UPROPERTY(EditAnywhere, Category = "Rotate")
	FLinearColor OriginToCursorLineColor = FLinearColor::Black;

	/** Fill opacity of the delta arc. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.0f, ClampMax = 1.0f))
	float DeltaFillOpacity = 0.4f;

	/** Stroke/line opacity of the delta arc. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.0f, ClampMax = 1.0f))
	float DeltaStrokeOpacity = 1.0f;

	/** Hue(R) offsets, Saturation and Value (G, B) multiply. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (HideAlphaChannel))
	FLinearColor DeltaFillHSVModifier = FLinearColor(0.0f, 0.5f, 2.0f, 1.0f);

	/** Background color/alpha of the text box. */
	UPROPERTY(EditAnywhere, Category = "Rotate")
	FLinearColor DeltaTextBackgroundColor = FLinearColor(0.141f, 0.141f, 0.141f, 0.65f);

	/** Cursor color. */
	UPROPERTY(EditAnywhere, Category = "Rotate")
	FLinearColor CursorColor = FLinearColor::Black;

	UPROPERTY()
	int32 NumSegments = 64;

	UPROPERTY()
	int32 NumInnerSlices = 8;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> DeltaMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> VertexColorMaterial;

	friend bool operator==(const FGizmoElementRotateAxisStyle& InLeft, const FGizmoElementRotateAxisStyle& InRight)
	{
		return static_cast<const FGizmoStyleBase&>(InLeft) == static_cast<const FGizmoStyleBase&>(InRight)
			&& InLeft.ShowFlags == InRight.ShowFlags
			&& InLeft.Radius == InRight.Radius
			&& InLeft.RadiusMultiplier == InRight.RadiusMultiplier
			&& InLeft.LineThickness == InRight.LineThickness
			&& InLeft.OriginRadius == InRight.OriginRadius
			&& InLeft.OriginLineThickness == InRight.OriginLineThickness
			&& InLeft.OriginToCursorLineThickness == InRight.OriginToCursorLineThickness
			&& InLeft.OriginToCursorLineDashSpacing == InRight.OriginToCursorLineDashSpacing
			&& InLeft.OriginToCursorLineDashGapSpacing == InRight.OriginToCursorLineDashGapSpacing
			&& InLeft.OriginToCursorLineColor == InRight.OriginToCursorLineColor
			&& InLeft.DeltaFillOpacity == InRight.DeltaFillOpacity
			&& InLeft.DeltaStrokeOpacity == InRight.DeltaStrokeOpacity
			&& InLeft.DeltaFillHSVModifier == InRight.DeltaFillHSVModifier
			&& InLeft.DeltaTextBackgroundColor == InRight.DeltaTextBackgroundColor
			&& InLeft.CursorColor == InRight.CursorColor
			&& InLeft.NumSegments == InRight.NumSegments
			&& InLeft.NumInnerSlices == InRight.NumInnerSlices
			&& InLeft.DeltaMaterial == InRight.DeltaMaterial
			&& InLeft.VertexColorMaterial == InRight.VertexColorMaterial;
	}

	friend bool operator!=(const FGizmoElementRotateAxisStyle& InLeft, const FGizmoElementRotateAxisStyle& InRight)
	{
		return !(InLeft == InRight);
	}
};

USTRUCT(MinimalAPI)
struct FGizmoElementRotateArcballStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementRotateArcballStyle();

	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 1.0f))
	float Radius = 70.0f;
};

USTRUCT(MinimalAPI)
struct FGizmoElementRotateStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Rotate")
	FGizmoElementRotateAxisStyle AxisStyle;

	UPROPERTY(EditAnywhere, Category = "Rotate")
	FGizmoElementRotateArcballStyle ArcballStyle;

	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (Bitmask))
	EGizmoElementRotateShowFlags ShowFlags = EGizmoElementRotateShowFlags::All;

	/** Offset from RotateCircleRadius. */
	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (ClampMin = 0.01f))
	float ScreenSpaceRadiusOffset = 12.6f;

	UPROPERTY(EditAnywhere, Category = "Rotate", meta = (HideAlphaChannel))
	FLinearColor ScreenSpaceCircleColor = FLinearColor(0.9f, 0.9f, 0.9f);
};

USTRUCT(MinimalAPI, Category = "Rotate")
struct FGizmoElementRotateInteraction
{
	GENERATED_BODY()

	/** Optionally override the project level setting. */
	UPROPERTY(EditAnywhere, Category = "Input")
	TOptional<TEnumAsByte<EAxisRotateMode::Type>> DefaultRotateMode;

	/**
	 * The explicit drag direction corresponding with view-relative rotation. (1.0, 0.0) means left-to-right movement rotates clockwise, right-to-left moves counter-clockwise. Vertical movement wouldn't do anything.
	 * Only applicable to Pull rotation.
	 * If not set, uses a "pull-string" approach where the direction is determined by the cursor position relative to the origin.
	 */
	UPROPERTY(EditAnywhere, Category = "Input", meta = (DisplayName = "Drag Direction"))
	TOptional<FVector2D> Direction;

	UPROPERTY(EditAnywhere, Category = "Input")
	float PullMultiplier = 0.25f;

	UPROPERTY(EditAnywhere, Category = "Input")
	float ArcMultiplier = 1.0f;
};

#undef UE_API
