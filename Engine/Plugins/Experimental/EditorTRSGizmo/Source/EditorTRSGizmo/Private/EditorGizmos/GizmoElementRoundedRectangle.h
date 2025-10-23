// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BaseGizmos/GizmoElementRectangle.h"
#include "GizmoElementRoundedRectangle.generated.h"

/**
 * Simple object intended to be used as part of 3D Gizmos.
 * Draws a rounded rectangle based on parameters.
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementRoundedRectangle : public UGizmoElementRectangle
{
	GENERATED_BODY()

public:
	//~ Begin UGizmoElementBase Interface.
	virtual void Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	virtual FInputRayHit LineTrace(const UGizmoViewContext* ViewContext, const FLineTraceTraversalState& LineTraceState, const FVector& RayOrigin, const FVector& RayDirection, FLineTraceOutput& OutLineTraceOutput) override;
	//~ End UGizmoElementBase Interface.

	/**
	 * Sets the same radius for all four corners of the rounded rectangle.
	 * @param InRadius The radius to set for all corners.
	 */
	void SetUniformRadius(float InRadius);

	/**
	 * Gets the radius of the top-left corner.
	 * @return The top-left corner radius.
	 */
	float GetTopLeftRadius() const;

	/**
	 * Sets the radius of the top-left corner.
	 * @param InRadius The radius to set for the top-left corner.
	 */
	void SetTopLeftRadius(float InRadius);

	/**
	 * Gets the radius of the top-right corner.
	 * @return The top-right corner radius.
	 */
	float GetTopRightRadius() const;

	/**
	 * Sets the radius of the top-right corner.
	 * @param InRadius The radius to set for the top-right corner.
	 */
	void SetTopRightRadius(float InRadius);

	/**
	 * Gets the radius of the bottom-right corner.
	 * @return The bottom-right corner radius.
	 */
	float GetBottomRightRadius() const;

	/**
	 * Sets the radius of the bottom-right corner.
	 * @param InRadius The radius to set for the bottom-right corner.
	 */
	void SetBottomRightRadius(float InRadius);

	/**
	 * Gets the radius of the bottom-left corner.
	 * @return The bottom-left corner radius.
	 */
	float GetBottomLeftRadius() const;

	/**
	 * Sets the radius of the bottom-left corner.
	 * @param InRadius The radius to set for the bottom-left corner.
	 */
	void SetBottomLeftRadius(float InRadius);

private:
	// The top-left corner radius
	UPROPERTY(Getter, Setter)
	float TopLeftRadius = 0.1f;

	// The top-right corner radius
	UPROPERTY(Getter, Setter)
	float TopRightRadius = 0.1f;

	// The bottom-right corner radius
	UPROPERTY(Getter, Setter)
	float BottomRightRadius = 0.1f;

	// The bottom-left corner radius
	UPROPERTY(Getter, Setter)
	float BottomLeftRadius = 0.1f;
};
