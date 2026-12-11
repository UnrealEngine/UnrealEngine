// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "DataflowRendering/DataflowRenderableTypeUtils.h"
#include "Curves/LinearColorRamp.h"
#include "UObject/ObjectPtr.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"

#include "DataflowSamplerRenderableType.generated.h"

UENUM(BlueprintType)
enum class EDataflowSamplerRenderSettings3DDisplay : uint8
{
	Slicing UMETA(DisplayName = "Slicing"),
	Range UMETA(DisplayName = "Range"),
	Bounds UMETA(DisplayName = "Bounds")
};

UENUM(BlueprintType)
enum class EDataflowSamplerRenderSettingsBoundsMethod : uint8
{
	Corner UMETA(DisplayName = "Corner"),
	Center UMETA(DisplayName = "Center")
};

UENUM(BlueprintType)
enum class EDataflowSamplerRenderSettings3DRangeOperation : uint8
{
	Larger UMETA(DisplayName = "Value > Threshold1"),
	Smaller UMETA(DisplayName = "Value < Threshold1"),
	Equal UMETA(DisplayName = "Value == Threshold1"),
	Between UMETA(DisplayName = "Threshold1 < Value < Threshold2"),
};

UENUM(BlueprintType)
enum class EDataflowSamplerRenderSettingsSamplerDisplayType : uint8
{
	DisplayType_2D UMETA(DisplayName = "2D"),
	DisplayType_3D UMETA(DisplayName = "3D")
};

// ---------------------------------------------------------------------------------------------------------------

USTRUCT()
struct FDataflowSamplerRenderBoundsSettings
{
	GENERATED_BODY()

	/** Override the sampler's specified render bounds and use the Center end Extent instead */
	UPROPERTY(EditAnywhere, Category = "Render Bounds")
	bool bOverrideBounds = false;

	/** Center of the render bounds */
	UPROPERTY(EditAnywhere, Category = "Render Bounds", meta = (EditCondition = bOverrideBounds, EditConditionHides))
	FVector Center = FVector(0.f);

	/** Extent of the render bounds */
	UPROPERTY(EditAnywhere, Category = "Render Bounds", meta = (UIMin = 0.01f, ClampMin = 0.01f, EditCondition = bOverrideBounds, EditConditionHides))
	FVector Extent = FVector(50.0f);
};

// ---------------------------------------------------------------------------------------------------------------

