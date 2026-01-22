// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorGizmoElementShared.h"
#include "EditorGizmos/TransformGizmoInterfaces.h"

#include "GizmoElementScale.generated.h"

#define UE_API EDITORTRSGIZMO_API

UENUM(meta = (Bitflags, ShowFlags))
enum class EGizmoElementScaleShowFlags : uint32
{
	None = 0 UMETA(Hidden),
	DeltaLine = 1 << 0,
	DeltaLabel = 1 << 1,

	All = DeltaLine | DeltaLabel
};
ENUM_CLASS_FLAGS(EGizmoElementScaleShowFlags);

USTRUCT(MinimalAPI)
struct FGizmoElementScaleAxisStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementScaleAxisStyle();

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 1.0f))
	float AxisLength = 62.0f;

	UPROPERTY()
	float AxisLengthMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 1.0f))
	float AxisOffsetFromCenter = 20.0f;

	UPROPERTY()
	float HandleSizeMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float LineThickness = 1.5f;

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float HeadSize = 8.0f;
	
	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float UniformSize = 12.0f;

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (Bitmask))
	EGizmoElementScaleShowFlags ShowFlags = EGizmoElementScaleShowFlags::All;

	/** Optional delta line thickness. Uses LineThickness if not set. */
	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	TOptional<float> DeltaLineThickness;

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float DeltaLineDashSpacing = 4.0f;

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float DeltaLineDashGapSpacing = 4.0f;
	
	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	FGizmoPerStateValueLinearColor UniformColors;

	/** Overrides the default, if set. */
	UPROPERTY(EditAnywhere, Category = "Scale")
	TOptional<FText> DeltaOffsetTextPrefix;

	/** Overrides the default, if set. */
	UPROPERTY(EditAnywhere, Category = "Scale")
	TOptional<FText> DeltaPercentageTextPrefix;

	/** Overrides the default, if set. */
	UPROPERTY(EditAnywhere, Category = "Scale")
	TOptional<FText> DeltaOffsetTextSuffix;

	/** Overrides the default, if set. */
	UPROPERTY(EditAnywhere, Category = "Scale")
	TOptional<FText> DeltaPercentageTextSuffix;

	/** Background color/alpha of the text box. */
	UPROPERTY(EditAnywhere, Category = "Scale")
	FLinearColor DeltaTextBackgroundColor = FLinearColor(0.141f, 0.141f, 0.141f, 0.65f);

	UPROPERTY()
	TObjectPtr<UMaterialInterface> VertexColorMaterial;

	UPROPERTY()
	int32 NumSegments = 32;

	/** Gets the overridden prefix, or the default if not overriden. */
	UE_API const FText& GetDeltaTextPrefixForScaleType(const EGizmoTransformScaleType InScaleType) const;

	/** Gets the overridden suffix, or the default if not overriden. */
	UE_API const FText& GetDeltaTextSuffixForScaleType(const EGizmoTransformScaleType InScaleType) const;

	friend bool operator==(const FGizmoElementScaleAxisStyle& InLeft, const FGizmoElementScaleAxisStyle& InRight)
	{
		return static_cast<const FGizmoStyleBase&>(InLeft) == static_cast<const FGizmoStyleBase&>(InRight)
			&& InLeft.AxisLength == InRight.AxisLength
			&& InLeft.AxisLengthMultiplier == InRight.AxisLengthMultiplier
			&& InLeft.AxisOffsetFromCenter == InRight.AxisOffsetFromCenter
			&& InLeft.LineThickness == InRight.LineThickness
			&& InLeft.HeadSize == InRight.HeadSize
			&& InLeft.UniformSize == InRight.UniformSize
			&& InLeft.ShowFlags == InRight.ShowFlags
			&& InLeft.DeltaLineThickness == InRight.DeltaLineThickness
			&& InLeft.DeltaLineDashSpacing == InRight.DeltaLineDashSpacing
			&& InLeft.DeltaLineDashGapSpacing == InRight.DeltaLineDashGapSpacing
			&& InLeft.UniformColors == InRight.UniformColors
			&& InLeft.DeltaTextBackgroundColor == InRight.DeltaTextBackgroundColor
			&& InLeft.VertexColorMaterial == InRight.VertexColorMaterial
			&& InLeft.NumSegments == InRight.NumSegments;
	}

	friend bool operator!=(const FGizmoElementScaleAxisStyle& Lhs, const FGizmoElementScaleAxisStyle& RHS)
	{
		return !(Lhs == RHS);
	}
};

