// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorGizmos/EditorGizmoElementShared.h"
#include "UObject/ObjectPtr.h"

#include "GizmoElementTranslate.generated.h"

#define UE_API EDITORTRSGIZMO_API

UENUM(meta = (Bitflags, ShowFlags))
enum class EGizmoElementTranslateShowFlags : uint32
{
	None = 0 UMETA(Hidden),
	DeltaLine = 1 << 0,
	DeltaLabel = 1 << 1,
	DeltaOrigin = 1 << 2,

	All = DeltaLine | DeltaLabel | DeltaOrigin
};
ENUM_CLASS_FLAGS(EGizmoElementTranslateShowFlags);

USTRUCT(MinimalAPI)
struct FGizmoElementTranslateAxisStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementTranslateAxisStyle();

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 1.0f))
	float AxisLength = 49.0f;

	UPROPERTY()
	float AxisLengthMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 1.0f))
	float AxisOffsetFromCenter = 20.0f;

	UPROPERTY()
	float HandleSizeMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float LineThickness = 1.5f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float ArrowSizeMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float ArrowHeight = 20.0f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float ArrowRadius = 5.0f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (Bitmask))
	EGizmoElementTranslateShowFlags ShowFlags = EGizmoElementTranslateShowFlags::All;

	/** Background color/alpha of the text box. */
	UPROPERTY(EditAnywhere, Category = "Translate")
	FLinearColor DeltaTextBackgroundColor = FLinearColor(0.141f, 0.141f, 0.141f, 0.65f);

	UPROPERTY()
	TObjectPtr<UMaterialInterface> VertexColorMaterial;

	UPROPERTY()
	int32 NumSegments = 32;

	friend bool operator==(const FGizmoElementTranslateAxisStyle& InLeft, const FGizmoElementTranslateAxisStyle& InRight)
	{
		return static_cast<const FGizmoStyleBase&>(InLeft) == static_cast<const FGizmoStyleBase&>(InRight)
			&& InLeft.AxisLength == InRight.AxisLength
			&& InLeft.AxisLengthMultiplier == InRight.AxisLengthMultiplier
			&& InLeft.AxisOffsetFromCenter == InRight.AxisOffsetFromCenter
			&& InLeft.HandleSizeMultiplier == InRight.HandleSizeMultiplier
			&& InLeft.LineThickness == InRight.LineThickness
			&& InLeft.ArrowSizeMultiplier == InRight.ArrowSizeMultiplier
			&& InLeft.ArrowHeight == InRight.ArrowHeight
			&& InLeft.ArrowRadius == InRight.ArrowRadius
			&& InLeft.ShowFlags == InRight.ShowFlags
			&& InLeft.DeltaTextBackgroundColor == InRight.DeltaTextBackgroundColor
			&& InLeft.VertexColorMaterial == InRight.VertexColorMaterial
			&& InLeft.NumSegments == InRight.NumSegments;
	}

	friend bool operator!=(const FGizmoElementTranslateAxisStyle& InLeft, const FGizmoElementTranslateAxisStyle& InRight)
	{
		return !(InLeft == InRight);
	}
};

USTRUCT(MinimalAPI)
struct FGizmoElementTranslatePlanarStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementTranslatePlanarStyle();

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float OffsetFromOrigin = 50.0f;

	/** Width & Height */
	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float Size = 10.0f;

	/** Usually derived from a user setting, similar to AxisLengthMultiplier */
	UPROPERTY()
	float SizeMultiplier = 1.0f;

	/** Thickness/Depth */
	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float Thickness = 0.75f;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> VertexColorMaterial;
};

USTRUCT(MinimalAPI)
struct FGizmoElementTranslateUniformStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementTranslateUniformStyle();

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float Size = 12.0f;

	/** Usually derived from a user setting, similar to AxisLengthMultiplier */
	UPROPERTY()
	float SizeMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float LineThickness = 1.5f;
};

USTRUCT(MinimalAPI)
struct FGizmoElementTranslateStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Translate")
	FGizmoElementTranslateAxisStyle AxisStyle;

	UPROPERTY(EditAnywhere, Category = "Translate")
	FGizmoElementTranslatePlanarStyle PlanarStyle;

	UPROPERTY(EditAnywhere, Category = "Translate")
	FGizmoElementTranslateUniformStyle UniformStyle;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (Bitmask))
	EGizmoElementTranslateShowFlags ShowFlags = EGizmoElementTranslateShowFlags::All;

	/** Origin Sphere radius. */
	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float OriginRadius = 1.5f;

	/** Origin Sphere outline thickness. */
	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float OriginLineThickness = 0.5f;

	/** Optional delta line thickness. Uses LineThickness if not set. */
	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	TOptional<float> DeltaLineThickness;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float DeltaLineDashSpacing = 4.0f;

	UPROPERTY(EditAnywhere, Category = "Translate", meta = (ClampMin = 0.1f))
	float DeltaLineDashGapSpacing = 4.0f;
};

USTRUCT(MinimalAPI, Category = "Translate")
struct FGizmoElementTranslateInteraction
{
	GENERATED_BODY()

public:
	/**
	 * The explicit drag direction corresponding with view-relative translation. (1.0, 0.0) means left-to-right movement moves positively, right-to-left moves negatively. Vertical movement wouldn't do anything.
	 * Only applicable to indirect manipulation.
	 * If not set, the screen-space direction of the selected axis is used.
	 */
	UPROPERTY(EditAnywhere, Category = "Input", meta = (DisplayName = "Drag Direction"))
	TOptional<FVector2D> Direction;
};

#undef UE_API