USTRUCT()
struct FDataflowFloatSamplerPointsSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = true;

	/** Distance between the displayed points on the plane */
	UPROPERTY(EditAnywhere, Category = "Points", meta = (UIMin = 0.01f, ClampMin = 0.01f, EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float PointSeparation = 3.f;

	/** Size of the displayed points */
	UPROPERTY(EditAnywhere, Category = "Points", meta = (UIMin = 0.01f, ClampMin = 0.01f, EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float Size = 5.0f;
};

USTRUCT()
struct FDataflowSamplerSliceSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = true;

	/** Override the sampler's specified plane */
	UPROPERTY(EditAnywhere, Category = "Slice", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	bool bOverridePlane = false;

	/** Plane orientation for the visualization */
	UPROPERTY(EditAnywhere, Category = "Slice", meta = (EditCondition = "bVisible && bOverridePlane", EditConditionHides, HideEditConditionToggle))
	EDataflowSamplerRenderSettingsSlicePlane Plane = EDataflowSamplerRenderSettingsSlicePlane::XYPlane;

	/** Relative offset of the plane inside the render bounds. The offset value is beetween -1 and 1 */
	UPROPERTY(EditAnywhere, Category = "Slice", meta = (ClampMin = "-1", ClampMax = "1", EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float Offset = 0.f;
};

USTRUCT()
struct FDataflowSamplerColorSettings
{
	GENERATED_BODY()

	FDataflowSamplerColorSettings();

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = true;

	/** Attribute minimum value for coloring. This value represents the minimum color on the color ramp */
	UPROPERTY(EditAnywhere, Category = "Color", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float Min = 0.f;

	/** Attribute maximum value for coloring. This value represents the maximum color on the color ramp */
	UPROPERTY(EditAnywhere, Category = "Color", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float Max = 1.f;

	/** Color ramp specifiyng the color for displayed points using a single value attribute */
	UPROPERTY(EditAnywhere, Category = "Color", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle, ColorRampDefaultPreset = "HueSpectrum"))
	FLinearColorRamp ColorRamp;
};

USTRUCT()
struct FDataflowFloatSampler2DSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Points", meta = (ShowOnlyInnerProperties))
	FDataflowFloatSamplerPointsSettings Points;

	UPROPERTY(EditAnywhere, Category = "Slice", meta = (ShowOnlyInnerProperties))
	FDataflowSamplerSliceSettings Slice;

	UPROPERTY(EditAnywhere, Category = "Slice", meta = (HideAlphaChannel, ShowOnlyInnerProperties))
	FDataflowSamplerColorSettings Color;
};

// ---------------------------------------------------------------------------------------------------------------

USTRUCT()
struct FDataflowFloatSampler3DRangeSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = false;

	/** Range operation */
	UPROPERTY(EditAnywhere, Category = "Range", meta = (DisplayName = "Range Operation", EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	EDataflowSamplerRenderSettings3DRangeOperation RangeOperation = EDataflowSamplerRenderSettings3DRangeOperation::Larger;

	/** Threshold value for single threshold operations */
	UPROPERTY(EditAnywhere, Category = "Range", meta = (DisplayName = "Threshold1", EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float Threshold1 = 0.f;

	/** Second threshold value for double threshold operations */
	UPROPERTY(EditAnywhere, Category = "Range", meta = (DisplayName = "Threshold2", EditCondition = "bVisible && RangeOperation == EDataflowSamplerRenderSettings3DRangeOperation::Between", EditConditionHides, HideEditConditionToggle))
	float Threshold2 = 1.f;
};

USTRUCT()
struct FDataflowFloatSampler3DBoundsSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = false;

	/** Bounds method */
	UPROPERTY(EditAnywhere, Category = "Bounds", meta = (DisplayName = "Bounds Operation", EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	EDataflowSamplerRenderSettingsBoundsMethod Bounds = EDataflowSamplerRenderSettingsBoundsMethod::Center;

	/** Bounds offset */
	UPROPERTY(EditAnywhere, Category = "Bounds", meta = (DisplayName = "Offset", ClampMin = "0", ClampMax = "1", EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float BoundsOffset = 0.7f;
};

USTRUCT()
struct FDataflowFloatSampler3DSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Display", meta = (DisplayName = "Method"))
	EDataflowSamplerRenderSettings3DDisplay DisplayType = EDataflowSamplerRenderSettings3DDisplay::Slicing;

	UPROPERTY(EditAnywhere, Category = "Points", meta = (ShowOnlyInnerProperties, DisplayPriority = 10))
	FDataflowFloatSamplerPointsSettings Points3D;

	UPROPERTY(EditAnywhere, Category = "Slice", meta = (ShowOnlyInnerProperties, DisplayPriority = 9))
	FDataflowSamplerSliceSettings Slice3D;

	UPROPERTY(EditAnywhere, Category = "Range", meta = (ShowOnlyInnerProperties, DisplayPriority = 8))
	FDataflowFloatSampler3DRangeSettings Range;

	UPROPERTY(EditAnywhere, Category = "Bounds", meta = (ShowOnlyInnerProperties, DisplayPriority = 7))
	FDataflowFloatSampler3DBoundsSettings Bounds;

	UPROPERTY(EditAnywhere, Category = "Color", meta = (HideAlphaChannel, ShowOnlyInnerProperties, DisplayPriority = 6))
	FDataflowSamplerColorSettings Color3D;
};

// ---------------------------------------------------------------------------------------------------------------

UCLASS(MinimalAPI, AutoExpandCategories = "", meta = (DataflowVisibilityProperty = "bRender"))
class UDataflowFloatSamplerRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowFloatSamplerRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	/** Disable rendering */
	UPROPERTY(EditAnywhere, Category = "Display", meta = (DisplayName = "Show Sampler"))
	bool bRender = true;

	UPROPERTY(EditAnywhere, Category = "Display", meta = (EditCondition = "bRender"))
	EDataflowSamplerRenderSettingsSamplerDisplayType DisplayType = EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_2D;

	UPROPERTY(EditAnywhere, Category = "Render Bounds", meta = (ShowOnlyInnerProperties))
	FDataflowSamplerRenderBoundsSettings RenderBounds;

	UPROPERTY(EditAnywhere, Category = "Settings2D", meta = (ShowOnlyInnerProperties))
	FDataflowFloatSampler2DSettings Settings2D;

	UPROPERTY(EditAnywhere, Category = "Settings3D", meta = (ShowOnlyInnerProperties))
	FDataflowFloatSampler3DSettings Settings3D;

private:
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	void UpdateVisibility();
};

// ---------------------------------------------------------------------------------------------------------------

USTRUCT()
struct FDataflowVectorSamplerPointsSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = true;

	UPROPERTY(EditAnywhere, Category = "Points", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	bool bShowPoints = true;

	/** Distance between the displayed points on the plane */
	UPROPERTY(EditAnywhere, Category = "Points", meta = (UIMin = 0.01f, ClampMin = 0.01f, EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float PointSeparation = 3.f;

	/** Size of the displayed points */
	UPROPERTY(EditAnywhere, Category = "Points", meta = (UIMin = 0.01f, ClampMin = 0.01f, EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float Size = 5.0f;
};

USTRUCT()
struct FDataflowVectorSamplerVectorSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = true;

	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	bool bShowVectors = true;

	/** Scalar applied to the vectors */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float LengthScalar = 1.f;

	/** Clamp the length of the vectors */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	bool bClampLength = false;

	/** Min value for the clamp */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = "bClampLength && bVisible", EditConditionHides, HideEditConditionToggle))
	float LengthMin = 1.f;

	/** Max value for the clamp */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = "bClampLength && bVisible", EditConditionHides, HideEditConditionToggle))
	float LengthMax = 10.f;

	/** Line thickness of the displayed vectors */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float LineThickness = 2.f;
};

USTRUCT()
struct FDataflowVectorSampler2DSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Points", meta = (ShowOnlyInnerProperties))
	FDataflowVectorSamplerPointsSettings Points;

	UPROPERTY(EditAnywhere, Category = "Slice", meta = (ShowOnlyInnerProperties))
	FDataflowSamplerSliceSettings Slice;

	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (ShowOnlyInnerProperties))
	FDataflowVectorSamplerVectorSettings Vectors;

	UPROPERTY(EditAnywhere, Category = "Slice", meta = (ShowOnlyInnerProperties))
	FDataflowSamplerColorSettings Color;
};

// ---------------------------------------------------------------------------------------------------------------

USTRUCT()
struct FDataflowVectorSampler3DPointsSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = true;

	/** Distance between the displayed points on the plane */
	UPROPERTY(EditAnywhere, Category = "Points", meta = (UIMin = 0.01f, ClampMin = 0.01f, EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float PointSeparation = 3.f;
};

USTRUCT()
struct FDataflowVectorSampler3DVectorSettings
{
	GENERATED_BODY()

	/** Control visibility */
	UPROPERTY(meta = (HideInDetailPanel))
	bool bVisible = true;

	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (DisplayName = "Displace Along Normal", EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	bool bDisplaceAlongNormal = false;

	/** Scalar applied to the vectors */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	float LengthScalar = 1.f;

	/** Clamp the length of the vectors */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = bVisible, EditConditionHides, HideEditConditionToggle))
	bool bClampLength = false;

	/** Min value for the clamp */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = "bClampLength && bVisible", EditConditionHides, HideEditConditionToggle))
	float LengthMin = 1.f;

	/** Max value for the clamp */
	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (EditCondition = "bClampLength && bVisible", EditConditionHides, HideEditConditionToggle))
	float LengthMax = 10.f;
};

USTRUCT()
struct FDataflowVectorSampler3DSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Points", meta = (ShowOnlyInnerProperties))
	FDataflowVectorSampler3DPointsSettings Points;

	UPROPERTY(EditAnywhere, Category = "Slice", meta = (ShowOnlyInnerProperties))
	FDataflowSamplerSliceSettings Slice3D;

	UPROPERTY(EditAnywhere, Category = "Vectors", meta = (ShowOnlyInnerProperties))
	FDataflowVectorSampler3DVectorSettings Vectors;

	UPROPERTY(EditAnywhere, Category = "Slice", meta = (ShowOnlyInnerProperties))
	FDataflowSamplerColorSettings Color3D;
};

// ---------------------------------------------------------------------------------------------------------------

UCLASS(MinimalAPI, AutoExpandCategories = "", meta = (DataflowVisibilityProperty = "bRender"))
class UDataflowVectorSamplerRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowVectorSamplerRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	/** Disable rendering the vectors */
	UPROPERTY(EditAnywhere, Category = "Display", meta = (DisplayName = "Show Sampler"))
	bool bRender = true;

	UPROPERTY(EditAnywhere, Category = "Display", meta = (EditCondition = "bRender"))
	EDataflowSamplerRenderSettingsSamplerDisplayType DisplayType = EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_2D;

	UPROPERTY(EditAnywhere, Category = "Render Bounds", meta = (ShowOnlyInnerProperties))
	FDataflowSamplerRenderBoundsSettings RenderBounds;

	UPROPERTY(EditAnywhere, Category = "Settings2D", meta = (ShowOnlyInnerProperties))
	FDataflowVectorSampler2DSettings Settings2D;

	UPROPERTY(EditAnywhere, Category = "Settings3D", meta = (ShowOnlyInnerProperties))
	FDataflowVectorSampler3DSettings Settings3D;

private:
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	void UpdateVisibility();
};

namespace UE::Dataflow::Private
{
	void RegisterSamplerRenderableTypes();
}

