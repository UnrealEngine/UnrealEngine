// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GizmoElementDebugBase.h"

#include "GizmoElementCircleDebug.generated.h"

class UGizmoElementCircle;

/**
 * 
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementCircleDebug 
	: public UGizmoElementDebugBase
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UGizmoElementBase> GetSupportedElementClass() const override;
	virtual void DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const override;
	virtual bool UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const override;

private:
	bool UpdateRenderStateInternal(const UGizmoElementCircle* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const;
};
