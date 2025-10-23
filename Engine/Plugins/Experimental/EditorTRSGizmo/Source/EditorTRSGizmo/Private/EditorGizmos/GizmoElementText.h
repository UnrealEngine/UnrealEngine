// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementBase.h"

#include "GizmoElementText.generated.h"

UENUM()
enum class EGizmoElementTextHorizontalAlignment : uint8
{
	Left = 0,
	Center = 1
};

UENUM()
enum class EGizmoElementTextVerticalAlignment : uint8
{
	Bottom = 0,
	Center = 1
};

/**
 * Simple object intended to be used as part of 3D Gizmos.
 * Draws a text label based on parameters.
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementText : public UGizmoElementBase
{
	GENERATED_BODY()

public:
	//~ Begin UGizmoElementBase Interface.
	virtual void Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	virtual FInputRayHit LineTrace(const UGizmoViewContext* ViewContext, const FLineTraceTraversalState& LineTraceState, const FVector& RayOrigin, const FVector& RayDirection, FLineTraceOutput& OutLineTraceOutput) override;
	//~ End UGizmoElementBase Interface.

	void SetText(const FText& InText);
	const FText& GetText() const;

	void SetFont(UFont* InFont);
	const UFont* GetFont() const;

	void SetHorizontalAlignment(const EGizmoElementTextHorizontalAlignment InHorizontalAlignment);
	const EGizmoElementTextHorizontalAlignment GetHorizontalAlignment() const;

	void SetVerticalAlignment(const EGizmoElementTextVerticalAlignment InVerticalAlignment);
	const EGizmoElementTextVerticalAlignment GetVerticalAlignment() const;

	// Location of the text label
	void SetCenter(const FVector& InCenter);
	FVector GetCenter() const;

	void SetEnableShadow(const bool bInEnable);
	bool GetEnableShadow() const;

	void SetShadowOffset(const FVector2f& InOffset);
	const FVector2f& GetShadowOffset() const;

	void SetShadowColor(const FLinearColor& InShadowColor);
	const FLinearColor& GetShadowColor() const;

	/** Returns the last drawn size of the text, if any. Useful to calculate the approximate bounds. */
	FVector2f GetDrawnSize() const;

protected:
	//~ Begin UGizmoElementBase Interface.
	virtual bool UpdateRenderState(IToolsContextRenderAPI* RenderAPI, const FVector& InLocalCenter, FRenderTraversalState& InOutRenderState) override;
	//~ End UGizmoElementBase Interface.

protected:
	UPROPERTY()
	FText Text;

	UPROPERTY()
	TObjectPtr<UFont> Font;

	UPROPERTY()
	EGizmoElementTextHorizontalAlignment HorizontalAlignment = EGizmoElementTextHorizontalAlignment::Left;

	UPROPERTY()
	EGizmoElementTextVerticalAlignment VerticalAlignment = EGizmoElementTextVerticalAlignment::Bottom;

	// Location of center of the text label
	UPROPERTY()
	FVector Center = FVector::ZeroVector;

	UPROPERTY()
	bool bUseShadow = true;

	UPROPERTY()
	FVector2f ShadowOffset = FVector2f(1.0f, 0.0f);

	UPROPERTY()
	FLinearColor ShadowColor = FLinearColor::Black;

	FVector2f LastDrawnSize = FVector2f::ZeroVector;
};