USTRUCT(MinimalAPI)
struct FGizmoElementScalePlanarStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementScalePlanarStyle();

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float OffsetFromOrigin = 50.0f;

	/** Width & Height */
	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float Size = 10.0f;

	/** Usually derived from a user setting, similar to AxisLengthMultiplier */
	UPROPERTY()
	float SizeMultiplier = 1.0f;

	/** Thickness/Depth */
	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float Thickness = 0.75f;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> VertexColorMaterial;
};

USTRUCT(MinimalAPI)
struct FGizmoElementScaleUniformStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UE_API FGizmoElementScaleUniformStyle();

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (ClampMin = 0.1f))
	float Size = 10.0f;
	
	/** Usually derived from a user setting, similar to AxisLengthMultiplier */
	UPROPERTY()
	float SizeMultiplier = 1.0f;
};

USTRUCT(MinimalAPI)
struct FGizmoElementScaleStyle : public FGizmoStyleBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Scale")
	FGizmoElementScaleAxisStyle AxisStyle;

	UPROPERTY(EditAnywhere, Category = "Scale")
	FGizmoElementScalePlanarStyle PlanarStyle;

	UPROPERTY(EditAnywhere, Category = "Scale")
	FGizmoElementScaleUniformStyle UniformStyle;

	UPROPERTY(EditAnywhere, Category = "Scale", meta = (Bitmask))
	EGizmoElementScaleShowFlags ShowFlags = EGizmoElementScaleShowFlags::All;
};

UENUM()
enum class EGizmoElementScaleDistanceSource : uint8
{
	FromObject = 0,		// From the object being scaled
	FromStart = 1,		// From the start input/cursor position
};

UENUM()
enum class EGizmoElementScaleDistanceType : uint8
{
	Linear = 0,		// Based on the linear distance from the distance source
	Directional = 1,	// Based on the distance along a specific direction
};

USTRUCT(MinimalAPI, Category = "Scale")
struct FGizmoElementScaleInteraction
{
	GENERATED_BODY()

	/** The amount is based on the distance to the reference point specified here. */
	UPROPERTY(EditAnywhere, Category = "Input")
	EGizmoElementScaleDistanceSource DistanceSource = EGizmoElementScaleDistanceSource::FromStart;

	/** The direction of the scale (+/-) is based on the metric below. */
	UPROPERTY(EditAnywhere, Category = "Input")
	EGizmoElementScaleDistanceType DistanceType = EGizmoElementScaleDistanceType::Directional;

	/** The drag direction corresponding with a scale increase. (1.0, 0.0) means left-to-right movement scales up, right-to-left scales down. Vertical movement wouldn't do anything.  */
	UPROPERTY(EditAnywhere, Category = "Input", meta = (DisplayName = "Drag Direction", EditCondition = "DistanceType == EGizmoElementScaleDistanceType::Directional"))
	FVector2D Direction = FVector2d(1.0f, 1.0f);

	/** If set, is used instead of the global setting (GEditor->UsePercentageBasedScaling()). */
	UPROPERTY(EditAnywhere, Category = "Input")
	TOptional<EGizmoTransformScaleType> ScaleType = EGizmoTransformScaleType::PercentageBased;

	UPROPERTY(EditAnywhere, Category = "Input")
	float Multiplier = 1.0f;

	/** Whether to allow a currently positive value to be dragged to negative, or vise versa. Only applicable/enforced with Percentage-based scaling. */
	UPROPERTY()
	bool bAllowSignFlip = true;

	UPROPERTY(EditAnywhere, Category = "Input", AdvancedDisplay)
	TOptional<float> MinimumScale = 0.0001f;

	/** Returns the overridden ScaleType if set, otherwise GEditor->UsePercentageBasedScaling(). */
	UE_API EGizmoTransformScaleType GetScaleType() const;
};

#undef UE_API
