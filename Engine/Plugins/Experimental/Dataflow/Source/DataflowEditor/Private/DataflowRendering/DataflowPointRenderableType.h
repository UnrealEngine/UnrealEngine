// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "DataflowRendering/DataflowRenderableTypeUtils.h"
#include "Curves/LinearColorRamp.h"
#include "UObject/ObjectPtr.h"

#include "DataflowPointRenderableType.generated.h"

UCLASS(MinimalAPI, AutoExpandCategories = "")
class UDataflowPointRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowPointRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	/** Size of displayed points */
	UPROPERTY(EditAnywhere, Category = "Point", meta = (UIMin = 0.01f, ClampMin = 0.01f))
	float Size = 5.0f;

	/** Color of displayed points */
	UPROPERTY(EditAnywhere, Category = "Point")
	FColor Color = FColor::Blue;

	/** Attribute on points to color the displayed points (Supported types: float, bool, int32, Vector3f */
	UPROPERTY(EditAnywhere, Category = "Point")
	FString Attribute = FString("");

	/** Attribute minimum value for coloring (This value represents the minimum color on the color ramp */
	UPROPERTY(EditAnywhere, Category = "Point")
	float Min = 0.f;

	/** Attribute maximum value for coloring (This value represents the maximum color on the color ramp */
	UPROPERTY(EditAnywhere, Category = "Point")
	float Max = 1.f;

	/** Color ramp to use to display a single value attribute - ignored for vector attributes */
	UPROPERTY(EditAnywhere, Category = "Point")
	FLinearColorRamp ColorRamp;

	UPROPERTY(EditAnywhere, Category = "Vector", meta = (UIMin = 0.01f, ClampMin = 0.01f))
	float LineThickness = 2.f;

	UPROPERTY(EditAnywhere, Category = "Vector", meta = (UIMin = 0.01f, ClampMin = 0.01f))
	float LengthScalar = 1.f;

	/** Attribute minimum value for coloring (This value represents the minimum color on the color ramp */
	UPROPERTY(EditAnywhere, Category = "Vector", meta = (UIMin = 0.01f, ClampMin = 0.01f))
	float LengthMin = 0.f;

	/** Attribute maximum value for coloring (This value represents the maximum color on the color ramp */
	UPROPERTY(EditAnywhere, Category = "Vector")
	float LengthMax = 1.f;

	/** Color ramp to use to display a vector value attribute length - ignored for scalar attributes */
	UPROPERTY(EditAnywhere, Category = "Vector")
	FLinearColorRamp LengthColorRamp;
};

namespace UE::Dataflow::Private
{
	void RegisterPointRenderableTypes();
}

