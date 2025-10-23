// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "BaseGizmos/GizmoElementLineBase.h"

#include "GizmoElementDashedLine.generated.h"

/**
 * Simple object intended to be used as part of 3D Gizmos.
 * Draws a dashed line based on parameters.
 */
UCLASS()
class UGizmoElementDashedLine
	: public UGizmoElementLineBase
{
	GENERATED_BODY()

public:
	//~ Begin UGizmoElementBase Interface.
	virtual void Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	virtual FInputRayHit LineTrace(const UGizmoViewContext* ViewContext, const FLineTraceTraversalState& LineTraceState, const FVector& RayOrigin, const FVector& RayDirection, FLineTraceOutput& OutLineTraceOutput) override;
	//~ End UGizmoElementBase Interface.

	// Base Location of the line
	virtual void SetBase(FVector InBase);
	virtual FVector GetBase() const;
	
	// Line length
    virtual void SetLength(const float& InLength);
    virtual float GetLength() const;

	// Line direction
	virtual void SetDirection(const FVector& InDirection);
	virtual FVector GetDirection() const;

	// The dash parameters, if enabled. If GapLength is not specified, it defaults to half DashLength.
	virtual void SetDashParameters(const float InDashLength = 10.0f, const TOptional<float>& InGapLength = TOptional<float>());
	virtual void GetDashParameters(float& OutDashLength, float& OutGapLength) const;

private:
	void ComputeProjectedVertices(const FTransform& InLocalToWorldTransform, const FSceneView* InSceneView, const double InPixelToWorldScale);

private:
	// Base Location of the line strip
	UPROPERTY(Getter, Setter)
	FVector Base = FVector::ZeroVector;

	// Line length
	UPROPERTY(Getter, Setter)
	float Length = 100.0f;

	// Direction
	UPROPERTY(Getter, Setter)
	FVector Direction = FVector(0.0f, 0.0f, 1.0f);

	// The Dash Length, if Dashing is enabled.
	UPROPERTY()
	float DashLength = 10.0f;

	// The Dash Gap Length, if Dashing is enabled.
	UPROPERTY()
	float DashGapLength = 5.0f;

	TArray<FVector> ProjectedVertices;
};
